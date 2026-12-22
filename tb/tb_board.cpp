#include "Vboard_sim.h"
#include "tickflow_test.hpp"
#include "verilated.h"

#include <iostream>
#include <stdexcept>

static void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    Vboard_sim dut;
    unsigned cycle = 0;
    auto low = [&] { dut.clk = 0; dut.eval(); require(!dut.ila_clk, "ILA clock low"); };
    auto rise = [&] { dut.clk = 1; dut.eval(); require(dut.ila_clk, "ILA clock high"); ++cycle; };
    auto reset = [&] {
        low();
        require(!dut.reset_done && !dut.valid && !dut.sent && !dut.bbo && !dut.trusted,
                "asynchronous reset failed");
        rise();
    };
    try {
        Scenario s;
        s.packet(1, {{{'A', 7, 100, 10000, BUY}}});
        const auto& frame = s.frames.at(0);
        require(frame.size() == 100, "fixture changed");
        dut.ready = 1;
        dut.rst_n = 0;
        dut.locked = 0;
        reset();
        dut.rst_n = 1;
        reset();
        // Abort a partial frame by losing lock, then complete two runs.
        for (unsigned run = 0; run < 3; ++run) {
            dut.locked = dut.rst_n = 1;
            for (int i = 1; i <= 3; ++i) {
                low();
                rise();
                require(bool(dut.reset_done) == (i == 3), "reset release edge");
            }
            unsigned rx = 0, tx = 0, responses = 0, final_stalls = 0, start = 0;
            for (unsigned i = 0; i < (run ? 850u : 50u); ++i) {
                const bool block_last = tx == 99 && final_stalls < 5;
                if (block_last) ++final_stalls;
                dut.ready = !block_last && i % 7 > 1;
                low();
                require(dut.trusted && dut.stable && !dut.errors, "feed fault");
                require(bool(dut.sent) == (rx == 100) && bool(dut.tx_sent) == (tx == 100),
                        "sent asserted at incorrect time");
                require(bool(dut.valid) == (i >= 7 && rx < 100), "unexpected RX valid");
                require(bool(dut.tx_valid) == (i >= 7 && tx < 100), "unexpected TX valid");
                require(bool(dut.tx_first) == (dut.tx_valid && dut.ready && !tx), "TX trigger");
                require(bool(dut.first_fire) == (dut.valid && dut.rx_ready && !rx), "ILA trigger");
                if (dut.tx_valid) {
                    require(dut.tx_data == frame.at(tx) && bool(dut.tx_last) == (tx == 99),
                            "TX data or TLAST changed under stall");
                    if (dut.ready) ++tx;
                }
                if (dut.valid) {
                    require(dut.data == frame.at(rx) && bool(dut.last) == (rx == 99), "ROM bytes");
                    if (dut.first_fire) start = cycle;
                    if (dut.rx_ready) ++rx;
                }
                if (dut.bbo) {
                    require(rx == 100 && cycle - start == 235, "unexpected ILA sample");
                    require(!dut.ask, "unexpected ask");
                    check_quote("bid", {bool(dut.bid), dut.price, dut.shares}, s.expected.front().bbo.bid);
                    ++responses;
                }
                rise();
                if (dut.bbo) require(cycle - 1 - start == 234, "unexpected post-edge latency");
            }
            if (!run) {
                require(rx > 0 && rx < 100 && !responses, "expected partial frame");
                dut.locked = 0;
            } else {
                require(rx == 100 && tx == 100 && final_stalls == 5 && responses == 1, "replay count");
                dut.rst_n = 0;
            }
            reset();
        }
        dut.final();
        std::cout << "[PASS] board: loss of lock, reset/replay, held TLAST, 100 bytes, "
                     "bid 100@10000, BBO valid +234 edges / ILA +235 samples\n";
    } catch (const std::exception& e) {
        std::cerr << "[FAIL] cycle " << cycle << ": " << e.what() << '\n';
        return 1;
    }
}
