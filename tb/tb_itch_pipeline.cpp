
#include "Vitch_pipeline.h"
#include "Vitch_pipeline___024root.h"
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
#include <string>
#include <vector>

/*
- V e r i l a t i o n   R e p o r t: Verilator 5.050 2026-07-01 rev v5.050
- Verilator: Built from 0.000 MB sources in 0 modules, into 0.000 MB in 0 C++ files needing 0.000 MB
- Verilator: Walltime 0.009 s (elab=0.000, cvt=0.000, bld=0.008); cpu 0.001 s on 24 threads; allocated 20.758 MB
./obj_pipeline/sim_pipeline

[RUN ] 01 - Single packet, single message
       cycles=42 input=8 internal=5 events=1 stalls=0 aborts=0 gaps=0
[PASS] 01 - Single packet, single message

[RUN ] 02 - All seven ITCH types
       cycles=81 input=38 internal=33 events=8 stalls=0 aborts=0 gaps=0
[PASS] 02 - All seven ITCH types

[RUN ] 03 - Consecutive packets
       cycles=81 input=38 internal=30 events=7 stalls=0 aborts=0 gaps=0
[PASS] 03 - Consecutive packets

[RUN ] 04 - Mixed supported and unsupported messages
       cycles=70 input=29 internal=25 events=4 stalls=0 aborts=0 gaps=0
[PASS] 04 - Mixed supported and unsupported messages

[RUN ] 05 - Heartbeat and End of Session
       cycles=60 input=23 internal=8 events=2 stalls=0 aborts=0 gaps=0
[PASS] 05 - Heartbeat and End of Session

[RUN ] 06 - Sequence gap, duplicate and recovery
       cycles=74 input=30 internal=8 events=2 stalls=0 aborts=0 gaps=2
[PASS] 06 - Sequence gap, duplicate and recovery

[RUN ] 07 - Directed downstream backpressure
       cycles=138 input=47 internal=43 events=10 stalls=49 aborts=0 gaps=0
[PASS] 07 - Directed downstream backpressure

[RUN ] 08 - Randomized packets and backpressure
       cycles=3278 input=1995 internal=1765 events=333 stalls=216 aborts=0 gaps=0
[PASS] 08 - Randomized packets and backpressure

[RUN ] 09 - Abort before first ITCH beat
       cycles=48 input=10 internal=3 events=1 stalls=0 aborts=1 gaps=0
       Abort prefixes: 0 | stalled=0 | simultaneous_fire=0
[PASS] 09 - Abort before first ITCH beat

[RUN ] 10 - Abort after two partial ITCH beats
       cycles=51 input=13 internal=7 events=1 stalls=0 aborts=1 gaps=0
       Abort prefixes: 2 | stalled=0 | simultaneous_fire=0
[PASS] 10 - Abort after two partial ITCH beats

[RUN ] 11 - Extra bytes trigger Abort
       cycles=52 input=14 internal=7 events=1 stalls=0 aborts=1 gaps=0
       Abort prefixes: 4 | stalled=0 | simultaneous_fire=0
[PASS] 11 - Extra bytes trigger Abort

[RUN ] 12 - Abort during unsupported message
       cycles=51 input=13 internal=7 events=1 stalls=0 aborts=1 gaps=0
       Abort prefixes: 2 | stalled=0 | simultaneous_fire=0
[PASS] 12 - Abort during unsupported message

[RUN ] 13 - Abort while completed event is stalled
       cycles=56 input=16 internal=10 events=2 stalls=7 aborts=1 gaps=0
       Abort prefixes: 0 | stalled=1 | simultaneous_fire=0
[PASS] 13 - Abort while completed event is stalled

[RUN ] 14 - Simultaneous Abort and output handshake
       cycles=54 input=15 internal=8 events=2 stalls=2 aborts=1 gaps=0
       Abort prefixes: 0 | stalled=0 | simultaneous_fire=1
[PASS] 14 - Simultaneous Abort and output handshake

[RUN ] 15 - Malformed ITCH message, valid Mold framing
       cycles=56 input=18 internal=13 events=2 stalls=0 aborts=0 gaps=0
[PASS] 15 - Malformed ITCH message, valid Mold framing

[RUN ] 16 - Zero-length message and recovery
       cycles=49 input=11 internal=5 events=1 stalls=0 aborts=0 gaps=0
[PASS] 16 - Zero-length message and recovery

[RUN ] 17 - Truncated header and recovery
       cycles=45 input=8 internal=3 events=1 stalls=0 aborts=0 gaps=0
[PASS] 17 - Truncated header and recovery

========================================
[PASS] ALL 17 M4 INTEGRATION TESTS PASSED
========================================
*/

// ============================================================
// Part 01 - Data Structures
// ============================================================

using Bytes = std::vector<uint8_t>;

struct AxisBeat {
    uint64_t data = 0;
    uint8_t  keep = 0;
    bool     last = false;
};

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

enum class FlowMode {
    NORMAL,
    RANDOM,
    STALL_OUTPUT,
    HOLD_THROUGH_ABORT,
    RELEASE_ON_ABORT
};

struct Statistics {
    uint64_t cycles          = 0;
    uint64_t input_beats     = 0;
    uint64_t internal_beats  = 0;
    uint64_t output_events   = 0;
    uint64_t stalled_cycles  = 0;
    uint64_t abort_pulses    = 0;
    uint64_t pkg_lost_pulses = 0;

    uint64_t abort_while_stalled = 0;
    uint64_t abort_with_fire     = 0;

    // Number of partial ITCH beats already delivered
    // when each Abort occurred.
    std::vector<unsigned> abort_prefixes;
};

// ============================================================
// Part 02 - Order Event Helpers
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
// Part 03 - Byte Generation
// ============================================================

static void append_be(
    Bytes& bytes,
    uint64_t value,
    int num_bytes
) {
    for (int i = num_bytes - 1; i >= 0; --i) {
        bytes.push_back(
            static_cast<uint8_t>(value >> (8 * i))
        );
    }
}

static void append_ascii(Bytes& bytes, const char* text) {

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

    // Common 19-byte fields.
    bytes.push_back(e.msg_type);

    append_be(bytes, e.stock_locate, 2);
    append_be(bytes, 0x1357, 2);             // Tracking
    append_be(bytes, 0x010203040506ULL, 6);  // Timestamp
    append_be(bytes, e.order_ref, 8);

    switch (e.msg_type) {

        case 'A':
        case 'F':

            bytes.push_back(e.side == BUY ? 'B' : 'S');

            append_be(bytes, e.shares, 4);
            append_ascii(bytes, "TEST    ");
            append_be(bytes, e.price, 4);

            expected_size = 36;

            if (e.msg_type == 'F') {
                append_ascii(bytes, "ABCD");
                expected_size = 40;
            }

            break;

        case 'E':

            append_be(bytes, e.shares, 4);
            append_be(bytes, 0xA1B2C3D4E5F60718ULL, 8);

            expected_size = 31;
            break;

        case 'C':

            append_be(bytes, e.shares, 4);
            append_be(bytes, 0xB1C2D3E4F5061728ULL, 8);

            bytes.push_back('Y');

            // Execution price, deliberately non-zero.
            // Must not appear as m_price.
            append_be(bytes, 0x87654321, 4);

            expected_size = 36;
            break;

        case 'X':

            append_be(bytes, e.shares, 4);

            expected_size = 23;
            break;

        case 'D':

            expected_size = 19;
            break;

        case 'U':

            append_be(bytes, e.new_order_ref, 8);
            append_be(bytes, e.shares, 4);
            append_be(bytes, e.price, 4);

            expected_size = 35;
            break;

        default:

            throw std::runtime_error(
                "Unsupported ITCH generator type"
            );
    }

    if (bytes.size() != expected_size) {
        throw std::runtime_error(
            "ITCH message length mismatch"
        );
    }

    return bytes;
}

// Synthetic unsupported message.
// Interior bytes deliberately resemble supported types.

static Bytes make_unsupported(size_t length = 50) {

    if (length == 0) {
        throw std::runtime_error("Invalid unsupported length");
    }

    Bytes bytes(length, 'A');

    bytes[0] = 'I';

    return bytes;
}

// ============================================================
// Part 05 - MoldUDP64 Packet Generator
// ============================================================

static Bytes make_header(
    uint64_t sequence,
    uint16_t count
) {
    Bytes packet;

    append_ascii(packet, "TEST000001");  // Session: 10B
    append_be(packet, sequence, 8);      // Sequence: 8B
    append_be(packet, count, 2);         // Count: 2B

    return packet;
}

// Separate declared length and actual message body.
// This allows intentionally malformed packets.

static void append_message(
    Bytes& packet,
    uint16_t declared_length,
    const Bytes& message
) {
    append_be(packet, declared_length, 2);

    packet.insert(
        packet.end(),
        message.begin(),
        message.end()
    );
}

static Bytes make_packet(
    uint64_t sequence,
    const std::vector<Bytes>& messages
) {
    Bytes packet = make_header(
        sequence,
        static_cast<uint16_t>(messages.size())
    );

    for (const Bytes& message : messages) {

        append_message(
            packet,
            static_cast<uint16_t>(message.size()),
            message
        );
    }

    return packet;
}

static Bytes make_truncated_packet(
    uint64_t sequence,
    const Bytes& message,
    size_t actual_length
) {
    if (actual_length >= message.size()) {
        throw std::runtime_error(
            "Truncation must shorten the message"
        );
    }

    Bytes packet = make_header(sequence, 1);

    Bytes partial(
        message.begin(),
        message.begin() + actual_length
    );

    append_message(
        packet,
        static_cast<uint16_t>(message.size()),
        partial
    );

    return packet;
}

// ============================================================
// Part 06 - AXI Beat Packer
// ============================================================

static std::vector<AxisBeat> pack_beats(
    const Bytes& bytes
) {
    if (bytes.empty()) {
        throw std::runtime_error("Empty packet");
    }

    std::vector<AxisBeat> beats;

    for (size_t offset = 0; offset < bytes.size(); offset += 8) {

        AxisBeat beat;

        size_t count = std::min<size_t>(
            8,
            bytes.size() - offset
        );

        // Network arrival order:
        // first byte -> Lane 0.

        for (size_t lane = 0; lane < count; ++lane) {

            beat.data |=
                static_cast<uint64_t>(bytes[offset + lane])
                << (lane * 8);
        }

        beat.keep = static_cast<uint8_t>(
            (1u << count) - 1u
        );

        // TLAST here marks the UDP payload boundary,
        // not an individual ITCH message.

        beat.last = (offset + count == bytes.size());

        beats.push_back(beat);
    }

    return beats;
}

// ============================================================
// Part 07 - Testbench Class
// ============================================================

class Testbench {

private:

    Vitch_pipeline dut;
    VerilatedVcdC trace;

    std::deque<AxisBeat> input_queue;
    std::deque<OrderEvent> expected_queue;

    std::optional<OrderEvent> stalled_event;

    std::mt19937 rng{0x20261130};

    vluint64_t sim_time = 0;

    bool holding_beat = false;

    bool previous_abort = false;
    bool previous_pkg_lost = false;

    unsigned partial_beats = 0;

    Statistics stats;

    // --------------------------------------------------------
    // Clock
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

        os << "Cycle " << stats.cycles
           << ": " << message;

        throw std::runtime_error(os.str());
    }

    // --------------------------------------------------------
    // Internal Pipeline Monitor
    // Requires --public-flat-rw.
    // --------------------------------------------------------

    bool abort_now() const {

        return dut.rootp->itch_pipeline__DOT__itch_abort;
    }

    bool internal_valid() const {

        return dut.rootp->itch_pipeline__DOT__itch_tvalid;
    }

    bool internal_ready() const {

        return dut.rootp->itch_pipeline__DOT__itch_tready;
    }

    bool internal_last() const {

        return dut.rootp->itch_pipeline__DOT__itch_tlast;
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

        dut.trace(&trace, 99);

        trace.open("dump_itch_pipeline.vcd");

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

        stalled_event.reset();

        holding_beat = false;

        previous_abort = false;
        previous_pkg_lost = false;

        partial_beats = 0;

        stats = Statistics{};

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

        if (abort_now()) {
            fail("Abort asserted after reset");
        }

        if (dut.pkg_lost) {
            fail("pkg_lost asserted after reset");
        }

        if (!dut.s_tready) {
            fail("s_tready not asserted after reset");
        }
    }

    // --------------------------------------------------------
    // Input and Expected Output Queues
    // --------------------------------------------------------

    void enqueue(
        const Bytes& packet,
        const std::vector<OrderEvent>& expected = {}
    ) {

        for (const auto& beat : pack_beats(packet)) {
            input_queue.push_back(beat);
        }

        for (const auto& event : expected) {
            expected_queue.push_back(event);
        }
    }

    // ========================================================
    // Part 08 - Driver and Scoreboard
    // ========================================================

    void tick(
        bool allow_input,
        bool output_ready
    ) {

        // Maintain AXI stability until the input handshake.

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

        // Sample signals before the rising edge.
        clock_low();

        const bool s_fire = dut.s_tvalid && dut.s_tready;
        const bool m_fire = dut.m_tvalid && dut.m_tready;

        const bool abort = abort_now();

        const bool internal_fire =
            internal_valid() && internal_ready();

        // ----------------------------------------------------
        // Abort Monitoring
        // ----------------------------------------------------

        if (abort) {

            ++stats.abort_pulses;

            if (previous_abort) {
                fail("Abort pulse longer than one cycle");
            }

            if (internal_valid() || internal_ready()) {
                fail("Internal interface active during Abort");
            }

            stats.abort_prefixes.push_back(partial_beats);

            // The unfinished ITCH message is discarded.
            partial_beats = 0;

            if (dut.m_tvalid && !dut.m_tready) {
                ++stats.abort_while_stalled;
            }

            if (m_fire) {
                ++stats.abort_with_fire;
            }
        }

        previous_abort = abort;

        // ----------------------------------------------------
        // Sequence Mismatch Monitoring
        // ----------------------------------------------------

        if (dut.pkg_lost) {

            ++stats.pkg_lost_pulses;

            if (previous_pkg_lost) {
                fail("pkg_lost longer than one cycle");
            }
        }

        previous_pkg_lost = dut.pkg_lost;

        // ----------------------------------------------------
        // Track internal ITCH message boundaries
        // ----------------------------------------------------

        if (internal_fire) {

            ++stats.internal_beats;
            ++partial_beats;

            if (internal_last()) {
                partial_beats = 0;
            }
        }

        // ----------------------------------------------------
        // Backpressure Stability
        // ----------------------------------------------------

        if (stalled_event.has_value()) {

            if (!dut.m_tvalid) {
                fail("m_tvalid deasserted during backpressure");
            }

            if (!equal_event(
                    read_output(),
                    *stalled_event
                )) {

                fail("Output event changed during backpressure");
            }
        }

        // ----------------------------------------------------
        // Scoreboard
        // ----------------------------------------------------

        if (dut.m_tvalid) {

            if (expected_queue.empty()) {
                fail("Unexpected or duplicate output event");
            }

            const OrderEvent actual = read_output();

            const OrderEvent& expected =
                expected_queue.front();

            if (!equal_event(actual, expected)) {

                std::ostringstream os;

                os << "OrderEvent mismatch\n"
                   << "Expected: " << event_string(expected)
                   << "\nActual:   " << event_string(actual);

                fail(os.str());
            }

            if (!dut.m_tready) {

                stalled_event = actual;

                ++stats.stalled_cycles;

            } else {

                stalled_event.reset();
            }

        } else {

            stalled_event.reset();
        }

        // ----------------------------------------------------
        // Commit handshakes
        // ----------------------------------------------------

        if (m_fire) {

            expected_queue.pop_front();

            ++stats.output_events;
        }

        if (s_fire) {

            input_queue.pop_front();

            holding_beat = false;

            ++stats.input_beats;
        }

        clock_high();

        ++stats.cycles;
    }

    // ========================================================
    // Part 09 - Simulation Runner
    // ========================================================

    void run(
        FlowMode mode = FlowMode::NORMAL,
        uint64_t max_cycles = 100000
    ) {

        unsigned quiet_cycles = 0;
        unsigned after_abort_age = 0;

        for (uint64_t i = 0; i < max_cycles; ++i) {

            bool allow_input = true;
            bool output_ready = true;

            switch (mode) {

                case FlowMode::NORMAL:
                    break;

                case FlowMode::RANDOM:

                    allow_input = (rng() % 100 < 70);
                    output_ready = (rng() % 100 < 60);

                    break;

                case FlowMode::STALL_OUTPUT:

                    // Periodic 10-cycle backpressure.
                    output_ready = (i % 16 >= 10);

                    break;

                case FlowMode::HOLD_THROUGH_ABORT:

                    // Do not release the completed event
                    // until five cycles after Abort.
                    output_ready =
                        stats.abort_pulses != 0
                        && after_abort_age >= 5;

                    break;

                case FlowMode::RELEASE_ON_ABORT:

                    // Make output handshake occur during
                    // the actual Abort pulse.
                    output_ready =
                        abort_now()
                        || stats.abort_pulses != 0;

                    break;
            }

            tick(allow_input, output_ready);

            if (stats.abort_pulses != 0) {
                ++after_abort_age;
            }

            // Allow additional time for the framer to drain
            // malformed packets and finish its state transitions.

            if (input_queue.empty() &&
                expected_queue.empty() &&
                !holding_beat) {

                ++quiet_cycles;

                if (quiet_cycles >= 32) {

                    if (dut.m_tvalid) {
                        fail("Output still valid after drain");
                    }

                    if (partial_beats != 0) {
                        fail("Incomplete internal message remains");
                    }

                    if (mode == FlowMode::HOLD_THROUGH_ABORT &&
                        stats.abort_while_stalled == 0) {

                        fail("Required stalled-output Abort not observed");
                    }

                    if (mode == FlowMode::RELEASE_ON_ABORT &&
                        stats.abort_with_fire == 0) {

                        fail("Required Abort/output handshake overlap not observed");
                    }

                    return;
                }

            } else {

                quiet_cycles = 0;
            }
        }

        fail("Simulation timeout: missing output or deadlock");
    }

    // --------------------------------------------------------
    // Verification Helpers
    // --------------------------------------------------------

    void verify(
        unsigned expected_aborts,
        unsigned expected_pkg_lost,
        int expected_abort_prefix = -1
    ) const {

        if (stats.abort_pulses != expected_aborts) {

            fail(
                "Abort count mismatch: expected "
                + std::to_string(expected_aborts)
                + ", actual "
                + std::to_string(stats.abort_pulses)
            );
        }

        if (stats.pkg_lost_pulses != expected_pkg_lost) {

            fail(
                "pkg_lost count mismatch: expected "
                + std::to_string(expected_pkg_lost)
                + ", actual "
                + std::to_string(stats.pkg_lost_pulses)
            );
        }

        if (expected_abort_prefix >= 0) {

            if (stats.abort_prefixes.size() != 1 ||
                stats.abort_prefixes.front() !=
                    static_cast<unsigned>(expected_abort_prefix)) {

                fail("Unexpected number of beats preceding Abort");
            }
        }
    }

    void print_statistics() const {

        std::cout
            << "       cycles=" << stats.cycles
            << " input=" << stats.input_beats
            << " internal=" << stats.internal_beats
            << " events=" << stats.output_events
            << " stalls=" << stats.stalled_cycles
            << " aborts=" << stats.abort_pulses
            << " gaps=" << stats.pkg_lost_pulses
            << '\n';

        if (stats.abort_pulses != 0) {

            std::cout << "       Abort prefixes:";

            for (unsigned prefix : stats.abort_prefixes) {
                std::cout << ' ' << prefix;
            }

            std::cout
                << " | stalled=" << stats.abort_while_stalled
                << " | simultaneous_fire=" << stats.abort_with_fire
                << '\n';
        }
    }
};

// ============================================================
// Part 10 - Directed and Randomized Tests
// ============================================================

int main(int argc, char** argv) {

    Verilated::commandArgs(argc, argv);
    Verilated::traceEverOn(true);

    try {

        Testbench tb;

        unsigned passed = 0;

        auto test = [&](
            const char* name,
            auto body,
            unsigned aborts = 0,
            unsigned gaps = 0,
            FlowMode mode = FlowMode::NORMAL,
            int abort_prefix = -1
        ) {

            std::cout
                << "\n[RUN ] " << name
                << std::endl;

            // Each test starts with expected_seq == 1.
            tb.reset();

            body();

            tb.run(mode);

            tb.verify(aborts, gaps, abort_prefix);

            tb.print_statistics();

            ++passed;

            std::cout
                << "[PASS] " << name
                << std::endl;
        };

        // Distinct bytes expose endian and indexing bugs.

        const auto A = make_event(
            'A', 0x1234,
            0x1122334455667788ULL,
            BUY, 0x12345678, 0x23456789
        );

        const auto F = make_event(
            'F', 0x2345,
            0x2132435465768798ULL,
            SELL, 0x11223344, 0x55667788
        );

        const auto E = make_event(
            'E', 0x3456,
            0x123456789ABCDEF0ULL,
            false, 0x01020305
        );

        const auto C = make_event(
            'C', 0x4567,
            0xFEDCBA9876543210ULL,
            false, 0x12345679
        );

        const auto X = make_event(
            'X', 0x5678,
            0xAABBCCDDEEFF0011ULL,
            false, 0xABCDEF01
        );

        const auto D = make_event(
            'D', 0x6789,
            0x1029384756ABCDEFULL
        );

        const auto U = make_event(
            'U', 0x789A,
            0x0102030405060708ULL,
            false, 0x12345678, 0x89ABCDEF,
            0xA1B2C3D4E5F60718ULL
        );

        const Bytes a = make_message(A);
        const Bytes f = make_message(F);
        const Bytes e = make_message(E);
        const Bytes c = make_message(C);
        const Bytes x = make_message(X);
        const Bytes d = make_message(D);
        const Bytes u = make_message(U);

        // ----------------------------------------------------
        // Test 01 - Single packet / single message
        // ----------------------------------------------------

        test("01 - Single packet, single message", [&] {

            tb.enqueue(
                make_packet(1, {a}),
                {A}
            );
        });

        // ----------------------------------------------------
        // Test 02 - All seven message types in one packet
        // ----------------------------------------------------

        test("02 - All seven ITCH types", [&] {

            if (a.at(19) != 'B' || f.at(19) != 'S')
                throw std::runtime_error("Wrong wire side for A buy or F sell");

            tb.enqueue(
                make_packet(1, {a, f, e, c, x, d, u}),
                {A, F, E, C, X, D, U}
            );

            // Seven ITCH messages consumed: next seq = 8.
            tb.enqueue(
                make_packet(8, {d}),
                {D}
            );
        });

        // ----------------------------------------------------
        // Test 03 - Multiple consecutive packets
        // ----------------------------------------------------

        test("03 - Consecutive packets", [&] {

            tb.enqueue(
                make_packet(1, {a, f}),
                {A, F}
            );

            tb.enqueue(
                make_packet(3, {e, c, x}),
                {E, C, X}
            );

            tb.enqueue(
                make_packet(6, {d, u}),
                {D, U}
            );
        });

        // ----------------------------------------------------
        // Test 04 - Unsupported message filtering
        // ----------------------------------------------------

        test("04 - Mixed supported and unsupported messages", [&] {

            tb.enqueue(
                make_packet(
                    1,
                    {a, make_unsupported(50), d, u}
                ),
                {A, D, U}
            );

            // The unsupported message still consumes
            // one MoldUDP64 sequence number.
            tb.enqueue(
                make_packet(5, {f}),
                {F}
            );
        });

        // ----------------------------------------------------
        // Test 05 - Heartbeat and End of Session
        // ----------------------------------------------------

        test("05 - Heartbeat and End of Session", [&] {

            tb.enqueue(make_header(1, 0));

            tb.enqueue(
                make_packet(1, {a}),
                {A}
            );

            tb.enqueue(make_header(2, 0));

            tb.enqueue(
                make_packet(2, {d}),
                {D}
            );

            tb.enqueue(make_header(3, 0xFFFF));
        });

        // ----------------------------------------------------
        // Test 06 - Sequence mismatch and duplicate
        // ----------------------------------------------------

        test("06 - Sequence gap, duplicate and recovery", [&] {

            // Unexpected seq=2, expected seq=1.
            tb.enqueue(make_packet(2, {f}));

            // Recover with expected sequence.
            tb.enqueue(
                make_packet(1, {a}),
                {A}
            );

            // Duplicate seq=1 must be rejected.
            tb.enqueue(make_packet(1, {a}));

            // Continue with seq=2.
            tb.enqueue(
                make_packet(2, {d}),
                {D}
            );

        }, 0, 2);

        // ----------------------------------------------------
        // Test 07 - Downstream backpressure
        // ----------------------------------------------------

        test("07 - Directed downstream backpressure", [&] {

            tb.enqueue(
                make_packet(1, {a, f, e, c, x, d, u}),
                {A, F, E, C, X, D, U}
            );

            tb.enqueue(
                make_packet(8, {u, d, a}),
                {U, D, A}
            );

        }, 0, 0, FlowMode::STALL_OUTPUT);

        // ----------------------------------------------------
        // Test 08 - Randomized traffic
        // ----------------------------------------------------

        test("08 - Randomized packets and backpressure", [&] {

            std::mt19937_64 random_data{0x12345678};

            const char types[] = {
                'A', 'F', 'E', 'C', 'X', 'D', 'U'
            };

            uint64_t sequence = 1;

            for (int p = 0; p < 100; ++p) {

                unsigned count = 1 + random_data() % 7;

                std::vector<Bytes> messages;
                std::vector<OrderEvent> expected;

                for (unsigned i = 0; i < count; ++i) {

                    if (random_data() % 8 == 0) {

                        messages.push_back(
                            make_unsupported(50)
                        );

                        continue;
                    }

                    char type = types[random_data() % 7];

                    OrderEvent event = make_event(
                        type,
                        static_cast<uint16_t>(random_data()),
                        random_data()
                    );

                    switch (type) {

                        case 'A':
                        case 'F':

                            event.side =
                                (random_data() & 1) != 0;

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

                    messages.push_back(
                        make_message(event)
                    );

                    expected.push_back(event);
                }

                tb.enqueue(
                    make_packet(sequence, messages),
                    expected
                );

                // Count every message, not just decoded events.
                sequence += messages.size();
            }

        }, 0, 0, FlowMode::RANDOM);

        // ----------------------------------------------------
        // Test 09 - Truncation before any ITCH beat
        // ----------------------------------------------------

        test("09 - Abort before first ITCH beat", [&] {

            // Declared A length = 36B.
            // Actual body = 3B.
            tb.enqueue(
                make_truncated_packet(1, a, 3)
            );

            // No complete message consumed.
            // expected_seq remains 1.
            tb.enqueue(
                make_packet(1, {d}),
                {D}
            );

        }, 1, 0, FlowMode::NORMAL, 0);

        // ----------------------------------------------------
        // Test 10 - Truncation after partial output
        // ----------------------------------------------------

        test("10 - Abort after two partial ITCH beats", [&] {

            // Declared A length = 36B.
            // Actual body = 16B.
            tb.enqueue(
                make_truncated_packet(1, a, 16)
            );

            tb.enqueue(
                make_packet(1, {u}),
                {U}
            );

        }, 1, 0, FlowMode::NORMAL, 2);

        // ----------------------------------------------------
        // Test 11 - Unexpected trailing bytes
        // ----------------------------------------------------

        test("11 - Extra bytes trigger Abort", [&] {

            Bytes packet = make_packet(1, {a});

            // One extra byte after the declared A message.
            packet.push_back(0xEE);

            tb.enqueue(packet);

            tb.enqueue(
                make_packet(1, {d}),
                {D}
            );

        }, 1, 0, FlowMode::NORMAL, 4);

        // ----------------------------------------------------
        // Test 12 - Abort while decoder is skipping a message
        // ----------------------------------------------------

        test("12 - Abort during unsupported message", [&] {

            Bytes unsupported = make_unsupported(50);

            // M4b enters skip_msg after the first beat.
            // M4a then detects the missing remaining bytes.
            tb.enqueue(
                make_truncated_packet(1, unsupported, 16)
            );

            tb.enqueue(
                make_packet(1, {a}),
                {A}
            );

        }, 1, 0, FlowMode::NORMAL, 2);

        // ----------------------------------------------------
        // Test 13 - Preserve completed event during Abort
        // ----------------------------------------------------

        test("13 - Abort while completed event is stalled", [&] {

            Bytes packet = make_header(1, 2);

            // First message is complete and valid.
            append_message(
                packet,
                static_cast<uint16_t>(a.size()),
                a
            );

            // Second message is truncated before first beat.
            Bytes partial_d(d.begin(), d.begin() + 3);

            append_message(
                packet,
                static_cast<uint16_t>(d.size()),
                partial_d
            );

            // A must survive the subsequent Abort.
            tb.enqueue(packet, {A});

            // A was completed; D was not.
            // expected_seq == 2.
            tb.enqueue(
                make_packet(2, {u}),
                {U}
            );

        }, 1, 0, FlowMode::HOLD_THROUGH_ABORT, 0);

        // ----------------------------------------------------
        // Test 14 - Abort and output handshake in same cycle
        // ----------------------------------------------------

        test("14 - Simultaneous Abort and output handshake", [&] {

            Bytes packet = make_header(1, 2);

            append_message(
                packet,
                static_cast<uint16_t>(f.size()),
                f
            );

            Bytes partial_a(a.begin(), a.begin() + 3);

            append_message(
                packet,
                static_cast<uint16_t>(a.size()),
                partial_a
            );

            tb.enqueue(packet, {F});

            tb.enqueue(
                make_packet(2, {d}),
                {D}
            );

        }, 1, 0, FlowMode::RELEASE_ON_ABORT, 0);

        // ----------------------------------------------------
        // Test 15 - ITCH decoder rejects incorrect length
        // ----------------------------------------------------

        test("15 - Malformed ITCH message, valid Mold framing", [&] {

            Bytes bad_a = a;

            // A should be 36B, but this message is 35B.
            // MoldUDP64 length correctly declares 35B.
            // M4a accepts it; M4b must reject it.
            bad_a.resize(35);

            tb.enqueue(
                make_packet(1, {bad_a, d}),
                {D}
            );

            // Both messages completed at the transport layer.
            // Therefore expected_seq is now 3.
            tb.enqueue(
                make_packet(3, {u}),
                {U}
            );
        });

        // ----------------------------------------------------
        // Test 16 - Zero-length MoldUDP64 message
        // ----------------------------------------------------

        test("16 - Zero-length message and recovery", [&] {

            Bytes packet = make_header(1, 1);

            append_message(packet, 0, {});

            tb.enqueue(packet);

            tb.enqueue(
                make_packet(1, {a}),
                {A}
            );

            // Failure happens in LENGTH, not PAYLOAD.
            // No Abort pulse is required.
        });

        // ----------------------------------------------------
        // Test 17 - Truncated MoldUDP64 header
        // ----------------------------------------------------

        test("17 - Truncated header and recovery", [&] {

            Bytes bad_header = make_header(1, 1);

            bad_header.resize(13);

            tb.enqueue(bad_header);

            tb.enqueue(
                make_packet(1, {d}),
                {D}
            );
        });

        // ====================================================
        // Part 11 - Results
        // ====================================================

        std::cout
            << "\n========================================\n"
            << "[PASS] ALL "
            << passed
            << " M4 INTEGRATION TESTS PASSED\n"
            << "========================================\n";

        return 0;

    } catch (const std::exception& error) {

        std::cerr
            << "\n[FAIL] "
            << error.what()
            << '\n';

        return 1;
    }
}
