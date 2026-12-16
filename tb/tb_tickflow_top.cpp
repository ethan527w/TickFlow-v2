#include "Vtickflow_top.h"
#include "order_book_model.hpp"
#include "verilated.h"

#include <deque>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using Bytes = std::vector<uint8_t>;

#ifndef TEST_PORT
#define TEST_PORT 12345
#endif
#ifndef TEST_LOCATE
#define TEST_LOCATE 1
#endif
constexpr uint16_t target_port = TEST_PORT;
constexpr uint16_t target_locate = TEST_LOCATE;

static void be(Bytes& out, uint64_t value, unsigned width) {
    while (width) out.push_back(value >> (8 * --width));
}

// Build the wire data from the stimulus, never from DUT outputs.
static Bytes message(const Event& e, uint16_t locate) {
    Bytes b{e.type};
    be(b, locate, 2);
    be(b, 0, 2);  // Tracking number
    be(b, 1, 6);  // Timestamp
    be(b, e.ref, 8);
    switch (e.type) {
    case 'A': case 'F':
        b.push_back(e.side ? 'B' : 'S');
        be(b, e.shares, 4);
        for (char c : std::string(locate == target_locate ? "TEST    " : "OTHER   ")) b.push_back(c);
        be(b, e.price, 4);
        if (e.type == 'F') be(b, 0x41424344, 4);
        break;
    case 'E': case 'C': case 'X':
        be(b, e.shares, 4);
        if (e.type != 'X') be(b, e.ref, 8);
        if (e.type == 'C') {
            b.push_back('Y');
            be(b, 9999, 4);  // Execution price must not reprice the resting order.
        }
        break;
    case 'D': break;
    case 'U':
        be(b, e.new_ref, 8);
        be(b, e.shares, 4);
        be(b, e.price, 4);
        break;
    default: throw std::logic_error("Unknown fixture type");
    }
    return b;
}

static Bytes frame(uint16_t port, const Bytes& payload) {
    Bytes b{0x01,0,0x5e,1,1,1, 0x02,0,0,0,0,1, 0x08,0, 0x45,0};
    be(b, 28 + payload.size(), 2);
    be(b, 0x00014000, 4);
    be(b, 0x40110000, 4);
    be(b, 0xc0000201, 4);
    be(b, 0xef010101, 4);
    uint32_t sum = 0;
    for (size_t i = 14; i < 34; i += 2) sum += (b[i] << 8) | b[i+1];
    while (sum >> 16) sum = (sum & 0xffff) + (sum >> 16);
    b[24] = (~sum >> 8) & 0xff;
    b[25] = ~sum & 0xff;
    be(b, 54321, 2);
    be(b, port, 2);
    be(b, 8 + payload.size(), 2);
    be(b, 0, 2);  // UDP checksum disabled for IPv4.
    b.insert(b.end(), payload.begin(), payload.end());
    return b;
}

struct Stimulus {
    Event event;
    uint16_t locate = target_locate;
};

struct Expected {
    size_t end_byte;
    BBO bbo;
};

struct Scenario {
    std::vector<Bytes> frames;
    std::deque<Expected> expected;
    GoldenModel model;
    size_t bytes = 0;

    void packet(uint64_t seq, std::initializer_list<Stimulus> messages,
                uint16_t port = target_port) {
        Bytes payload{'T','E','S','T','0','0','0','0','0','1'};
        be(payload, seq, 8);
        be(payload, messages.size(), 2);
        for (const auto& s : messages) {
            const auto wire = message(s.event, s.locate);
            be(payload, wire.size(), 2);
            payload.insert(payload.end(), wire.begin(), wire.end());
            if (port != target_port || s.locate != target_locate) continue;
            if (!model.apply(s.event)) throw std::logic_error("Invalid fixture event");
            expected.push_back({bytes + 42 + payload.size(), model.get_bbo()});
        }
        frames.push_back(frame(port, payload));
        bytes += frames.back().size();
    }
};

static void check_quote(const char* side, Quote got, Quote want) {
    if (got.valid != want.valid || (want.valid &&
        (got.price != want.price || got.shares != want.shares))) {
        auto show = [](Quote q) {
            return q.valid ? std::to_string(q.shares) + "@" + std::to_string(q.price)
                           : std::string("empty");
        };
        throw std::runtime_error(std::string(side) + " expected " + show(want)
                                 + ", got " + show(got));
    }
}

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    unsigned cycle = 0, outputs = 0;
    try {
        Scenario s;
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

        Vtickflow_top dut;
        size_t packet = 0, pos = 0, accepted = 0;
        unsigned quiet = 0, stalls = 0;
        bool held = false;
        for (; cycle < 20000; ++cycle) {
            dut.clk = 0;
            dut.rst_n = cycle >= 4;
            dut.s_tvalid = dut.rst_n && packet < s.frames.size();
            dut.s_tdata = dut.s_tvalid ? s.frames[packet][pos] : 0;
            dut.s_tlast = dut.s_tvalid && pos + 1 == s.frames[packet].size();
            dut.m_tready = outputs != 0 || stalls >= 4;
            dut.eval();

            // Sample both handshakes before the rising edge.
            if (dut.rst_n) {
                if (dut.pkg_lost || !dut.m_status_stable)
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
