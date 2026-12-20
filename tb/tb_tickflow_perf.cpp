#include "Vtickflow_top.h"
#include "Vtickflow_top___024root.h"
#include "tickflow_test.hpp"
#include "verilated.h"

#include <array>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>

namespace {

// Rising edge numbers within one run. Handshakes use pre-edge values.
// "valid" is the first edge after which the new registered BBO is visible.
struct Sample {
    uint64_t ref;
    unsigned first = 0, last = 0, book = 0, valid = 0, fire = 0;
    unsigned probes = 0, scans = 0;
};

struct Run {
    std::string name;
    std::vector<Sample> rows;
    unsigned input_stalls = 0;

    // N transfers delimit N-1 intervals. Exclude pipeline fill and drain.
    double mean_gap() const {
        if (rows.size() < 2) throw std::logic_error("An interval needs two BBOs");
        return double(rows.back().fire - rows.front().fire) / (rows.size() - 1);
    }
};

static std::vector<uint64_t> distinct_refs() {
    std::mt19937 rng(0x5449434b);
    std::array<bool, 128> used{};
    std::vector<uint64_t> refs;
    while (refs.size() < 64) {
        const auto slot = rng() & 127u;
        if (slot != 0 && !used[slot]) {
            used[slot] = true;
            refs.push_back(slot);
        }
    }
    return refs;
}

static Run measure(const std::string& name, const std::vector<uint64_t>& refs,
                   bool same_bucket = false) {
    Scenario s;
    Run result{name, {}};
    for (auto ref : refs) {
        s.packet(s.frames.size() + 1, {{{'A', ref, 100, 10000, BUY}}});
        if (s.frames.back().size() != 100) throw std::logic_error("Unexpected frame length");
        result.rows.push_back({ref});
    }

    Vtickflow_top dut;
    size_t packet = 0, pos = 0, issued = 0, completed = 0;
    unsigned drain = 0;
    for (unsigned cycle = 1; cycle <= 30000; ++cycle) {
        auto fail = [&](const std::string& msg) {
            throw std::runtime_error(name + " cycle " + std::to_string(cycle) +
                                     " after " + std::to_string(completed) + " BBOs: " + msg);
        };
        dut.clk = 0;
        dut.rst_n = cycle > 4;
        dut.m_tready = 1;
        dut.s_tvalid = dut.rst_n && packet < refs.size();
        dut.s_tdata = dut.s_tvalid ? s.frames[packet][pos] : 0;
        dut.s_tlast = dut.s_tvalid && pos + 1 == s.frames[packet].size();
        dut.eval();

        if (dut.rst_n) {
            if (!dut.book_valid || dut.pkg_lost || !dut.m_status_stable)
                fail("sequence or book error");
            if (dut.s_tvalid && !dut.s_tready) ++result.input_stalls;
            if (dut.s_tvalid && dut.s_tready) {
                auto& row = result.rows[packet];
                if (pos == 0) row.first = cycle;
                if (dut.s_tlast) {
                    row.last = cycle;
                    ++packet;
                    pos = 0;
                } else ++pos;
            }

            // Only the timing monitor reads internal nets. Expected quotes
            // come from the independent map model populated by Scenario.
            const auto& root = *dut.rootp;
            if (root.tickflow_top__DOT__book_tvalid && root.tickflow_top__DOT__book_tready) {
                if (issued >= packet || root.tickflow_top__DOT__book_order_ref != refs[issued])
                    fail("early, duplicate or reordered book event");
                result.rows[issued++].book = cycle;
            }
            // order_book_t encodings in rtl/orderbook/order_book.sv
            constexpr unsigned lookup = 1, bbo_scan = 3;
            const auto state = root.tickflow_top__DOT__u_order_book__DOT__curr_state;
            if (state == lookup || state == bbo_scan) {
                if (completed >= issued) fail("book busy without an accepted event");
                auto& row = result.rows[completed];
                if (state == lookup) ++row.probes;
                else ++row.scans;
            }
            if (dut.m_tvalid && dut.m_tready) {
                if (completed >= issued || s.expected.empty()) fail("unexpected BBO");
                auto& row = result.rows[completed];
                if (!row.valid || row.valid + 1 != cycle) fail("invalid BBO transfer timing");
                row.fire = cycle;
                const auto& want = s.expected.front().bbo;
                check_quote("bid", {bool(dut.m_bid_valid), dut.m_bid_price, dut.m_bid_share}, want.bid);
                check_quote("ask", {bool(dut.m_ask_valid), dut.m_ask_price, dut.m_ask_share}, want.ask);
                s.expected.pop_front();
                ++completed;
            }
        }

        dut.clk = 1;
        dut.eval();
        if (dut.rst_n && dut.m_tvalid) {
            if (completed >= issued) fail("BBO before book acceptance");
            auto& row = result.rows[completed];
            row.valid = cycle;
            if (row.probes != (same_bucket ? completed + 1 : 1) || row.scans != TABLE_DEPTH)
                fail("unexpected LOOKUP or BBO_SCAN count");
            if (row.valid - row.book != row.probes + 1 + row.scans)
                fail("unexpected Add latency");
        }
        if (completed == refs.size() && ++drain > 512) {
            dut.final();
            return result;
        }
    }
    throw std::runtime_error(name + " timeout");
}

static void report(const Run& run, std::ostream& csv) {
    const auto& rows = run.rows;
    const auto count = rows.size();
    unsigned probes = 0, e2e = 0, tail = 0, book = 0;
    unsigned previous = 0;
    for (const auto& r : rows) {
        probes += r.probes;
        e2e += r.valid - r.first;
        tail += r.valid - r.last;
        book += r.valid - r.book;
        csv << run.name << ',' << r.ref << ',' << r.first << ',' << r.last << ','
            << r.book << ',' << r.valid << ',' << r.fire << ',' << r.probes << ','
            << r.scans << ',' << r.valid - r.first << ',' << r.valid - r.last << ','
            << r.valid - r.book << ',';
        if (previous) csv << r.fire - previous;
        csv << '\n';
        previous = r.fire;
    }
    const double n = count;
    std::cout << std::fixed << std::setprecision(3)
              << "[PASS] " << run.name << " BBOs=" << count << " probes=" << probes
              << " input_stalls=" << run.input_stalls << " mean cycles:"
              << " first_to_valid=" << e2e / n << " last_to_valid=" << tail / n
              << " last_to_book=" << (tail - book) / n
              << " book_to_valid=" << book / n;
    if (count > 1) {
        std::cout << " output_gap=" << run.mean_gap()
                  << " BBOs/1000_cycles=" << 1000 / run.mean_gap();
    }
    std::cout << '\n';
}

}  // namespace

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    try {
        if (argc != 2) throw std::runtime_error("Usage: sim_perf OUTPUT.csv");
        std::vector<uint64_t> collisions;
        for (uint64_t i = 0; i < 64; ++i) collisions.push_back((i << 7) | 7);
        const auto single = measure("single", {7});
        const auto distinct = measure("distinct", distinct_refs());
        const auto clustered = measure("slot7", collisions, true);

        std::ofstream csv;
        csv.exceptions(std::ios::badbit | std::ios::failbit);
        csv.open(argv[1]);
        csv << "scenario,ref,first_byte,last_byte,book_accept,bbo_valid,bbo_fire,"
               "lookup_cycles,scan_cycles,first_to_valid,last_to_valid,book_to_valid,output_gap\n";
        report(single, csv);
        report(distinct, csv);
        report(clustered, csv);
        csv.close();
        std::cout << "Slot 7 throughput relative to distinct: "
                  << 100 * distinct.mean_gap() / clustered.mean_gap() << "%\n";
        std::cout << "Per-event measurements: " << argv[1] << '\n';
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "[FAIL] " << e.what() << '\n';
        return 1;
    }
}
