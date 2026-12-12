#include "Vorder_book.h"
#include "verilated.h"

#include <cstdint>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

/*
- V e r i l a t i o n   R e p o r t: Verilator 5.050 2026-07-01 rev v5.050
- Verilator: Built from 0.000 MB sources in 0 modules, into 0.000 MB in 0 C++ files needing 0.000 MB
- Verilator: Walltime 0.910 s (elab=0.000, cvt=0.000, bld=0.908); cpu 0.001 s on 24 threads; allocated 20.758 MB
./obj_orderbook/sim_orderbook
[PASS] ADD / MPID / price selection / aggregation
[PASS] Partial / full execution and cancellation
[PASS] Delete best order / empty book
[PASS] Collision / wrap-around / tombstone reuse
[PASS] Input isolation / output backpressure
[PASS] Unknown order / sticky status
[PASS] Quantity underflow / no invalid mutation
[PASS] Duplicate order at occupied slot
[PASS] Zero-share ADD rejection
[PASS] Full table / 128-probe limit / 39-bit quantity
[PASS] Final-slot match and final-slot insertion
[PASS] All-tombstone lookup / fast insertion
[PASS] Reset / stale state removal
[PASS] U: relocation / BUY inheritance / new and old references
[PASS] U: same-slot / SELL inheritance / chained replacement
[PASS] U: stale free_idx / collision / probe-chain integrity
[PASS] U: tombstone destination / best-price aggregation
[PASS] U: second-lookup wrap-around
[PASS] U: invalid old ref / identical ref / zero shares / sticky status
[PASS] U: detectable duplicate / failed commit atomicity
[PASS] U: full table / 128+128 probes / 39-bit sum / backpressure
[PASS] U: replacement in tombstone-saturated table
[PASS] Randomized differential testing (1000 events + drain)

========================================
ALL ORDER BOOK TESTS PASSED
Test groups:     23
Events tested:   1871
Replace events:  412
Rejected events: 15
Clock cycles:    349402
========================================
*/

// TickFlow M5b -- black-box functional and cycle-level regression.
constexpr uint8_t MSG_ADD = 'A', MSG_ADD_MPID = 'F';
constexpr uint8_t MSG_EXEC = 'E', MSG_EXEC_P = 'C', MSG_CANCEL = 'X';
constexpr uint8_t MSG_DELETE = 'D', MSG_REPLACE = 'U';
constexpr unsigned TABLE_DEPTH = 128;
constexpr unsigned TIMEOUT = 512;  // U can require 386 cycles to m_tvalid.
constexpr bool BUY = true, SELL = false;

struct Event {
    uint8_t type = 0;
    uint64_t ref = 0;
    uint32_t shares = 0;
    uint32_t price = 0;
    bool side = BUY;
    uint64_t new_ref = 0;
};

struct Order {
    bool side;
    uint32_t price;
    uint32_t shares;
};

struct Quote {
    bool valid = false;
    uint32_t price = 0;
    uint64_t shares = 0;
};

struct BBO {
    Quote bid;
    Quote ask;
};

// Independent reference model. No physical slots, probing, or tombstones.
// Duplicate refs are rejected by the model; negative duplicate tests are
// deliberately constructed to be detectable under RTL's Fast Insert contract.
class GoldenModel {
    std::unordered_map<uint64_t, Order> orders;

public:
    void reset() { orders.clear(); }

    bool apply(const Event& e) {
        auto it = orders.find(e.ref);
        switch (e.type) {
        case MSG_ADD:
        case MSG_ADD_MPID:
            if (it != orders.end() || orders.size() >= TABLE_DEPTH ||
                e.shares == 0)
                return false;
            orders.emplace(e.ref, Order{e.side, e.price, e.shares});
            return true;

        case MSG_EXEC:
        case MSG_EXEC_P:
        case MSG_CANCEL:
            if (it == orders.end() || e.shares > it->second.shares)
                return false;
            if (e.shares == it->second.shares)
                orders.erase(it);
            else
                it->second.shares -= e.shares;
            return true;

        case MSG_DELETE:
            if (it == orders.end()) return false;
            orders.erase(it);
            return true;

        case MSG_REPLACE: {
            // Validate before changing anything. Replacement does not
            // increase active order count, even when the table is full.
            if (it == orders.end() || e.new_ref == e.ref ||
                e.shares == 0 || orders.count(e.new_ref))
                return false;

            const Order replacement{it->second.side, e.price, e.shares};
            orders.erase(it);
            orders.emplace(e.new_ref, replacement);
            return true;
        }

        default:
            return false;
        }
    }

    BBO get_bbo() const {
        BBO result;
        for (const auto& item : orders) {
            const Order& o = item.second;
            Quote& q = o.side == BUY ? result.bid : result.ask;
            const bool better = !q.valid ||
                (o.side == BUY ? o.price > q.price : o.price < q.price);
            if (better) {
                q = Quote{true, o.price, o.shares};
            } else if (o.price == q.price) {
                q.shares += o.shares;
            }
        }
        return result;
    }
};

class Testbench {
    Vorder_book dut;
    GoldenModel golden;
    uint64_t cycles = 0;
    unsigned events = 0;
    unsigned replace_events = 0;
    unsigned rejected_events = 0;
    unsigned groups = 0;
    bool expected_status = true;
    std::string context;

    void require(bool condition, const std::string& message) {
        if (!condition)
            throw std::runtime_error(context + ": " + message);
    }

    void tick() {
        dut.clk = 0; dut.eval();
        dut.clk = 1; dut.eval();
        dut.clk = 0; dut.eval();
        ++cycles;
    }

    void drive(const Event& e) {
        dut.s_msg_type = e.type;
        dut.s_stock_locate = 1;
        dut.s_order_ref = e.ref;
        dut.s_new_order_ref = e.new_ref;
        dut.s_side = e.side;
        dut.s_shares = e.shares;
        dut.s_price = e.price;
    }

    void check_quote(const std::string& name, const Quote& q,
                     bool valid, uint32_t price, uint64_t shares) {
        const bool ok = q.valid == valid && q.price == price &&
                        q.shares == shares;
        if (!ok) {
            std::cerr << "\n" << name << " mismatch\n"
                      << "Expected: valid=" << q.valid
                      << " price=" << q.price << " shares=" << q.shares << '\n'
                      << "Actual:   valid=" << valid
                      << " price=" << price << " shares=" << shares << '\n';
        }
        require(ok, name + " mismatch");
    }

    void check_bbo() {
        require(dut.m_tvalid, "BBO output is not valid");
        const BBO bbo = golden.get_bbo();
        check_quote("BID", bbo.bid, dut.m_bid_valid,
                    dut.m_bid_price, dut.m_bid_share);
        check_quote("ASK", bbo.ask, dut.m_ask_valid,
                    dut.m_ask_price, dut.m_ask_share);
        require(bool(dut.m_status_stable) == expected_status,
                "Unexpected m_status_stable");
    }

public:
    void reset() {
        context = "RESET";
        golden.reset();
        expected_status = true;
        dut.clk = 0;
        dut.rst_n = 1;
        dut.s_tvalid = 0;
        dut.m_tready = 0;
        drive(Event{});
        dut.eval();
        dut.rst_n = 0;
        for (int i = 0; i < 3; ++i) tick();
        dut.rst_n = 1;
        dut.eval();
        require(dut.s_tready, "Not ready after reset");
        require(!dut.m_tvalid, "Unexpected output after reset");
        require(dut.m_status_stable, "Invalid reset status");
        require(!dut.m_bid_valid && !dut.m_ask_valid,
                "Reset did not clear BBO validity");
    }

    // old_probes: optional exact first-lookup cycle count.
    // new_probes: optional exact second-lookup cycle count (U only).
    // U rejected in UPDATE uses new_probes=0; U rejected in
    // REPLACE_COMMIT uses its actual new_probes.
    // Latency is measured from accepted input to m_tvalid or IDLE.
    void run(const Event& e, bool expected_ok = true,
             unsigned stall_cycles = 0, unsigned old_probes = 0,
             unsigned new_probes = 0) {
        ++events;
        if (e.type == MSG_REPLACE) ++replace_events;
        if (!expected_ok) ++rejected_events;

        context = "Event #" + std::to_string(events) +
                  " type=" + std::string(1, char(e.type)) +
                  " ref=" + std::to_string(e.ref);
        if (e.type == MSG_REPLACE)
            context += " new_ref=" + std::to_string(e.new_ref);

        require(golden.apply(e) == expected_ok,
                "Incorrect test expectation (Golden Model)");
        const bool previous_status = expected_status;
        if (!expected_ok) expected_status = false;

        // Input handshake.
        dut.m_tready = 0;
        drive(e);
        dut.s_tvalid = 1;
        dut.eval();
        require(dut.s_tready && !dut.m_tvalid, "DUT is not idle");
        tick();
        const uint64_t accepted_at = cycles;

        // Poison every payload field immediately after input handshake.
        // RTL must use curr_msg, including new_order_ref.
        dut.s_tvalid = 0;
        drive(Event{MSG_ADD, 0xDEADBEEF12345678ULL,
                    999999, 888888, !e.side, 0xBAD0ULL});
        dut.s_stock_locate = 0xFFFF;
        dut.eval();

        unsigned waited = 0;
        for (;;) {
            if (expected_ok && dut.m_tvalid) {
                require(!dut.s_tready, "Input ready before output handshake");
                break;
            }
            if (!expected_ok && dut.s_tready) {
                require(!dut.m_tvalid, "Rejected event produced BBO");
                break;
            }

            require(!dut.s_tready, "Premature return to IDLE");
            require(!dut.m_tvalid, "Unexpected BBO for rejected event");
            require(bool(dut.m_status_stable) == previous_status,
                    "Status changed before transaction finished");
            require(waited < TIMEOUT, "Processing timeout");
            tick();
            ++waited;
        }

        if (old_probes != 0) {
            uint64_t expected_latency = old_probes + 1;
            if (new_probes != 0)
                expected_latency += new_probes + 1;
            if (expected_ok)
                expected_latency += TABLE_DEPTH;
            const auto actual_latency = cycles - accepted_at;
            require(actual_latency == expected_latency,
                    "Latency mismatch: expected=" +
                    std::to_string(expected_latency) + " actual=" +
                    std::to_string(actual_latency));
        }

        if (!expected_ok) {
            require(!dut.m_status_stable, "Error did not clear sticky status");
            return;
        }

        check_bbo();

        // Hold m_tready low and verify the complete output payload stays put.
        for (unsigned i = 0; i < stall_cycles; ++i) {
            tick();
            require(!dut.s_tready, "Input ready during output stall");
            check_bbo();
        }

        // Exactly one output handshake per successful event.
        dut.m_tready = 1;
        dut.eval();
        tick();
        require(!dut.m_tvalid, "Unexpected extra output after handshake");
        require(dut.s_tready, "DUT failed to return to IDLE");
        require(bool(dut.m_status_stable) == expected_status,
                "Status changed at output handshake");
        dut.m_tready = 0;
        dut.eval();
    }

    void pass(const std::string& name) {
        ++groups;
        std::cout << "[PASS] " << name << '\n';
    }

    void finish() {
        dut.final();
        std::cout << "\n========================================\n"
                  << "ALL ORDER BOOK TESTS PASSED\n"
                  << "Test groups:     " << groups << '\n'
                  << "Events tested:   " << events << '\n'
                  << "Replace events:  " << replace_events << '\n'
                  << "Rejected events: " << rejected_events << '\n'
                  << "Clock cycles:    " << cycles << '\n'
                  << "========================================\n";
    }
};

// Preserve M5a directed regression. The old "unsupported U" case is
// superseded by the actual U tests below.
void regression_tests(Testbench& tb) {
    tb.reset();
    tb.run({MSG_ADD, 2, 100, 100, BUY});
    tb.run({MSG_ADD_MPID, 130, 200, 100, BUY});
    tb.run({MSG_ADD, 3, 50, 101, BUY});
    tb.run({MSG_ADD, 4, 80, 105, SELL});
    tb.run({MSG_ADD, 5, 90, 104, SELL});
    tb.run({MSG_ADD, 6, 110, 104, SELL});
    tb.pass("ADD / MPID / price selection / aggregation");

    tb.run({MSG_EXEC, 3, 20});
    tb.run({MSG_EXEC_P, 3, 10, 999});
    tb.run({MSG_CANCEL, 3, 20});
    tb.run({MSG_EXEC_P, 130, 50, 999});
    tb.run({MSG_CANCEL, 5, 90});
    tb.pass("Partial / full execution and cancellation");

    tb.run({MSG_DELETE, 6});
    tb.run({MSG_DELETE, 4});
    tb.run({MSG_DELETE, 2});
    tb.run({MSG_DELETE, 130});
    tb.pass("Delete best order / empty book");

    tb.reset();
    tb.run({MSG_ADD, 127, 100, 100, BUY}, true, 0, 1);
    tb.run({MSG_ADD, 255, 200, 101, BUY}, true, 0, 2);
    tb.run({MSG_ADD, 383, 300, 102, SELL}, true, 0, 3);
    tb.run({MSG_DELETE, 127}, true, 0, 1);
    tb.run({MSG_EXEC, 383, 100}, true, 0, 3);
    tb.run({MSG_ADD, 511, 400, 103, BUY}, true, 0, 1);
    tb.run({MSG_DELETE, 255}, true, 0, 2);
    tb.pass("Collision / wrap-around / tombstone reuse");

    tb.reset();
    tb.run({MSG_ADD, 10, 500, 100, BUY}, true, 32, 1);
    tb.run({MSG_ADD, 11, 200, 101, SELL}, true, 16, 1);
    tb.run({MSG_EXEC, 10, 100}, true, 64, 1);
    tb.pass("Input isolation / output backpressure");

    tb.reset();
    tb.run({MSG_DELETE, 999}, false, 0, 1);
    tb.run({MSG_ADD, 1, 100, 100, BUY});
    tb.pass("Unknown order / sticky status");

    tb.reset();
    tb.run({MSG_ADD, 1, 100, 100, BUY});
    tb.run({MSG_EXEC, 1, 101}, false);
    tb.run({MSG_ADD, 2, 200, 100, BUY});
    tb.pass("Quantity underflow / no invalid mutation");

    tb.reset();
    tb.run({MSG_ADD, 1, 100, 100, BUY});
    tb.run({MSG_ADD, 1, 200, 101, SELL}, false);
    tb.run({MSG_ADD, 2, 50, 100, BUY});
    tb.pass("Duplicate order at occupied slot");

    tb.reset();
    tb.run({MSG_ADD, 1, 0, 100, BUY}, false);
    tb.run({MSG_ADD, 2, 50, 100, BUY});
    tb.pass("Zero-share ADD rejection");

    tb.reset();
    constexpr uint32_t MAX_SHARES = 0xFFFFFFFFu;
    for (unsigned i = 0; i < TABLE_DEPTH; ++i) {
        const uint64_t ref = 127ULL + 128ULL * i;
        tb.run({MSG_ADD, ref, MAX_SHARES, 100, BUY}, true, 0, i + 1);
    }
    const uint64_t new_ref = 127ULL + 128ULL * TABLE_DEPTH;
    tb.run({MSG_ADD, new_ref, 100, 101, BUY}, false, 0, 128);
    tb.pass("Full table / 128-probe limit / 39-bit quantity");

    const uint64_t last_ref = 127ULL + 128ULL * (TABLE_DEPTH - 1);
    tb.run({MSG_DELETE, last_ref}, true, 0, 128);
    tb.run({MSG_ADD, new_ref, 100, 101, BUY}, true, 0, 128);
    tb.pass("Final-slot match and final-slot insertion");

    for (unsigned i = 0; i < TABLE_DEPTH - 1; ++i) {
        const uint64_t ref = 127ULL + 128ULL * i;
        tb.run({MSG_DELETE, ref}, true, 0, i + 1);
    }
    tb.run({MSG_DELETE, new_ref}, true, 0, 128);
    tb.run({MSG_DELETE, 999999}, false, 0, 128);
    tb.run({MSG_ADD, 777, 100, 200, BUY}, true, 0, 1);
    tb.pass("All-tombstone lookup / fast insertion");

    tb.reset();
    tb.run({MSG_ADD, 777, 500, 300, SELL}, true, 0, 1);
    tb.run({MSG_DELETE, 777});
    tb.pass("Reset / stale state removal");
}

void replace_tests(Testbench& tb) {
    // 1. Different physical slot, BUY inherits despite input SELL.
    // New ref must be usable by every subsequent order-update operation.
    tb.reset();
    tb.run({MSG_ADD, 130, 500, 100, BUY});
    tb.run({MSG_ADD, 135, 100, 110, SELL});
    // New ref 136 hashes to slot 8 (empty); not slot 2.
    tb.run({MSG_REPLACE, 130, 300, 105, SELL, 136}, true, 32, 1, 1);
    tb.run({MSG_EXEC, 136, 50}, true, 0, 1);
    tb.run({MSG_EXEC_P, 136, 50, 999}, true, 0, 1);
    tb.run({MSG_CANCEL, 136, 100}, true, 0, 1);
    tb.run({MSG_DELETE, 136}, true, 0, 1);
    tb.run({MSG_DELETE, 130}, false, 0, 2);  // slot 2 DEL, slot 3 EMPTY
    tb.run({MSG_DELETE, 135}, true, 0, 1);
    tb.pass("U: relocation / BUY inheritance / new and old references");

    // 2. Same-slot replacement, SELL inherits despite input BUY.
    // Also test chained replacements before an eventual full execution.
    tb.reset();
    tb.run({MSG_ADD_MPID, 130, 500, 105, SELL}, true, 0, 1);
    tb.run({MSG_REPLACE, 130, 200, 104, BUY, 258}, true, 16, 1, 1);
    tb.run({MSG_REPLACE, 258, 700, 106, BUY, 386}, true, 0, 1, 1);
    tb.run({MSG_DELETE, 258}, false, 0, 2);
    tb.run({MSG_EXEC, 386, 700}, true, 0, 1);
    tb.pass("U: same-slot / SELL inheritance / chained replacement");

    // 3. Old lookup crosses a tombstone, then new lookup hits a collision.
    // The stale free_idx from the old lookup must not be used.
    tb.reset();
    tb.run({MSG_ADD, 130, 50, 100, BUY});   // slot 2
    tb.run({MSG_ADD, 258, 300, 102, BUY});  // slot 3
    tb.run({MSG_ADD, 386, 100, 101, BUY});  // slot 4
    tb.run({MSG_ADD, 5, 100, 110, SELL});   // slot 5
    tb.run({MSG_DELETE, 130});             // slot 2 tombstone
    tb.run({MSG_REPLACE, 258, 200, 103, SELL, 133}, true, 0, 2, 2);
    // new ref 133 must be at slot 6; old slot 3 must remain a tombstone.
    tb.run({MSG_EXEC, 133, 50}, true, 0, 2);
    tb.run({MSG_CANCEL, 386, 10}, true, 0, 3);
    tb.run({MSG_DELETE, 258}, false, 0, 6); // slots 2..7; slot 7 EMPTY
    tb.run({MSG_DELETE, 133}, true, 0, 2);
    tb.pass("U: stale free_idx / collision / probe-chain integrity");

    // 4. Destination is a tombstone, and replacement changes BBO ranking.
    tb.reset();
    tb.run({MSG_ADD, 2, 100, 110, BUY});
    tb.run({MSG_ADD, 3, 200, 100, BUY});
    tb.run({MSG_ADD, 7, 80, 120, SELL});
    tb.run({MSG_DELETE, 7});
    tb.run({MSG_REPLACE, 2, 300, 100, SELL, 135}, true, 0, 1, 1);
    // Both BUY orders are now at 100, aggregate quantity 500.
    tb.run({MSG_CANCEL, 135, 100}, true, 0, 1);
    tb.run({MSG_DELETE, 3});
    tb.run({MSG_DELETE, 135});
    tb.pass("U: tombstone destination / best-price aggregation");

    // 5. Replacement whose second lookup wraps 127 -> 0.
    tb.reset();
    tb.run({MSG_ADD, 2, 100, 100, BUY});
    tb.run({MSG_ADD, 127, 200, 110, SELL});
    tb.run({MSG_REPLACE, 2, 150, 101, SELL, 255}, true, 0, 1, 2);
    tb.run({MSG_EXEC, 255, 50}, true, 0, 2);
    tb.run({MSG_DELETE, 127});
    tb.run({MSG_DELETE, 255}, true, 0, 2);
    tb.pass("U: second-lookup wrap-around");

    // 6. UPDATE rejects three invalid forms, never enters a second lookup.
    // The original order must remain usable with its original shares.
    tb.reset();
    tb.run({MSG_ADD, 1, 500, 100, BUY});
    tb.run({MSG_REPLACE, 99, 100, 105, SELL, 100}, false, 0, 1);
    tb.run({MSG_REPLACE, 1, 200, 105, SELL, 1}, false, 0, 1);
    tb.run({MSG_REPLACE, 1, 0, 105, SELL, 2}, false, 0, 1);
    tb.run({MSG_EXEC, 1, 499}, true, 0, 1);
    tb.run({MSG_EXEC, 1, 1}, true, 0, 1);
    tb.pass("U: invalid old ref / identical ref / zero shares / sticky status");

    // 7. Duplicate new ref encountered on second lookup. First lookup
    // records a tombstone: this catches a failure to clear free_found.
    tb.reset();
    tb.run({MSG_ADD, 130, 100, 100, BUY});  // slot 2
    tb.run({MSG_ADD, 258, 300, 101, BUY});  // slot 3
    tb.run({MSG_ADD, 133, 200, 110, SELL}); // slot 5
    tb.run({MSG_DELETE, 130});
    tb.run({MSG_REPLACE, 258, 999, 999, SELL, 133}, false, 0, 2, 1);
    // Both original orders must survive the rejected transaction.
    tb.run({MSG_EXEC, 258, 299}, true, 0, 2);
    tb.run({MSG_EXEC, 133, 199}, true, 0, 1);
    tb.run({MSG_DELETE, 258}, true, 0, 2);
    tb.run({MSG_DELETE, 133}, true, 0, 1);
    tb.pass("U: detectable duplicate / failed commit atomicity");

    // 8. Full table. All old keys hash to 127.
    // Old and new lookups both take 128 cycles; replace reuses old slot 126.
    tb.reset();
    constexpr uint32_t MAX_SHARES = 0xFFFFFFFFu;
    for (unsigned i = 0; i < TABLE_DEPTH; ++i) {
        tb.run({MSG_ADD, 127ULL + 128ULL * i,
                MAX_SHARES, 100, BUY}, true, 0, i + 1);
    }
    const uint64_t old_ref = 127ULL + 128ULL * 127;
    const uint64_t new_ref = 127ULL + 128ULL * 128;
    tb.run({MSG_REPLACE, old_ref, MAX_SHARES, 100, SELL, new_ref},
           true, 64, 128, 128);
    // Successful U did not consume an extra slot.
    tb.run({MSG_ADD, 127ULL + 128ULL * 129, 1, 99, BUY}, false, 0, 128);
    tb.run({MSG_DELETE, old_ref}, false, 0, 128);
    tb.run({MSG_EXEC, new_ref, 1}, true, 0, 128);
    tb.run({MSG_DELETE, new_ref}, true, 0, 128);
    tb.pass("U: full table / 128+128 probes / 39-bit sum / backpressure");

    // 9. After all original slots become tombstones, a replacement must
    // still choose the first reusable position.
    tb.reset();
    for (unsigned i = 0; i < TABLE_DEPTH; ++i)
        tb.run({MSG_ADD, 1000ULL + i, 1, 100, BUY});
    for (unsigned i = 0; i < TABLE_DEPTH; ++i)
        tb.run({MSG_DELETE, 1000ULL + i});
    tb.run({MSG_ADD, 3000, 20, 200, SELL}, true, 0, 1);
    tb.run({MSG_REPLACE, 3000, 40, 199, BUY, 3001}, true, 0, 1, 1);
    tb.run({MSG_EXEC, 3001, 40}, true, 0, 1);
    tb.pass("U: replacement in tombstone-saturated table");
}

// Seeded valid traffic. Unique refs within the run satisfy Fast Insert.
// Separate lightweight generator state is used only to choose valid events;
// all expected BBOs are calculated independently by GoldenModel.
void randomized_tests(Testbench& tb) {
    constexpr uint32_t SEED = 0x5449434Bu;
    constexpr unsigned RANDOM_EVENTS = 1000;
    std::mt19937 rng(SEED);

    struct Live {
        uint64_t ref;
        uint32_t shares;
        bool side;
    };
    std::vector<Live> live;
    uint64_t serial = 1000000;

    // Bias the low bits toward a small set of hash buckets.
    auto next_ref = [&]() -> uint64_t {
        return (serial++ << 7) | (rng() % 16u);
    };
    auto qty = [&]() -> uint32_t {
        return 1u + static_cast<uint32_t>(rng() % 10000u);
    };
    auto price = [&]() -> uint32_t {
        return 100u + static_cast<uint32_t>(rng() % 16u);
    };

    tb.reset();
    for (unsigned i = 0; i < RANDOM_EVENTS; ++i) {
        const unsigned action = rng() % 100u;
        const unsigned stall = (i % 29 == 0) ? 8 : 0;

        if (live.empty() || (action < 35 && live.size() < TABLE_DEPTH)) {
            const uint64_t ref = next_ref();
            const uint32_t q = qty();
            const bool side = (rng() & 1u) != 0;
            const uint8_t type = (rng() & 1u) ? MSG_ADD : MSG_ADD_MPID;
            tb.run({type, ref, q, price(), side}, true, stall);
            live.push_back({ref, q, side});
            continue;
        }

        const auto j = static_cast<std::size_t>(rng() % live.size());
        Live& o = live[j];

        if (action < 60) {
            const uint64_t ref = next_ref();
            const uint32_t q = qty();
            tb.run({MSG_REPLACE, o.ref, q, price(), !o.side, ref},
                   true, stall);
            o.ref = ref;
            o.shares = q;
        } else if (action < 90) {
            const uint8_t types[] = {MSG_EXEC, MSG_EXEC_P, MSG_CANCEL};
            const uint8_t type = types[rng() % 3u];
            const uint32_t q = 1u + static_cast<uint32_t>(rng() % o.shares);
            tb.run({type, o.ref, q, 999}, true, stall);
            o.shares -= q;
            if (o.shares == 0) {
                live[j] = live.back();
                live.pop_back();
            }
        } else {
            tb.run({MSG_DELETE, o.ref}, true, stall);
            live[j] = live.back();
            live.pop_back();
        }
    }

    // Drain all live orders to expose hidden or incorrectly retained entries.
    while (!live.empty()) {
        tb.run({MSG_DELETE, live.back().ref});
        live.pop_back();
    }

    tb.pass("Randomized differential testing (1000 events + drain)");
}

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    try {
        Testbench tb;
        regression_tests(tb);
        replace_tests(tb);
        randomized_tests(tb);
        tb.finish();
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "\n[FAIL] " << e.what() << '\n';
        return 1;
    }
}
