#include "Vstock_locate_filter.h"
#include "verilated.h"

#include <cstdint>
#include <iostream>

/*
- V e r i l a t i o n   R e p o r t: Verilator 5.050 2026-07-01 rev v5.050
- Verilator: Built from 0.030 MB sources in 2 modules, into 0.050 MB in 8 C++ files needing 0.000 MB
- Verilator: Walltime 3.021 s (elab=0.000, cvt=0.003, bld=3.012); cpu 0.010 s on 24 threads; allocated 518.910 MB
./obj_filter/sim_filter
[PASS] 0 of 139 filter samples failed
*/

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    Vstock_locate_filter dut;
    constexpr uint16_t target = 1;  // Default TARGET_STOCK_LOCATE
    unsigned checks = 0, errors = 0;

    // Each eval represents one sampling point. The filter has no clock.
    auto check = [&](bool valid, uint16_t locate, bool ready, uint64_t ref) {
        dut.s_tvalid = valid;
        dut.s_stock_locate = locate;
        dut.m_tready = ready;
        dut.s_msg_type = 'U';
        dut.s_order_ref = ref;
        dut.s_new_order_ref = ~ref;
        dut.s_side = ref & 1;
        dut.s_shares = 0x87654321u;
        dut.s_price = 0xabcdef01u;
        dut.eval();

        const bool in = valid && dut.s_tready;
        const bool out = dut.m_tvalid && ready;
        const char* failure = nullptr;
        if (!valid) {
            // Input ready is unconstrained on idle samples.
            if (dut.m_tvalid) failure = "phantom output";
        } else if (locate != target) {
            if (!in || dut.m_tvalid) failure = "must consume locally";
        } else if (!dut.m_tvalid || in != out) {
            failure = "selected event must be offered and transfer on both sides together";
        } else if (dut.m_msg_type != dut.s_msg_type || dut.m_stock_locate != locate ||
                   dut.m_order_ref != ref || dut.m_new_order_ref != dut.s_new_order_ref ||
                   dut.m_side != dut.s_side || dut.m_shares != dut.s_shares ||
                   dut.m_price != dut.s_price) {
            failure = "payload changed";
        }
        ++checks;
        if (failure && ++errors <= 8) {
            std::cerr << "[FAIL] " << failure << " | locate=" << locate
                      << " s_valid=" << valid << " s_ready=" << int(dut.s_tready)
                      << " m_valid=" << int(dut.m_tvalid) << " m_ready=" << ready
                      << " in_fire=" << in << " out_fire=" << out << '\n';
        }
    };

    // Independent vectors covering all eight valid/match/ready combinations.
    constexpr uint64_t ref = 0x123456789abcdef0ULL;
    for (bool valid : {false, true})
        for (uint16_t locate : {0x8001, 1})
            for (bool ready : {false, true})
                check(valid, locate, ready, ref);

    // Synthetic 128-sample stall. Discard two events, then hold the first
    // selected event until the book accepts it. No bypass of a stalled head.
    check(true, 2, false, ref + 1);
    check(true, 0, false, ref + 2);
    for (unsigned i = 2; i < 128; ++i) check(true, target, false, ref + 3);
    check(true, target, true, ref + 3);
    check(true, target, true, ref + 4);
    check(false, 0, true, 0);

    dut.final();
    std::cout << (errors ? "[FAIL] " : "[PASS] ") << errors << " of " << checks
              << " filter samples failed\n";
    return errors ? 1 : 0;
}
