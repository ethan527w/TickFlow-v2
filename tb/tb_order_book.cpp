
#include "Vorder_book.h"
#include "verilated.h"

#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unordered_map>

/*
- V e r i l a t i o n   R e p o r t: Verilator 5.050 2026-07-01 rev v5.050
- Verilator: Built from 0.039 MB sources in 2 modules, into 0.108 MB in 8 C++ files needing 0.000 MB
- Verilator: Walltime 3.037 s (elab=0.001, cvt=0.009, bld=3.021); cpu 0.018 s on 24 threads; allocated 391.910 MB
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
[PASS] Deferred Replace / sticky error
[PASS] Full table / 128-probe limit / 39-bit quantity
[PASS] Final-slot match and final-slot insertion
[PASS] All-tombstone lookup / fast insertion
[PASS] Reset / stale state removal

========================================
ALL ORDER BOOK TESTS PASSED
Events tested: 301
Clock cycles:  55754
========================================
*/

// ============================================================
// ITCH message types
// ============================================================

constexpr uint8_t MSG_ADD      = 'A';
constexpr uint8_t MSG_ADD_MPID = 'F';
constexpr uint8_t MSG_EXEC     = 'E';
constexpr uint8_t MSG_EXEC_P   = 'C';
constexpr uint8_t MSG_CANCEL   = 'X';
constexpr uint8_t MSG_DELETE   = 'D';
constexpr uint8_t MSG_REPLACE  = 'U';

constexpr unsigned TABLE_DEPTH = 128;
constexpr unsigned TIMEOUT = 300;

constexpr bool BUY  = true;
constexpr bool SELL = false;

// ============================================================
// Data structures
// ============================================================

struct Event {
    uint8_t type;
    uint64_t ref;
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

// ============================================================
// Golden Model
// ============================================================

class GoldenModel {
private:
    std::unordered_map<uint64_t, Order> orders;

public:
    void reset() {
        orders.clear();
    }

    bool apply(const Event& e) {
        auto it = orders.find(e.ref);

        switch (e.type) {

            case MSG_ADD:
            case MSG_ADD_MPID:
                if (it != orders.end() ||
                    orders.size() >= TABLE_DEPTH ||
                    e.shares == 0) {
                    return false;
                }

                orders.emplace(
                    e.ref,
                    Order{e.side, e.price, e.shares}
                );
                return true;

            case MSG_EXEC:
            case MSG_EXEC_P:
            case MSG_CANCEL:
                if (it == orders.end()) {
                    return false;
                }

                if (e.shares > it->second.shares) {
                    return false;
                }

                if (e.shares == it->second.shares) {
                    orders.erase(it);
                } else {
                    it->second.shares -= e.shares;
                }

                return true;

            case MSG_DELETE:
                if (it == orders.end()) {
                    return false;
                }

                orders.erase(it);
                return true;

            default:
                // Replace is not implemented in V1.
                return false;
        }
    }

    BBO get_bbo() const {
        BBO result;

        for (const auto& item : orders) {
            const Order& order = item.second;

            Quote& best = order.side == BUY
                        ? result.bid
                        : result.ask;

            bool better = !best.valid ||
                (order.side == BUY
                    ? order.price > best.price
                    : order.price < best.price);

            if (better) {
                best.valid = true;
                best.price = order.price;
                best.shares = order.shares;
            } else if (order.price == best.price) {
                best.shares += order.shares;
            }
        }

        return result;
    }
};

// ============================================================
// Testbench
// ============================================================

class Testbench {
private:
    Vorder_book dut;
    GoldenModel golden;

    uint64_t cycles = 0;
    unsigned events = 0;

    bool expected_status = true;
    std::string context;

    void require(bool condition, const std::string& message) {
        if (!condition) {
            throw std::runtime_error(
                context + ": " + message
            );
        }
    }

    void tick() {
        dut.clk = 0;
        dut.eval();

        dut.clk = 1;
        dut.eval();

        dut.clk = 0;
        dut.eval();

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

    void check_quote(
        const std::string& name,
        const Quote& expected,
        bool actual_valid,
        uint32_t actual_price,
        uint64_t actual_shares
    ) {
        bool correct =
            actual_valid == expected.valid &&
            actual_price == expected.price &&
            actual_shares == expected.shares;

        if (!correct) {
            std::cerr
                << "\n" << name << " mismatch\n"
                << "Expected: valid=" << expected.valid
                << " price=" << expected.price
                << " shares=" << expected.shares << "\n"
                << "Actual:   valid=" << actual_valid
                << " price=" << actual_price
                << " shares=" << actual_shares << "\n";
        }

        require(correct, name + " mismatch");
    }

    void check_bbo() {
        require(dut.m_tvalid, "BBO output is not valid");

        const BBO expected = golden.get_bbo();

        check_quote(
            "BID",
            expected.bid,
            dut.m_bid_valid,
            dut.m_bid_price,
            dut.m_bid_share
        );

        check_quote(
            "ASK",
            expected.ask,
            dut.m_ask_valid,
            dut.m_ask_price,
            dut.m_ask_share
        );

        require(
            bool(dut.m_status_stable) == expected_status,
            "Unexpected m_status_stable"
        );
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

        for (int i = 0; i < 3; ++i) {
            tick();
        }

        dut.rst_n = 1;
        dut.eval();

        require(dut.s_tready, "Not ready after reset");
        require(!dut.m_tvalid, "Unexpected output after reset");
        require(dut.m_status_stable, "Invalid reset status");
    }

    // expected_ok:
    //     Whether this event should successfully update the book.
    //
    // stall_cycles:
    //     Number of cycles to hold output backpressure.
    //
    // expected_probes:
    //     Optional exact lookup latency check.
    //     Zero disables the check.

    void run(
        const Event& e,
        bool expected_ok = true,
        unsigned stall_cycles = 0,
        unsigned expected_probes = 0
    ) {
        ++events;

        context =
            "Event #" + std::to_string(events) +
            " type=" + std::string(1, char(e.type)) +
            " ref=" + std::to_string(e.ref);

        const bool model_ok = golden.apply(e);

        require(
            model_ok == expected_ok,
            "Incorrect test expectation"
        );

        if (!expected_ok) {
            expected_status = false;
        }

        // ----------------------------------------------------
        // Send one event
        // ----------------------------------------------------

        dut.m_tready = 0;
        drive(e);
        dut.s_tvalid = 1;
        dut.eval();

        require(dut.s_tready, "DUT is not ready");

        tick();

        const uint64_t accepted_at = cycles;

        // Change upstream data immediately after handshake.
        // The DUT must use its internally captured curr_msg.

        dut.s_tvalid = 0;

        drive(Event{
            MSG_ADD,
            0xDEADBEEF12345678ULL,
            999999,
            888888,
            SELL,
            123456
        });

        dut.eval();

        // ----------------------------------------------------
        // Wait for processing to finish
        // ----------------------------------------------------

        bool finished = false;

        for (unsigned i = 0; i < TIMEOUT; ++i) {

            if (expected_ok && dut.m_tvalid) {
                finished = true;
                break;
            }

            if (!expected_ok && dut.s_tready) {
                finished = true;
                break;
            }

            require(
                !dut.s_tready,
                "DUT returned to IDLE prematurely"
            );

            require(
                !dut.m_tvalid,
                "Unexpected output for rejected event"
            );

            tick();
        }

        require(finished, "Processing timeout");

        // ----------------------------------------------------
        // Rejected event
        // ----------------------------------------------------

        if (!expected_ok) {
            require(
                !dut.m_tvalid,
                "Rejected event produced BBO"
            );

            require(
                !dut.m_status_stable,
                "Rejected event did not clear status"
            );

            if (expected_probes != 0) {
                require(
                    cycles - accepted_at ==
                        expected_probes + 1,
                    "Unexpected rejected-event latency"
                );
            }

            return;
        }

        // ----------------------------------------------------
        // Successful event
        // ----------------------------------------------------

        if (expected_probes != 0) {
            require(
                cycles - accepted_at ==
                    expected_probes + 129,
                "Unexpected lookup/BBO latency"
            );
        }

        require(
            !dut.s_tready,
            "Input ready asserted before output handshake"
        );

        check_bbo();

        // ----------------------------------------------------
        // Output backpressure test
        // ----------------------------------------------------

        for (unsigned i = 0; i < stall_cycles; ++i) {
            tick();

            require(
                !dut.s_tready,
                "Input ready asserted during output stall"
            );

            check_bbo();
        }

        // Accept output.

        dut.m_tready = 1;
        dut.eval();
        tick();

        require(
            !dut.m_tvalid,
            "Output valid remained asserted after handshake"
        );

        require(
            dut.s_tready,
            "DUT failed to return to IDLE"
        );

        dut.m_tready = 0;
        dut.eval();
    }

    void pass(const std::string& name) {
        std::cout << "[PASS] " << name << '\n';
    }

    void finish() {
        dut.final();

        std::cout
            << "\n========================================\n"
            << "ALL ORDER BOOK TESTS PASSED\n"
            << "Events tested: " << events << "\n"
            << "Clock cycles:  " << cycles << "\n"
            << "========================================\n";
    }
};

// ============================================================
// Test cases
// ============================================================

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);

    try {
        Testbench tb;

        // ----------------------------------------------------
        // Test 1: ADD, MPID, price selection and aggregation
        // ----------------------------------------------------

        tb.reset();

        tb.run({MSG_ADD,       2, 100, 100, BUY});
        tb.run({MSG_ADD_MPID, 130, 200, 100, BUY});
        tb.run({MSG_ADD,       3,  50, 101, BUY});

        tb.run({MSG_ADD,       4,  80, 105, SELL});
        tb.run({MSG_ADD,       5,  90, 104, SELL});
        tb.run({MSG_ADD,       6, 110, 104, SELL});

        tb.pass("ADD / MPID / price selection / aggregation");

        // ----------------------------------------------------
        // Test 2: Execute, Execute with Price and Cancel
        // ----------------------------------------------------

        tb.run({MSG_EXEC,   3, 20});

        // Execution price must not replace resting price.
        tb.run({MSG_EXEC_P, 3, 10, 999});

        // Fully cancel the remaining 20 shares.
        tb.run({MSG_CANCEL, 3, 20});

        // Partial execution at the best bid price.
        tb.run({MSG_EXEC_P, 130, 50, 999});

        // Remove one of the orders at best ask.
        tb.run({MSG_CANCEL, 5, 90});

        tb.pass("Partial / full execution and cancellation");

        // ----------------------------------------------------
        // Test 3: Delete and empty order book
        // ----------------------------------------------------

        tb.run({MSG_DELETE, 6});
        tb.run({MSG_DELETE, 4});

        // Ask side must now be invalid.

        tb.run({MSG_DELETE, 2});
        tb.run({MSG_DELETE, 130});

        // Both bid and ask must now be invalid.

        tb.pass("Delete best order / empty book");

        // ----------------------------------------------------
        // Test 4: Collision, wrap-around and tombstones
        // ----------------------------------------------------

        tb.reset();

        // All three keys hash to slot 127.

        tb.run({MSG_ADD, 127, 100, 100, BUY},
               true, 0, 1);

        tb.run({MSG_ADD, 255, 200, 101, BUY},
               true, 0, 2);

        tb.run({MSG_ADD, 383, 300, 102, SELL},
               true, 0, 3);

        // Expected physical placement:
        // 127 -> slot 127
        // 255 -> slot 0
        // 383 -> slot 1

        tb.run({MSG_DELETE, 127}, true, 0, 1);

        // Must search through the tombstone at slot 127.
        tb.run({MSG_EXEC, 383, 100}, true, 0, 3);

        // Fast Insert should reuse the first tombstone.
        tb.run({MSG_ADD, 511, 400, 103, BUY},
               true, 0, 1);

        tb.run({MSG_DELETE, 255}, true, 0, 2);

        tb.pass("Collision / wrap-around / tombstone reuse");

        // ----------------------------------------------------
        // Test 5: Output backpressure and input isolation
        // ----------------------------------------------------

        tb.reset();

        tb.run({MSG_ADD, 10, 500, 100, BUY},
               true, 32, 1);

        tb.run({MSG_ADD, 11, 200, 101, SELL},
               true, 16, 1);

        tb.run({MSG_EXEC, 10, 100},
               true, 64, 1);

        tb.pass("Input isolation / output backpressure");

        // ----------------------------------------------------
        // Test 6: Unknown order
        // ----------------------------------------------------

        tb.reset();

        tb.run({MSG_DELETE, 999}, false, 0, 1);

        // Legal event must not restore status.
        tb.run({MSG_ADD, 1, 100, 100, BUY});

        tb.pass("Unknown order / sticky status");

        // ----------------------------------------------------
        // Test 7: Quantity underflow
        // ----------------------------------------------------

        tb.reset();

        tb.run({MSG_ADD, 1, 100, 100, BUY});

        tb.run({MSG_EXEC, 1, 101}, false);

        // The invalid execution must not modify the book.
        tb.run({MSG_ADD, 2, 200, 100, BUY});

        tb.pass("Quantity underflow / no invalid mutation");

        // ----------------------------------------------------
        // Test 8: Detectable duplicate order
        // ----------------------------------------------------

        tb.reset();

        tb.run({MSG_ADD, 1, 100, 100, BUY});

        // Duplicate is encountered before any reusable slot.
        tb.run({MSG_ADD, 1, 200, 101, SELL}, false);

        tb.run({MSG_ADD, 2, 50, 100, BUY});

        tb.pass("Duplicate order at occupied slot");

        // ----------------------------------------------------
        // Test 9: Zero-share ADD
        // ----------------------------------------------------

        tb.reset();

        tb.run({MSG_ADD, 1, 0, 100, BUY}, false);
        tb.run({MSG_ADD, 2, 50, 100, BUY});

        tb.pass("Zero-share ADD rejection");

        // ----------------------------------------------------
        // Test 10: Unsupported Replace
        // ----------------------------------------------------

        tb.reset();

        tb.run({MSG_ADD, 1, 100, 100, BUY});

        tb.run({
            MSG_REPLACE, 1, 200, 101, BUY, 2
        }, false);

        tb.run({MSG_ADD, 3, 50, 100, BUY});

        tb.pass("Deferred Replace / sticky error");

        // ----------------------------------------------------
        // Test 11: Full table and maximum aggregated shares
        // ----------------------------------------------------

        tb.reset();

        constexpr uint32_t MAX_SHARES = 0xFFFFFFFFu;

        for (unsigned i = 0; i < TABLE_DEPTH; ++i) {

            // Every order hashes to slot 127.
            const uint64_t ref =
                127ULL + 128ULL * i;

            tb.run(
                {MSG_ADD, ref, MAX_SHARES, 100, BUY},
                true,
                0,
                i + 1
            );
        }

        // The 39-bit aggregate quantity must now equal:
        // 128 * (2^32 - 1)

        const uint64_t new_ref =
            127ULL + 128ULL * TABLE_DEPTH;

        // There is no remaining free slot.
        tb.run(
            {MSG_ADD, new_ref, 100, 101, BUY},
            false,
            0,
            128
        );

        tb.pass("Full table / 128-probe limit / 39-bit quantity");

        // ----------------------------------------------------
        // Test 12: Match at the final probe
        // ----------------------------------------------------

        const uint64_t last_ref =
            127ULL + 128ULL * (TABLE_DEPTH - 1);

        // The target is found on the 128th probe.
        tb.run({MSG_DELETE, last_ref}, true, 0, 128);

        // Reuse the only available tombstone.
        tb.run(
            {MSG_ADD, new_ref, 100, 101, BUY},
            true,
            0,
            128
        );

        tb.pass("Final-slot match and final-slot insertion");

        // ----------------------------------------------------
        // Test 13: All-tombstone table
        // ----------------------------------------------------

        for (unsigned i = 0; i < TABLE_DEPTH - 1; ++i) {
            const uint64_t ref =
                127ULL + 128ULL * i;

            tb.run({MSG_DELETE, ref}, true, 0, i + 1);
        }

        tb.run({MSG_DELETE, new_ref}, true, 0, 128);

        // All 128 slots are now tombstones.

        // A missing key must terminate after 128 probes.
        tb.run(
            {MSG_DELETE, 999999},
            false,
            0,
            128
        );

        // Fast Insert must complete in one probe.
        tb.run(
            {MSG_ADD, 777, 100, 200, BUY},
            true,
            0,
            1
        );

        tb.pass("All-tombstone lookup / fast insertion");

        // ----------------------------------------------------
        // Test 14: Reset clears stale order state
        // ----------------------------------------------------

        tb.reset();

        // Reinsert a key that existed before reset.
        tb.run({MSG_ADD, 777, 500, 300, SELL},
               true, 0, 1);

        tb.run({MSG_DELETE, 777});

        tb.pass("Reset / stale state removal");

        tb.finish();

        return 0;

    } catch (const std::exception& e) {
        std::cerr
            << "\n[FAIL] " << e.what() << "\n";

        return 1;
    }
}
