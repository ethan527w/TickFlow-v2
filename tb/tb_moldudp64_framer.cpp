
#include <iostream>
#include <iomanip>
#include <queue>
#include <vector>
#include <string>
#include <random>
#include <algorithm>
#include <stdexcept>
#include <sstream>
#include <cstdint>

#include <verilated.h>
#include <verilated_vcd_c.h>
#include "Vmoldudp64_framer.h"

/*
- V e r i l a t i o n   R e p o r t: Verilator 5.050 2026-07-01 rev v5.050
- Verilator: Built from 0.037 MB sources in 2 modules, into 0.130 MB in 8 C++ files needing 0.000 MB
- Verilator: Walltime 2.932 s (elab=0.001, cvt=0.009, bld=2.915); cpu 0.019 s on 24 threads; allocated 456.125 MB
./obj_framer/sim_framer
[TEST] Single message
[PASS] Single message | beats=5/5 | lost=0 | input stalls=1 | output stalls=0

[TEST] Multiple messages
[PASS] Multiple messages | beats=8/8 | lost=0 | input stalls=2 | output stalls=0

[TEST] Exact beat boundaries
[PASS] Exact beat boundaries | beats=3/3 | lost=0 | input stalls=1 | output stalls=0

[TEST] Sequence continuity
[PASS] Sequence continuity | beats=15/15 | lost=0 | input stalls=7 | output stalls=0

[TEST] Backpressure
[PASS] Backpressure | beats=20/20 | lost=0 | input stalls=27 | output stalls=32

[TEST] Heartbeat
[PASS] Heartbeat | beats=8/8 | lost=0 | input stalls=4 | output stalls=0

[TEST] End of Session
[PASS] End of Session | beats=0/0 | lost=0 | input stalls=0 | output stalls=0

[TEST] Sequence mismatch and duplicate
[PASS] Sequence mismatch and duplicate | beats=9/9 | lost=2 | input stalls=11 | output stalls=0

[TEST] Malformed packets
[PASS] Malformed packets | beats=5/5 | lost=0 | input stalls=23 | output stalls=0

[TEST] Known cut-through limitation
[PASS] Known cut-through limitation | beats=1/1 | lost=0 | input stalls=0 | output stalls=0

====================================
[PASS] ALL M4a TESTS PASSED
====================================
*/

using DutType = Vmoldudp64_framer;
using Bytes = std::vector<uint8_t>;

// ============================================================
// PART 01 - AXI Stream Data Structure
// ============================================================

struct AxisBeat {
    uint64_t data;
    uint8_t  keep;
    uint8_t  last;
};

bool same_beat(const AxisBeat& a, const AxisBeat& b) {
    return a.data == b.data &&
           a.keep == b.keep &&
           a.last == b.last;
}

std::string format_beat(const AxisBeat& b) {
    std::ostringstream ss;

    ss << "data=0x" << std::hex
       << std::setw(16) << std::setfill('0') << b.data
       << " keep=0x" << std::setw(2) << unsigned(b.keep)
       << " last=" << unsigned(b.last);

    return ss.str();
}

// ============================================================
// PART 02 - Packet Generator
// ============================================================

// Append an integer in network byte order (Big Endian).
void append_be(Bytes& dst, uint64_t value, int width) {
    for (int i = width - 1; i >= 0; --i) {
        dst.push_back(
            static_cast<uint8_t>(value >> (i * 8))
        );
    }
}

// Construct the 20-byte MoldUDP64 header.
Bytes make_header(uint64_t seq, uint16_t count) {
    Bytes packet;

    const std::string session = "TEST000001";

    packet.insert(
        packet.end(),
        session.begin(),
        session.end()
    );

    append_be(packet, seq, 8);
    append_be(packet, count, 2);

    return packet;
}

// Generate synthetic ITCH-like payload.
Bytes make_message(size_t length, uint8_t type) {
    Bytes msg(length);

    for (size_t i = 0; i < length; ++i) {
        msg[i] = static_cast<uint8_t>(type + i * 13);
    }

    if (!msg.empty()) {
        msg[0] = type;
    }

    return msg;
}

// Construct a complete MoldUDP64 data packet.
Bytes make_packet(
    uint64_t seq,
    const std::vector<Bytes>& messages
) {
    Bytes packet = make_header(
        seq,
        static_cast<uint16_t>(messages.size())
    );

    for (const auto& msg : messages) {
        append_be(packet, msg.size(), 2);

        packet.insert(
            packet.end(),
            msg.begin(),
            msg.end()
        );
    }

    return packet;
}

// ============================================================
// PART 03 - AXI Beat Generator
// ============================================================

// Convert a byte stream into 64-bit AXI Stream beats.
// Lane 0 contains the first logical byte.

void enqueue_beats(
    std::queue<AxisBeat>& q,
    const Bytes& bytes,
    bool last_on_end = true
) {
    for (size_t pos = 0; pos < bytes.size(); pos += 8) {

        size_t n = std::min<size_t>(
            8, bytes.size() - pos
        );

        AxisBeat beat{0, 0, 0};

        for (size_t i = 0; i < n; ++i) {
            beat.data |=
                uint64_t(bytes[pos + i]) << (i * 8);

            beat.keep |= uint8_t(1u << i);
        }

        beat.last = last_on_end &&
                    (pos + n == bytes.size());

        q.push(beat);
    }
}

// Add a valid packet and its independent expected output.
void enqueue_packet(
    std::queue<AxisBeat>& in_q,
    std::queue<AxisBeat>& exp_q,
    uint64_t seq,
    const std::vector<Bytes>& messages
) {
    enqueue_beats(in_q, make_packet(seq, messages));

    for (const auto& msg : messages) {
        enqueue_beats(exp_q, msg);
    }
}

// ============================================================
// PART 04 - Simulation Infrastructure
// ============================================================

int main(int argc, char** argv) {

    Verilated::commandArgs(argc, argv);
    Verilated::traceEverOn(true);

    DutType dut;
    VerilatedVcdC tfp;

    dut.trace(&tfp, 99);
    tfp.open("dump_moldudp64.vcd");

    uint64_t sim_time = 0;

    auto half_tick = [&](uint8_t clk_val) {
        dut.clk = clk_val;
        dut.eval();
        tfp.dump(sim_time++);
    };

    auto reset = [&]() {
        dut.rst_n    = 0;
        dut.s_tvalid = 0;
        dut.s_tdata  = 0;
        dut.s_tkeep  = 0;
        dut.s_tlast  = 0;
        dut.m_tready = 0;

        for (int i = 0; i < 2; ++i) {
            half_tick(0);
            half_tick(1);
        }

        dut.rst_n = 1;
    };

    // ========================================================
    // PART 05 - Test Runner / Driver / Scoreboard
    // ========================================================

    auto run_test = [&](
        const std::string& name,
        std::queue<AxisBeat> in_q,
        std::queue<AxisBeat> exp_q,
        unsigned expected_lost,
        bool random_flow = false,
        bool stall_last = false
    ) {
        reset();

        std::mt19937 rng(2026);

        const size_t total_exp = exp_q.size();
        const int max_cycles = 500;

        bool holding_beat = false;
        bool output_stalled = false;

        AxisBeat held_output{0, 0, 0};

        unsigned lost_count = 0;
        unsigned matched = 0;
        unsigned quiet_cycles = 0;
        unsigned input_stalls = 0;
        unsigned output_stalls = 0;
        unsigned last_wait = 0;

        bool previous_lost = false;

        std::cout << "[TEST] " << name << "\n";

        for (int cycle = 0; cycle < max_cycles; ++cycle) {

            auto fail = [&](const std::string& reason) {
                throw std::runtime_error(
                    name + " cycle " +
                    std::to_string(cycle) + ": " + reason
                );
            };

            // --------------------------------------------
            // Drive inputs while clock is low.
            // --------------------------------------------

            dut.clk = 0;

            // Force three stalled cycles on each final beat.
            bool force_stall =
                stall_last &&
                !exp_q.empty() &&
                exp_q.front().last &&
                last_wait < 3;

            dut.m_tready = force_stall
                ? 0
                : (!random_flow || rng() % 10 < 7);

            if (!holding_beat) {
                if (!in_q.empty() &&
                    (!random_flow || rng() % 10 < 8)) {

                    const AxisBeat& b = in_q.front();

                    dut.s_tvalid = 1;
                    dut.s_tdata  = b.data;
                    dut.s_tkeep  = b.keep;
                    dut.s_tlast  = b.last;

                } else {
                    dut.s_tvalid = 0;
                    dut.s_tdata  = 0;
                    dut.s_tkeep  = 0;
                    dut.s_tlast  = 0;
                }
            }

            dut.eval();
            tfp.dump(sim_time++);

            // --------------------------------------------
            // Sample handshakes BEFORE the rising edge.
            // --------------------------------------------

            bool s_fire = dut.s_tvalid && dut.s_tready;
            bool m_fire = dut.m_tvalid && dut.m_tready;

            AxisBeat actual{
                dut.m_tdata,
                dut.m_tkeep,
                dut.m_tlast
            };

            // Check output stability under backpressure.
            if (output_stalled) {
                if (!dut.m_tvalid ||
                    !same_beat(actual, held_output)) {

                    fail("Output changed during backpressure");
                }
            }

            output_stalled =
                dut.m_tvalid && !dut.m_tready;

            if (output_stalled) {
                held_output = actual;
                ++output_stalls;

                if (force_stall) {
                    ++last_wait;
                }
            }

            // Input handshake accounting.
            if (s_fire) {
                if (in_q.empty()) {
                    fail("Unexpected input handshake");
                }

                in_q.pop();
                holding_beat = false;

            } else if (dut.s_tvalid) {
                holding_beat = true;
                ++input_stalls;
            }

            // Output handshake and scoreboard.
            if (m_fire) {

                if (exp_q.empty()) {
                    fail(
                        "Unexpected output: " +
                        format_beat(actual)
                    );
                }

                AxisBeat expected = exp_q.front();

                if (!same_beat(actual, expected)) {
                    fail(
                        "\n  Expected: " +
                        format_beat(expected) +
                        "\n  Actual:   " +
                        format_beat(actual)
                    );
                }

                exp_q.pop();

                ++matched;
                last_wait = 0;
            }

            // --------------------------------------------
            // Rising edge: update DUT registers.
            // --------------------------------------------

            half_tick(1);

            // Registered telemetry: sample AFTER the edge.
            if (dut.pkg_lost) {

                if (previous_lost) {
                    fail("pkg_lost is not a one-cycle pulse");
                }

                ++lost_count;
            }

            previous_lost = dut.pkg_lost;

            // --------------------------------------------
            // Drain and check for unexpected late output.
            // --------------------------------------------

            if (in_q.empty() &&
                exp_q.empty() &&
                !dut.m_tvalid &&
                dut.s_tready) {

                ++quiet_cycles;

            } else {
                quiet_cycles = 0;
            }

            if (quiet_cycles >= 24) {

                if (lost_count != expected_lost) {
                    fail(
                        "pkg_lost count mismatch: expected " +
                        std::to_string(expected_lost) +
                        ", got " +
                        std::to_string(lost_count)
                    );
                }

                if (stall_last && output_stalls == 0) {
                    fail("Requested backpressure was not exercised");
                }

                std::cout
                    << "[PASS] " << name
                    << " | beats=" << matched
                    << "/" << total_exp
                    << " | lost=" << lost_count
                    << " | input stalls=" << input_stalls
                    << " | output stalls=" << output_stalls
                    << "\n\n";

                return;
            }
        }

        throw std::runtime_error(
            name + ": timeout, remaining input=" +
            std::to_string(in_q.size()) +
            ", remaining expected=" +
            std::to_string(exp_q.size())
        );
    };

    // ========================================================
    // PART 06 - Test Cases
    // ========================================================

    try {

        const Bytes msg_a = make_message(36, 'A');
        const Bytes msg_d = make_message(19, 'D');
        const Bytes msg_e = make_message(31, 'E');
        const Bytes msg_x = make_message(23, 'X');

        // TEST 1: Single message (Count = 1).
        {
            std::queue<AxisBeat> in_q, exp_q;

            enqueue_packet(in_q, exp_q, 1, {msg_a});

            run_test(
                "Single message", in_q, exp_q, 0
            );
        }

        // TEST 2: Multiple variable-length messages.
        {
            std::queue<AxisBeat> in_q, exp_q;

            enqueue_packet(
                in_q, exp_q, 1, {msg_a, msg_d}
            );

            run_test(
                "Multiple messages", in_q, exp_q, 0
            );
        }

        // TEST 3: Exact beat boundaries.
        {
            std::queue<AxisBeat> in_q, exp_q;

            enqueue_packet(in_q, exp_q, 1, {
                make_message(8, 'T'),
                make_message(16, 'T')
            });

            run_test(
                "Exact beat boundaries", in_q, exp_q, 0
            );
        }

        // TEST 4: Multiple packets and sequence continuity.
        {
            std::queue<AxisBeat> in_q, exp_q;

            enqueue_packet(
                in_q, exp_q, 1, {msg_a, msg_d}
            );

            enqueue_packet(
                in_q, exp_q, 3, {msg_e}
            );

            enqueue_packet(
                in_q, exp_q, 4, {msg_x}
            );

            run_test(
                "Sequence continuity", in_q, exp_q, 0
            );
        }

        // TEST 5: Random flow control and final-beat stalls.
        {
            std::queue<AxisBeat> in_q, exp_q;

            enqueue_packet(in_q, exp_q, 1, {
                msg_a, msg_d, msg_e, msg_x
            });

            enqueue_packet(
                in_q, exp_q, 5, {msg_a}
            );

            run_test(
                "Backpressure",
                in_q, exp_q, 0, true, true
            );
        }

        // TEST 6: Heartbeat must not advance sequence.
        {
            std::queue<AxisBeat> in_q, exp_q;

            enqueue_packet(
                in_q, exp_q, 1, {msg_a}
            );

            enqueue_beats(
                in_q, make_header(2, 0)
            );

            enqueue_packet(
                in_q, exp_q, 2, {msg_d}
            );

            run_test(
                "Heartbeat", in_q, exp_q, 0
            );
        }

        // TEST 7: End of Session must not emit ITCH data.
        {
            std::queue<AxisBeat> in_q, exp_q;

            enqueue_beats(
                in_q, make_header(1, 0xFFFF)
            );

            run_test(
                "End of Session", in_q, exp_q, 0
            );
        }

        // TEST 8: Sequence gap, duplicate and recovery.
        {
            std::queue<AxisBeat> in_q, exp_q;

            // Wrong sequence: must be dropped.
            enqueue_beats(
                in_q, make_packet(3, {msg_d})
            );

            // Correct expected sequence.
            enqueue_packet(
                in_q, exp_q, 1, {msg_a}
            );

            // Duplicate: must be dropped.
            enqueue_beats(
                in_q, make_packet(1, {msg_a})
            );

            // Resume with correct sequence.
            enqueue_packet(
                in_q, exp_q, 2, {msg_e}
            );

            run_test(
                "Sequence mismatch and duplicate",
                in_q, exp_q, 2
            );
        }

        // TEST 9: Malformed packets and DROP recovery.
        {
            std::queue<AxisBeat> in_q, exp_q;

            // Truncated Session.
            Bytes short_session = make_header(1, 1);
            short_session.resize(5);
            enqueue_beats(in_q, short_session);

            // Truncated Header.
            Bytes short_header = make_header(1, 1);
            short_header.resize(11);
            enqueue_beats(in_q, short_header);

            // Incomplete Length field.
            Bytes short_length = make_header(1, 1);
            short_length.push_back(0);
            enqueue_beats(in_q, short_length);

            // Zero-length message.
            enqueue_beats(
                in_q, make_packet(1, {Bytes{}})
            );

            // Truncated body, before any output beat.
            Bytes short_body = make_packet(1, {msg_d});
            short_body.resize(20 + 2 + 3);
            enqueue_beats(in_q, short_body);

            // Unexpected bytes after the final message.
            Bytes extra_data = make_packet(
                1, {make_message(4, 'T')}
            );

            extra_data.push_back(0xAB);
            extra_data.push_back(0xCD);

            enqueue_beats(in_q, extra_data);

            // Verify recovery with a valid packet.
            enqueue_packet(
                in_q, exp_q, 1, {msg_a}
            );

            run_test(
                "Malformed packets",
                in_q, exp_q, 0
            );
        }

        // TEST 10: Document the cut-through limitation.
        {
            std::queue<AxisBeat> in_q, exp_q;

            Bytes truncated = make_packet(1, {msg_a});

            // Header + Length + only 10 of 36 message bytes.
            truncated.resize(20 + 2 + 10);

            enqueue_beats(in_q, truncated);

            // The first full beat may already have been sent.
            // No TLAST can be emitted for this incomplete message.
            Bytes prefix(
                msg_a.begin(), msg_a.begin() + 8
            );

            enqueue_beats(exp_q, prefix, false);

            run_test(
                "Known cut-through limitation",
                in_q, exp_q, 0
            );
        }

        std::cout
            << "====================================\n"
            << "[PASS] ALL M4a TESTS PASSED\n"
            << "====================================\n";

    } catch (const std::exception& e) {

        std::cerr << "[FAIL] " << e.what() << "\n";

        dut.final();
        tfp.close();

        return 1;
    }

    dut.final();
    tfp.close();

    return 0;
}
