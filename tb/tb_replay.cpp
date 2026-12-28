#include "Vboard_sim.h"
#include "tickflow_test.hpp"
#include "verilated.h"

#include <fstream>
#include <iostream>
#include <string>
#include <vector>

static void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

// Independent of the Python ROM generator. The model processes only trusted
// output comparisons. Sequence failure is checked separately below.
static Scenario workload(bool gap) {
    Scenario s;
    s.packet(1, {{{'A', 7, 100, 10000, BUY}}});
    s.packet(2, {{{'A', 8, 200, 10100, SELL}}});
    s.packet(3, {{{'A', 9, 50, 10050, BUY}}});
    s.packet(4, {{{'E', 9, 20}}});
    s.packet(5, {{{'X', 9, 10}}});
    s.packet(6, {{{'U', 9, 80, 10080, BUY, 10}}});
    s.packet(7, {{{'D', 10}}});
    s.packet(gap ? 9 : 8, {{{'A', 11, 30, 10020, BUY}}});
    s.packet(gap ? 10 : 9, {{{'A', 12, 90, 10080, BUY}}});
    return s;
}

struct Cursor {
    size_t packet = 0, index = 0, count = 0;
    bool held = false;

    void sample(const Scenario& s, bool valid, bool ready, bool last, uint8_t data,
                bool first, bool sent) {
        require(sent == (packet == s.frames.size()), "sent must follow final transfer");
        require(!held || valid, "dropped valid during stall");
        require(first == (valid && ready && count == 0), "first_fire");
        require(!last || valid, "TLAST without valid");
        if (!valid) return;
        const auto& frame = s.frames.at(packet);
        require(data == frame.at(index), "incorrect ROM byte");
        require(last == (index + 1 == frame.size()), "incorrect TLAST");
        held = !ready;
        if (ready) {
            ++count;
            if (last) { ++packet; index = 0; }
            else ++index;
        }
    }
};

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    const bool sweep = argc == 4 && std::string(argv[3]) == "--sweep";
    if ((argc != 3 && !sweep) ||
        (std::string(argv[1]) != "normal" && std::string(argv[1]) != "gap"))
        return 2;
    const bool gap = std::string(argv[1]) == "gap";
    const Scenario s = workload(gap);
    const std::vector<int> bbo_at = gap ? std::vector<int>{235, 367, 499, 631, 763}
        : std::vector<int>{235, 367, 499, 631, 763, 897, 1029, 1161, 1293};
    Vboard_sim d;
    int cycle = 0;
    try {
        std::ofstream trace;
        trace.exceptions(std::ios::failbit | std::ios::badbit);
        trace.open(argv[2]);
        trace << "offset,first_fire,rx_valid,rx_ready,rx_data,rx_last,bbo_valid,book_valid,"
                 "bid_valid,bid_price,bid_share,ask_valid,ask_price,ask_share,"
                 "pkg_lost,framing_error,decode_error,stable,core_rst_n,sent\n";
        auto edge = [&](int level) { d.clk = level; d.eval(); };
        auto masked = [&] {
            require(!d.reset_done && !d.valid && !d.last && !d.first_fire && !d.sent &&
                    !d.bbo && !d.trusted && !d.tx_valid && !d.tx_first && !d.tx_last &&
                    !d.tx_sent, "output escaped during reset");
        };
        auto reset = [&] {
            edge(0);
            masked();
            edge(1);
        };
        d.locked = 1;
        d.ready = 1;
        d.rst_n = 0;
        reset();
        // The first pass writes the reference trace. Each later interruption
        // must be followed by a complete, independently checked replay.
        enum { complete = -1, stalled_rx = -2, stalled_last = -3 };
        auto play = [&](int cut, bool record) {
            d.rst_n = d.locked = 1;
            Cursor rx, tx;
            int start = -1, stalls = 0, held_last = 0;
            size_t quotes = 0;
            for (cycle = 0; cycle < 4100; ++cycle) {
                const bool final_byte = tx.count + 1 == s.bytes;
                d.ready = final_byte ? held_last >= 5 : cycle % 7 > 1;
                edge(0);
                require(bool(d.reset_done) == (cycle >= 3), "reset release");
                if (cycle < 3) masked();
                require(bool(d.first_fire) == (cycle == 12), "quiet interval or restart");
                if (d.first_fire) start = cycle;
                const int t = start < 0 ? -1 : cycle - start;
                if ((cut >= 0 && t == cut) ||
                    (cut == stalled_rx && d.valid && !d.rx_ready) ||
                    (cut == stalled_last && held_last == 3 && d.tx_valid && d.tx_last)) {
                    if (cut == 235) require(d.bbo, "missed BBO interruption");
                    if (cut == 825 && gap) require(!d.trusted && d.errors == 4, "missed gap");
                    if (cut == 1300) require(d.sent && d.tx_sent, "missed DONE");
                    return;  // Clock stays low. No transfer on this edge.
                }
                if (d.valid && !d.rx_ready) ++stalls;
                if (final_byte && d.tx_valid && !d.ready) ++held_last;
                rx.sample(s, d.valid, d.rx_ready, d.last, d.data, d.first_fire, d.sent);
                tx.sample(s, d.tx_valid, d.ready, d.tx_last, d.tx_data, d.tx_first, d.tx_sent);

                const bool loss = gap && (t == 825 || t == 926);
                // A registered diagnostic may persist until the first reset
                // edge. No quote or transfer may survive even before that edge.
                if (cycle > 0)
                    require(d.errors == (loss ? 4 : 0), "wrong loss, framing or decode flags");
                require(bool(d.trusted) == (d.reset_done && !(gap && t >= 825)),
                        "book validity or sticky fault");
                require(!d.reset_done || d.stable, "book error");
                if (record && t >= 0 && t < 3968) {
                    trace << t << ',' << +d.first_fire << ',' << +d.valid << ',' << +d.rx_ready
                          << ',' << +d.data << ',' << +d.last << ',' << +d.bbo << ',' << +d.trusted
                          << ',' << +d.bid << ',' << d.price << ',' << d.shares << ',' << +d.ask
                          << ',' << d.ask_price << ',' << d.ask_shares << ',' << (d.errors >> 2)
                          << ',' << ((d.errors >> 1) & 1) << ',' << (d.errors & 1)
                          << ',' << +d.stable << ',' << +d.reset_done << ',' << +d.sent << '\n';
                }
                if (d.bbo) {
                    require(d.trusted && quotes < bbo_at.size(), "unexpected BBO");
                    require(t == bbo_at.at(quotes), "BBO transfer cycle");
                    const auto& q = s.expected.at(quotes++).bbo;
                    check_quote("bid", {bool(d.bid), d.price, d.shares}, q.bid);
                    check_quote("ask", {bool(d.ask), d.ask_price, d.ask_shares}, q.ask);
                }
                edge(1);
            }
            require(cut == complete, "requested reset condition was never reached");
            require(rx.count == s.bytes && tx.count == s.bytes && d.sent && d.tx_sent,
                    "incomplete replay");
            require(held_last == 5 && stalls == (gap ? 79 : 128), "stall count");
            require(quotes == bbo_at.size(), "missing BBO");
            if (record)
                std::cout << "[PASS] " << argv[1] << " frames=" << rx.packet
                          << " bytes=" << rx.count << " BBOs=" << quotes << " stalls=" << stalls
                          << " book_valid=" << int(d.trusted) << '\n';
        };
        play(complete, true);
        trace.close();
        std::vector<int> cuts = {0, 57, 99, 100, 150, 235, stalled_rx, stalled_last, 825, 897, 1300};
        if (sweep) {
            // Include every cycle through the last normal BBO, plus the
            // drained state. Keep the independent held-TLAST check explicit.
            cuts = {stalled_last};
            for (int t = 0; t <= 1300; ++t) cuts.push_back(t);
        }
        unsigned restarts = 0;
        for (int cut : cuts) {
            for (bool lose_lock : {false, true}) {
                d.rst_n = 0;
                reset();
                play(cut, false);
                // A pulse entirely between edges must still stretch reset.
                d.locked = !lose_lock;
                d.rst_n = lose_lock;
                d.eval();
                masked();
                d.locked = d.rst_n = 1;
                d.eval();
                masked();
                play(complete, false);
                ++restarts;
            }
        }
        // Stagger the two releases, then bounce the button after two edges.
        d.rst_n = d.locked = 0;
        reset();
        d.locked = 1;
        for (int i = 0; i < 4; ++i) reset();
        d.rst_n = 1;
        for (int i = 0; i < 2; ++i) reset();
        d.rst_n = 0;
        d.eval();
        masked();
        play(complete, false);
        std::cout << "[PASS] " << argv[1] << " reset: " << restarts
                  << " interrupted replays + staggered release and bounce\n";
        d.final();
    } catch (const std::exception& e) {
        std::cerr << "[FAIL] " << argv[1] << " cycle=" << cycle << ": " << e.what() << '\n';
        return 1;
    }
}
