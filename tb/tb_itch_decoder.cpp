
#include "Vitch_decoder.h"
#include "verilated.h"
#include "verilated_vcd_c.h"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <iomanip>
#include <iostream>
#include <optional>
#include <random>
#include <sstream>
#include <stdexcept>
#include <vector>

/*
/*
- V e r i l a t i o n   R e p o r t: Verilator 5.050 2026-07-01 rev v5.050
- Verilator: Built from 0.034 MB sources in 2 modules, into 0.103 MB in 9 C++ files needing 0.000 MB
- Verilator: Walltime 3.071 s (elab=0.001, cvt=0.006, bld=3.058); cpu 0.015 s on 24 threads; allocated 775.254 MB
./obj_itch/sim_itch
[RUN ] 01 - Add Buy Order
[PASS] 01 - Add Buy Order
[RUN ] 02 - Add Sell Order
[PASS] 02 - Add Sell Order
[RUN ] 03 - Add Order with MPID
[PASS] 03 - Add Order with MPID
[RUN ] 04 - Order Executed
[PASS] 04 - Order Executed
[RUN ] 05 - Execution with Price
[PASS] 05 - Execution with Price
[RUN ] 06 - Order Cancel
[PASS] 06 - Order Cancel
[RUN ] 07 - Order Delete
[PASS] 07 - Order Delete
[RUN ] 08 - Order Replace
[PASS] 08 - Order Replace
[RUN ] 09 - Back-to-back messages
[PASS] 09 - Back-to-back messages
[RUN ] 10 - Unsupported message filtering
[PASS] 10 - Unsupported message filtering
[RUN ] 11 - Early TLAST and recovery
[PASS] 11 - Early TLAST and recovery
[RUN ] 12 - Late TLAST and recovery
[PASS] 12 - Late TLAST and recovery
[RUN ] 13 - Incorrect final TKEEP
[PASS] 13 - Incorrect final TKEEP
[RUN ] 14 - Sparse TKEEP
[PASS] 14 - Sparse TKEEP
[RUN ] 15 - Incorrect intermediate TKEEP
[PASS] 15 - Incorrect intermediate TKEEP
[RUN ] 16 - Directed downstream backpressure
[PASS] 16 - Directed downstream backpressure
[RUN ] 17 - Randomized traffic (200 messages)
[PASS] 17 - Randomized traffic (200 messages)
[RUN ] 18 - Reset during partial message
[PASS] 18 - Reset during partial message
[RUN ] 19 - Reset during pending output
[PASS] 19 - Reset during pending output

========== Statistics ==========
Cycles:          2144
Accepted beats:  1134
Accepted events: 229
Stalled cycles:  154

[PASS] ALL 19 M4b TESTS PASSED
*/

// ============================================================
// Part 01 - Data Structures
// ============================================================

constexpr bool BUY = true, SELL = false;

struct OrderEvent {
    uint8_t  msg_type      = 0;
    uint16_t stock_locate  = 0;
    uint64_t order_ref     = 0;
    uint64_t new_order_ref = 0;
    bool     side          = false;
    uint32_t shares        = 0;
    uint32_t price         = 0;
};

struct AxisBeat {
    uint64_t data = 0;
    uint8_t  keep = 0;
    bool     last = false;

    // Expected event becomes pending only when this beat
    // is accepted by the DUT.
    std::optional<OrderEvent> expected;
};

using Bytes = std::vector<uint8_t>;

enum class FlowMode {
    NORMAL,
    RANDOM,
    STALL_OUTPUT
};

// ============================================================
// Part 02 - Event Helpers
// ============================================================

static OrderEvent make_event(
    char type,
    uint16_t locate,
    uint64_t ref,
    bool side = false,
    uint32_t shares = 0,
    uint32_t price = 0,
    uint64_t new_ref = 0
) {
    return {
        static_cast<uint8_t>(type),
        locate,
        ref,
        new_ref,
        side,
        shares,
        price
    };
}

static bool equal_event(
    const OrderEvent& a,
    const OrderEvent& b
) {
    return a.msg_type      == b.msg_type
        && a.stock_locate  == b.stock_locate
        && a.order_ref     == b.order_ref
        && a.new_order_ref == b.new_order_ref
        && a.side          == b.side
        && a.shares        == b.shares
        && a.price         == b.price;
}

static std::string event_string(const OrderEvent& e) {
    std::ostringstream os;

    os << "type=" << static_cast<char>(e.msg_type)
       << std::hex << std::setfill('0')
       << " locate=0x" << std::setw(4) << e.stock_locate
       << " ref=0x" << std::setw(16) << e.order_ref
       << " new_ref=0x" << std::setw(16) << e.new_order_ref
       << " side=" << e.side
       << " shares=0x" << std::setw(8) << e.shares
       << " price=0x" << std::setw(8) << e.price;

    return os.str();
}

// ============================================================
// Part 03 - Big Endian Byte Generator
// ============================================================

// Append an integer in network byte order.
static void append_be(
    Bytes& bytes,
    uint64_t value,
    int num_bytes
) {
    for (int i = num_bytes - 1; i >= 0; --i) {
        bytes.push_back(
            static_cast<uint8_t>(value >> (i * 8))
        );
    }
}

static void append_ascii(
    Bytes& bytes,
    const char* text
) {
    while (*text) {
        bytes.push_back(
            static_cast<uint8_t>(*text++)
        );
    }
}

// ============================================================
// Part 04 - ITCH Message Generator
// ============================================================

static Bytes make_message(const OrderEvent& e) {

    Bytes bytes;
    size_t expected_size = 0;

    // Common fields: 19 bytes

    bytes.push_back(e.msg_type);             // Type: 1B
    append_be(bytes, e.stock_locate, 2);    // Locate: 2B
    append_be(bytes, 0x1357, 2);             // Tracking: 2B
    append_be(bytes, 0x010203040506ULL, 6);  // Timestamp: 6B
    append_be(bytes, e.order_ref, 8);       // Order Ref: 8B

    switch (e.msg_type) {

        // ----------------------------------------------------
        // A / F - Add Order
        // ----------------------------------------------------

        case 'A':
        case 'F':

            bytes.push_back(e.side == BUY ? 'B' : 'S');

            append_be(bytes, e.shares, 4);
            append_ascii(bytes, "TEST    "); // Stock: 8B
            append_be(bytes, e.price, 4);

            expected_size = 36;

            if (e.msg_type == 'F') {
                append_ascii(bytes, "ABCD"); // MPID: 4B
                expected_size = 40;
            }

            break;

        // ----------------------------------------------------
        // E - Order Executed
        // ----------------------------------------------------

        case 'E':

            append_be(bytes, e.shares, 4);

            // Match Number
            append_be(bytes, 0xA1B2C3D4E5F60718ULL, 8);

            expected_size = 31;
            break;

        // ----------------------------------------------------
        // C - Order Executed With Price
        // ----------------------------------------------------

        case 'C':

            append_be(bytes, e.shares, 4);
            append_be(bytes, 0xB1C2D3E4F5061728ULL, 8);

            bytes.push_back('Y'); // Printable

            // Execution price deliberately non-zero.
            // DUT should NOT expose it as resting order price.
            append_be(bytes, 0x87654321, 4);

            expected_size = 36;
            break;

        // ----------------------------------------------------
        // X - Order Cancel
        // ----------------------------------------------------

        case 'X':

            append_be(bytes, e.shares, 4);

            expected_size = 23;
            break;

        // ----------------------------------------------------
        // D - Order Delete
        // ----------------------------------------------------

        case 'D':

            expected_size = 19;
            break;

        // ----------------------------------------------------
        // U - Order Replace
        // ----------------------------------------------------

        case 'U':

            append_be(bytes, e.new_order_ref, 8);
            append_be(bytes, e.shares, 4);
            append_be(bytes, e.price, 4);

            expected_size = 35;
            break;

        default:
            throw std::runtime_error(
                "Unsupported message generator type"
            );
    }

    if (bytes.size() != expected_size) {
        throw std::runtime_error(
            "ITCH message generator length mismatch"
        );
    }

    return bytes;
}

// ============================================================
// Part 05 - AXI Stream Beat Packer
// ============================================================

static std::vector<AxisBeat> pack_beats(
    const Bytes& bytes,
    std::optional<OrderEvent> expected = std::nullopt
) {
    if (bytes.empty()) {
        throw std::runtime_error("Empty input message");
    }

    std::vector<AxisBeat> beats;

    for (size_t offset = 0; offset < bytes.size(); offset += 8) {

        AxisBeat beat;

        size_t count = std::min<size_t>(
            8,
            bytes.size() - offset
        );

        // First transmitted byte goes into Lane 0.
        for (size_t lane = 0; lane < count; ++lane) {
            beat.data |=
                static_cast<uint64_t>(bytes[offset + lane])
                << (lane * 8);
        }

        beat.keep = static_cast<uint8_t>(
            (1u << count) - 1u
        );

        beat.last = (offset + count == bytes.size());

        if (beat.last) {
            beat.expected = expected;
        }

        beats.push_back(beat);
    }

    return beats;
}

// ============================================================
// Part 06 - Testbench Class
// ============================================================

class Testbench {

private:

    Vitch_decoder dut;
    VerilatedVcdC trace;

    std::deque<AxisBeat> input_queue;
    std::deque<OrderEvent> expected_queue;

    std::mt19937 rng{0x20261130};

    vluint64_t sim_time = 0;
    uint64_t cycle = 0;

    bool holding_beat = false;

    uint64_t accepted_beats = 0;
    uint64_t accepted_events = 0;
    uint64_t stalled_cycles = 0;

    // --------------------------------------------------------
    // Clock Helpers
    // --------------------------------------------------------

    void clock_low() {
        dut.clk = 0;
        dut.eval();
        trace.dump(sim_time++);
    }

    void clock_high() {
        dut.clk = 1;
        dut.eval();
        trace.dump(sim_time++);
    }

    // --------------------------------------------------------
    // Error Reporting
    // --------------------------------------------------------

    [[noreturn]]
    void fail(const std::string& message) const {
        std::ostringstream os;

        os << "Cycle " << cycle << ": " << message;

        throw std::runtime_error(os.str());
    }

    // --------------------------------------------------------
    // Output Monitor
    // --------------------------------------------------------

    OrderEvent read_output() const {

        return {
            static_cast<uint8_t>(dut.m_msg_type),
            static_cast<uint16_t>(dut.m_stock_locate),
            static_cast<uint64_t>(dut.m_order_ref),
            static_cast<uint64_t>(dut.m_new_order_ref),
            static_cast<bool>(dut.m_side),
            static_cast<uint32_t>(dut.m_shares),
            static_cast<uint32_t>(dut.m_price)
        };
    }

public:

    Testbench() {

        Verilated::traceEverOn(true);

        dut.trace(&trace, 99);
        trace.open("dump_itch_decoder.vcd");

        reset();
    }

    ~Testbench() {

        dut.final();
        trace.close();
    }

    // --------------------------------------------------------
    // Reset
    // --------------------------------------------------------

    void reset() {

        input_queue.clear();
        expected_queue.clear();

        holding_beat = false;

        dut.rst_n    = 0;
        dut.s_tdata  = 0;
        dut.s_tkeep  = 0;
        dut.s_tlast  = 0;
        dut.s_tvalid = 0;
        dut.m_tready = 0;

        for (int i = 0; i < 4; ++i) {
            clock_low();
            clock_high();
        }

        dut.rst_n = 1;

        clock_low();

        if (dut.m_tvalid) {
            fail("m_tvalid asserted after reset");
        }

        if (!dut.s_tready) {
            fail("s_tready not asserted after reset");
        }
    }

    // --------------------------------------------------------
    // Input Queue
    // --------------------------------------------------------

    void enqueue(const std::vector<AxisBeat>& beats) {

        for (const auto& beat : beats) {
            input_queue.push_back(beat);
        }
    }

    void enqueue_event(const OrderEvent& event) {

        enqueue(
            pack_beats(make_message(event), event)
        );
    }

    void enqueue_raw(const Bytes& bytes) {

        enqueue(pack_beats(bytes));
    }

    // ========================================================
    // Part 07 - Driver and Scoreboard
    // ========================================================

    void tick(bool allow_input, bool output_ready) {

        // Once TVALID is asserted, the same beat must remain
        // on the bus until the handshake succeeds.

        if (!holding_beat &&
            !input_queue.empty() &&
            allow_input) {

            holding_beat = true;
        }

        if (holding_beat) {

            const AxisBeat& beat = input_queue.front();

            dut.s_tdata  = beat.data;
            dut.s_tkeep  = beat.keep;
            dut.s_tlast  = beat.last;
            dut.s_tvalid = 1;

        } else {

            dut.s_tdata  = 0;
            dut.s_tkeep  = 0;
            dut.s_tlast  = 0;
            dut.s_tvalid = 0;
        }

        dut.m_tready = output_ready;

        // Evaluate and sample BEFORE the rising edge.
        clock_low();

        bool s_fire = dut.s_tvalid && dut.s_tready;
        bool m_fire = dut.m_tvalid && dut.m_tready;

        bool event_pending = !expected_queue.empty();

        // This V1 architecture produces an event immediately
        // after accepting the valid final input beat.
        if (static_cast<bool>(dut.m_tvalid) != event_pending) {

            if (dut.m_tvalid) {
                fail("Unexpected or premature m_tvalid");
            } else {
                fail("Expected event missing or delayed");
            }
        }

        // Verify single-buffer isolation.
        if (static_cast<bool>(dut.s_tready) != !event_pending) {
            fail("Incorrect s_tready");
        }

        // Compare every cycle that m_tvalid is asserted,
        // not just the cycles with an output handshake.
        //
        // This also detects output corruption under stall.
        if (dut.m_tvalid) {

            OrderEvent actual = read_output();

            const OrderEvent& expected =
                expected_queue.front();

            if (!equal_event(actual, expected)) {

                std::ostringstream os;

                os << "OrderEvent mismatch\n"
                   << "Expected: " << event_string(expected)
                   << "\nActual:   " << event_string(actual);

                fail(os.str());
            }
        }

        if (dut.m_tvalid && !dut.m_tready) {
            ++stalled_cycles;
        }

        // Output handshake.
        if (m_fire) {

            expected_queue.pop_front();
            ++accepted_events;
        }

        // Input handshake.
        if (s_fire) {

            const AxisBeat& beat = input_queue.front();

            // Only a legitimate final beat introduces
            // a new expected output event.
            if (beat.expected.has_value()) {
                expected_queue.push_back(*beat.expected);
            }

            input_queue.pop_front();
            holding_beat = false;

            ++accepted_beats;
        }

        clock_high();

        ++cycle;
    }

    // ========================================================
    // Part 08 - Simulation Runner
    // ========================================================

    void run(
        FlowMode mode = FlowMode::NORMAL,
        uint64_t max_cycles = 100000
    ) {

        unsigned quiet_cycles = 0;
        unsigned pending_age = 0;

        for (uint64_t i = 0; i < max_cycles; ++i) {

            bool allow_input = true;
            bool output_ready = true;

            bool had_pending = !expected_queue.empty();

            switch (mode) {

                case FlowMode::NORMAL:
                    break;

                case FlowMode::RANDOM:

                    // 70% chance of offering a new beat.
                    allow_input = (rng() % 100 < 70);

                    // 60% chance of downstream readiness.
                    output_ready = (rng() % 100 < 60);

                    break;

                case FlowMode::STALL_OUTPUT:

                    // Hold each completed event for five
                    // cycles before allowing its transfer.
                    output_ready =
                        !had_pending || pending_age >= 5;

                    break;
            }

            tick(allow_input, output_ready);

            if (had_pending && !expected_queue.empty()) {
                ++pending_age;
            } else {
                pending_age = 0;
            }

            // Extra cycles after the queues are drained
            // detect unexpected duplicate output.
            if (input_queue.empty() &&
                expected_queue.empty() &&
                !holding_beat) {

                ++quiet_cycles;

                if (quiet_cycles >= 16) {
                    return;
                }

            } else {

                quiet_cycles = 0;
            }
        }

        fail("Simulation timeout");
    }

    void print_statistics() const {

        std::cout
            << "\n========== Statistics ==========\n"
            << "Cycles:          " << cycle << '\n'
            << "Accepted beats:  " << accepted_beats << '\n'
            << "Accepted events: " << accepted_events << '\n'
            << "Stalled cycles:  " << stalled_cycles << '\n';
    }
};

// ============================================================
// Part 09 - Test Cases
// ============================================================

int main(int argc, char** argv) {

    Verilated::commandArgs(argc, argv);

    try {

        Testbench tb;

        unsigned passed = 0;

        auto test = [&](const char* name, auto body) {

            std::cout << "[RUN ] " << name << std::endl;

            body();

            ++passed;

            std::cout << "[PASS] " << name << std::endl;
        };

        // Distinct bytes deliberately used throughout
        // to reveal endian and cross-beat mapping bugs.

        const auto A_buy = make_event(
            'A', 0x1234,
            0x1122334455667788ULL,
            BUY, 0x12345678, 0x23456789
        );

        const auto A_sell = make_event(
            'A', 0x2345,
            0x8877665544332211ULL,
            SELL, 0x01020304, 0x10203040
        );

        const auto F = make_event(
            'F', 0x3456,
            0x2132435465768798ULL,
            SELL, 0x11223344, 0x55667788
        );

        const auto E = make_event(
            'E', 0x4567,
            0x123456789ABCDEF0ULL,
            false, 0x01020305
        );

        const auto C = make_event(
            'C', 0x5678,
            0xFEDCBA9876543210ULL,
            false, 0x12345679
        );

        const auto X = make_event(
            'X', 0x6789,
            0xAABBCCDDEEFF0011ULL,
            false, 0xABCDEF01
        );

        const auto D = make_event(
            'D', 0x789A,
            0x1029384756ABCDEFULL
        );

        const auto U = make_event(
            'U', 0x89AB,
            0x0102030405060708ULL,
            false, 0x12345678, 0x89ABCDEF,
            0xA1B2C3D4E5F60718ULL
        );

        // ----------------------------------------------------
        // Test 01 - Add Buy Order
        // ----------------------------------------------------

        test("01 - Add Buy Order", [&] {

            tb.enqueue_event(A_buy);
            tb.run();
        });

        // ----------------------------------------------------
        // Test 02 - Add Sell Order
        // ----------------------------------------------------

        test("02 - Add Sell Order", [&] {

            tb.enqueue_event(A_sell);
            tb.run();
        });

        // ----------------------------------------------------
        // Test 03 - Add Order with MPID
        // ----------------------------------------------------

        test("03 - Add Order with MPID", [&] {

            tb.enqueue_event(F);
            tb.run();
        });

        // ----------------------------------------------------
        // Test 04 - Order Executed
        // ----------------------------------------------------

        test("04 - Order Executed", [&] {

            tb.enqueue_event(E);
            tb.run();
        });

        // ----------------------------------------------------
        // Test 05 - Execution with Price
        // ----------------------------------------------------

        test("05 - Execution with Price", [&] {

            tb.enqueue_event(C);
            tb.run();
        });

        // ----------------------------------------------------
        // Test 06 - Order Cancel
        // ----------------------------------------------------

        test("06 - Order Cancel", [&] {

            tb.enqueue_event(X);
            tb.run();
        });

        // ----------------------------------------------------
        // Test 07 - Order Delete
        // ----------------------------------------------------

        test("07 - Order Delete", [&] {

            tb.enqueue_event(D);
            tb.run();
        });

        // ----------------------------------------------------
        // Test 08 - Order Replace
        // ----------------------------------------------------

        test("08 - Order Replace", [&] {

            tb.enqueue_event(U);
            tb.run();
        });

        // ----------------------------------------------------
        // Test 09 - Back-to-back messages
        // ----------------------------------------------------

        test("09 - Back-to-back messages", [&] {

            tb.enqueue_event(U);
            tb.enqueue_event(A_sell);
            tb.enqueue_event(D);
            tb.enqueue_event(F);
            tb.enqueue_event(C);
            tb.enqueue_event(X);
            tb.enqueue_event(E);
            tb.enqueue_event(A_buy);

            tb.run();
        });

        // ----------------------------------------------------
        // Test 10 - Unsupported message filtering
        // ----------------------------------------------------

        test("10 - Unsupported message filtering", [&] {

            // Synthetic unsupported 50B message.
            // Deliberately exceeds the DUT's 40B buffer.

            Bytes unsupported(50, 0xAA);

            unsupported[0]  = 'I';

            // Interior bytes resemble supported message types.
            // They must NOT be interpreted as new messages.
            unsupported[8]  = 'A';
            unsupported[16] = 'U';
            unsupported[24] = 'F';
            unsupported[32] = 'D';
            unsupported[40] = 'X';

            tb.enqueue_event(A_buy);
            tb.enqueue_raw(unsupported);
            tb.enqueue_raw(Bytes{'Z'});
            tb.enqueue_event(D);

            tb.run();
        });

        // ----------------------------------------------------
        // Test 11 - Early TLAST
        // ----------------------------------------------------

        test("11 - Early TLAST and recovery", [&] {

            Bytes truncated = make_message(A_buy);

            truncated.resize(16);

            tb.enqueue_raw(truncated);
            tb.enqueue_event(U);

            tb.run();
        });

        // ----------------------------------------------------
        // Test 12 - Late TLAST / Oversized supported message
        // ----------------------------------------------------

        test("12 - Late TLAST and recovery", [&] {

            Bytes oversized = make_message(F);

            oversized.resize(56, 'A');

            tb.enqueue_raw(oversized);
            tb.enqueue_event(D);

            tb.run();
        });

        // ----------------------------------------------------
        // Test 13 - Incorrect final TKEEP
        // ----------------------------------------------------

        test("13 - Incorrect final TKEEP", [&] {

            auto bad = pack_beats(make_message(A_buy));

            // A requires 0x0F on the last beat.
            bad.back().keep = 0x07;

            tb.enqueue(bad);
            tb.enqueue_event(A_sell);

            tb.run();
        });

        // ----------------------------------------------------
        // Test 14 - Sparse TKEEP
        // ----------------------------------------------------

        test("14 - Sparse TKEEP", [&] {

            auto bad = pack_beats(make_message(A_buy));

            // Four valid bits, but incorrect lane positions.
            // popcount-only validation would accept this.
            bad.back().keep = 0x55;

            tb.enqueue(bad);
            tb.enqueue_event(U);

            tb.run();
        });

        // ----------------------------------------------------
        // Test 15 - Incorrect intermediate TKEEP
        // ----------------------------------------------------

        test("15 - Incorrect intermediate TKEEP", [&] {

            auto bad = pack_beats(make_message(F));

            bad[2].keep = 0x7F;

            tb.enqueue(bad);
            tb.enqueue_event(E);

            tb.run();
        });

        // ----------------------------------------------------
        // Test 16 - Directed downstream backpressure
        // ----------------------------------------------------

        test("16 - Directed downstream backpressure", [&] {

            tb.enqueue_event(A_buy);
            tb.enqueue_event(U);
            tb.enqueue_event(D);
            tb.enqueue_event(F);

            tb.run(FlowMode::STALL_OUTPUT);
        });

        // ----------------------------------------------------
        // Test 17 - Randomized traffic
        // ----------------------------------------------------

        test("17 - Randomized traffic (200 messages)", [&] {

            std::mt19937_64 random_data{0x12345678};

            const char types[] = {
                'A', 'F', 'E', 'C', 'X', 'D', 'U'
            };

            for (int i = 0; i < 200; ++i) {

                char type = types[random_data() % 7];

                OrderEvent event = make_event(
                    type,
                    static_cast<uint16_t>(random_data()),
                    random_data()
                );

                switch (type) {

                    case 'A':
                    case 'F':

                        event.side = (random_data() & 1) != 0;

                        event.shares =
                            static_cast<uint32_t>(random_data());

                        event.price =
                            static_cast<uint32_t>(random_data());

                        break;

                    case 'E':
                    case 'C':
                    case 'X':

                        event.shares =
                            static_cast<uint32_t>(random_data());

                        break;

                    case 'U':

                        event.new_order_ref = random_data();

                        event.shares =
                            static_cast<uint32_t>(random_data());

                        event.price =
                            static_cast<uint32_t>(random_data());

                        break;

                    case 'D':
                        break;
                }

                tb.enqueue_event(event);

                // Interleave unsupported messages.
                if (i % 13 == 0) {

                    Bytes unsupported(50, 'A');

                    unsupported[0] = 'I';

                    tb.enqueue_raw(unsupported);
                }
            }

            tb.run(FlowMode::RANDOM);
        });

        // ----------------------------------------------------
        // Test 18 - Reset during message reception
        // ----------------------------------------------------

        test("18 - Reset during partial message", [&] {

            auto partial = pack_beats(make_message(A_buy));

            // Accept only the first two non-final beats.
            partial.resize(2);

            tb.enqueue(partial);
            tb.run();

            tb.reset();

            tb.enqueue_event(U);
            tb.run();
        });

        // ----------------------------------------------------
        // Test 19 - Reset while output is stalled
        // ----------------------------------------------------

        test("19 - Reset during pending output", [&] {

            tb.enqueue_event(A_buy);

            // A has exactly five beats.
            // Receive them without accepting the output.
            for (int i = 0; i < 5; ++i) {
                tb.tick(true, false);
            }

            // Verify pending event is visible and stable.
            tb.tick(true, false);

            // Reset discards the pending event.
            tb.reset();

            tb.enqueue_event(D);
            tb.run();
        });

        test("20 - Raw A/F side bytes map B to 1 and S to 0", [&] {
            // Bypass make_message and the symbolic side constants so a
            // matching inversion in the encoder and RTL cannot pass.
            Bytes raw(36, 0);
            raw[0] = 'A';
            raw[2] = 1;    // Stock locate
            raw[18] = 7;   // Order reference
            raw[23] = 10;  // Shares
            raw[35] = 99;  // Price
            for (char type : {'A', 'F'}) {
                raw[0] = type;
                if (type == 'F') append_ascii(raw, "ABCD");
                raw[19] = 'B';
                tb.enqueue(pack_beats(raw, make_event(type, 1, 7, true, 10, 99)));
                raw[19] = 'S';
                tb.enqueue(pack_beats(raw, make_event(type, 1, 7, false, 10, 99)));
            }
            tb.run();
        });

        // ====================================================
        // Part 10 - Results
        // ====================================================

        tb.print_statistics();

        std::cout
            << "\n[PASS] ALL "
            << passed
            << " M4b TESTS PASSED\n";

        return 0;

    } catch (const std::exception& e) {

        std::cerr
            << "\n[FAIL] "
            << e.what()
            << '\n';

        return 1;
    }
}
