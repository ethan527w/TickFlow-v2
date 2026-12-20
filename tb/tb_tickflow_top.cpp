#include "Vtickflow_top.h"
#include "random_orders.hpp"
#include "tickflow_test.hpp"
#include "verilated.h"

#include <iostream>
#include <stdexcept>
#include <string>

/*
- V e r i l a t i o n   R e p o r t: Verilator 5.050 2026-07-01 rev v5.050
- Verilator: Built from 0.000 MB sources in 0 modules, into 0.000 MB in 0 C++ files needing 0.000 MB
- Verilator: Walltime 0.006 s (elab=0.000, cvt=0.000, bld=0.005); cpu 0.001 s on 24 threads; allocated 20.758 MB
./obj_top/sim_top
[RUN] UDP port 12345, locate 1
[PASS] 4 frames, 10 BBOs, 4 stalled output cycles
*/

static void directed_orders(Scenario& s) {
    constexpr uint64_t a = 0x100000007ULL, b = 0x200000007ULL;
    std::cout << "[RUN] UDP port " << target_port << ", locate " << target_locate << '\n';
    s.packet(97, {{{'A', 99, 20, 500, BUY}}}, target_port ^ 0x8000);
    s.packet(1, {
        {{'A', a, 100, 10000, BUY}},
        {{'A', 8, 50, 11000, BUY}, target_locate ^ 0x8000},  // Seq 2, no BBO
        {{'F', b, 80, 10100, SELL}},
        {{'A', 9, 40, 10000, BUY}}
    });
    s.packet(5, {
        {{'E', a, 10}},
        {{'C', b, 5}},
        {{'X', 9, 15}},
        {{'U', a, 60, 10050, SELL, 135}}  // Inherit BUY from a.
    });
    s.packet(9, {{{'D', 135}}, {{'D', 9}}, {{'D', b}}});
}

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    unsigned cycle = 0, outputs = 0;
    try {
        Scenario s;
        const bool randomize = argc == 3 && std::string(argv[1]) == "random";
        if (argc != 1 && !randomize) throw std::invalid_argument("Usage: sim_top [random SEED]");
        const uint32_t seed = randomize ? std::stoul(argv[2], nullptr, 0) : 0;
        std::mt19937 flow(seed ^ 0xa55a5aa5u);
        if (randomize) {
            std::cout << "[RUN] seed=" << seed << '\n';
            random_orders(s, seed);
        } else {
            directed_orders(s);
        }

        Vtickflow_top dut;
        size_t packet = 0, pos = 0, accepted = 0;
        unsigned quiet = 0, stalls = 0;
        bool held = false, input_held = false;
        const unsigned limit = randomize ? 10000000 : 20000;
        for (; cycle < limit; ++cycle) {
            dut.clk = 0;
            dut.rst_n = cycle >= 4;
            dut.s_tvalid = dut.rst_n && packet < s.frames.size() &&
                           (input_held || !randomize || flow() % 4 != 0);
            dut.s_tdata = dut.s_tvalid ? s.frames[packet][pos] : 0;
            dut.s_tlast = dut.s_tvalid && pos + 1 == s.frames[packet].size();
            dut.m_tready = randomize ? (cycle % 1024 >= 96 && flow() % 4 != 0)
                                     : (outputs != 0 || stalls >= 4);
            dut.eval();

            // Sample both handshakes before the rising edge.
            if (dut.rst_n) {
                if (dut.pkg_lost || !dut.m_status_stable || !dut.book_valid)
                    throw std::runtime_error("Sequence error or unstable book");
                if (held && !dut.m_tvalid)
                    throw std::runtime_error("BBO valid dropped during stall");
                if (dut.m_tvalid) {
                    if (s.expected.empty() || accepted < s.expected.front().end_byte)
                        throw std::runtime_error("Extra or premature BBO");
                    const auto& want = s.expected.front().bbo;
                    check_quote("bid", {bool(dut.m_bid_valid), dut.m_bid_price, dut.m_bid_share}, want.bid);
                    check_quote("ask", {bool(dut.m_ask_valid), dut.m_ask_price, dut.m_ask_share}, want.ask);
                    if (dut.m_tready) {
                        s.expected.pop_front();
                        ++outputs;
                    } else ++stalls;
                }
                held = dut.m_tvalid && !dut.m_tready;
                input_held = dut.s_tvalid && !dut.s_tready;
                if (dut.s_tvalid && dut.s_tready) {
                    ++accepted;
                    if (dut.s_tlast) { ++packet; pos = 0; }
                    else ++pos;
                }
            }
            dut.clk = 1;
            dut.eval();
            if (accepted == s.bytes && s.expected.empty() && ++quiet >= 512) {
                dut.final();
                std::cout << "[PASS] " << packet << " frames, " << outputs
                          << " BBOs, " << stalls << " stalled output cycles\n";
                return 0;
            }
        }
        throw std::runtime_error("Timeout after " + std::to_string(accepted) + "/" +
                                 std::to_string(s.bytes) + " input bytes, " +
                                 std::to_string(s.expected.size()) + " BBOs pending");
    } catch (const std::exception& e) {
        std::cerr << "[FAIL] cycle " << cycle << ", BBO #" << outputs + 1
                  << ": " << e.what() << '\n';
        return 1;
    }
}
