#include "Vtickflow_top.h"
#include "Vtickflow_top___024root.h"
#include "tickflow_test.hpp"
#include "verilated.h"

#include <iostream>
#include <tuple>

// Raw wire builder for deliberately invalid traffic, without a golden update.
static Bytes mold(uint64_t seq, const std::vector<Bytes>& messages) {
    Bytes payload(10, 'S');
    be(payload, seq, 8);
    be(payload, messages.size(), 2);
    for (const auto& msg : messages) {
        be(payload, msg.size(), 2);
        payload.insert(payload.end(), msg.begin(), msg.end());
    }
    return payload;
}

struct Bench {
    Vtickflow_top dut;
    unsigned cycles = 0, pulses = 0, updates = 0, trusted = 0, discarded = 0;
    unsigned framing = 0, decoding = 0;
    bool fault = false, held = false;
    BBO last;
    using Payload = std::tuple<bool, uint32_t, uint64_t, bool, uint32_t, uint64_t>;
    Payload previous;

    void check(bool ok, const char* reason) const {
        if (!ok) throw std::runtime_error("cycle " + std::to_string(cycles) + ": " + reason);
    }

    void status() {
        if (!dut.rst_n) {
            check(!dut.book_valid && !dut.m_tvalid, "valid during reset");
            return;
        }
        fault |= dut.pkg_lost || dut.framing_error || dut.decode_error || !dut.m_status_stable;
        check(bool(dut.book_valid) == !fault, "incorrect live or sticky book validity");
        if (held) check(dut.m_tvalid, "withdrew stalled offer");
        if (dut.m_tvalid) {
            const Payload current{dut.m_bid_valid, dut.m_bid_price, dut.m_bid_share,
                                  dut.m_ask_valid, dut.m_ask_price, dut.m_ask_share};
            check(!held || previous == current, "stalled payload changed");
            check(!fault || held, "new offer while invalid");
            previous = current;
        }
    }

    bool tick() {
        check(++cycles < 60000, "timeout draining feed");
        dut.clk = 0;
        dut.eval();
        const bool accepted = dut.s_tvalid && dut.s_tready;
        status();
        if (dut.rst_n) {
            pulses += dut.pkg_lost;
            framing += dut.framing_error;
            decoding += dut.decode_error;
            if (dut.rootp->tickflow_top__DOT__u_order_book__DOT__s_fire) {
                check(!fault, "order accepted after fault");
                ++updates;
            }
            if (dut.m_tvalid && dut.m_tready) {
                if (dut.book_valid) {
                    ++trusted;
                    last = {{bool(dut.m_bid_valid), dut.m_bid_price, dut.m_bid_share},
                            {bool(dut.m_ask_valid), dut.m_ask_price, dut.m_ask_share}};
                } else ++discarded;
            }
            held = dut.m_tvalid && !dut.m_tready;
        }
        dut.clk = 1;
        dut.eval();
        status();  // Check the first cycle of each fault, even with no BBO.
        return accepted;
    }

    void idle(unsigned n = 512) {
        dut.s_tvalid = dut.s_tlast = 0;
        while (n--) tick();
    }

    void reset(unsigned edges = 3) {
        pulses = updates = trusted = discarded = 0;
        framing = decoding = 0;
        held = fault = false;
        dut.rst_n = 0;
        dut.m_tready = 1;
        idle(edges);
        dut.rst_n = 1;
        idle(2);
        check(dut.book_valid && !dut.m_tvalid, "reset did not rearm empty book");
    }

    void send(uint64_t seq, Event e, uint16_t locate = target_locate) {
        inject(frame(target_port, mold(seq, {message(e, locate)})));
    }

    void inject(const Bytes& bytes) {
        for (size_t i = 0; i < bytes.size(); ++i) {
            dut.s_tvalid = 1;
            dut.s_tdata = bytes[i];
            dut.s_tlast = i + 1 == bytes.size();
            while (!tick()) {}  // Hold the same byte through backpressure.
        }
        dut.s_tvalid = dut.s_tlast = 0;
    }

    void gap(unsigned count) const {
        check(pulses == count && !framing && !decoding && !dut.book_valid && dut.m_status_stable,
              "expected sequence fault only");
    }
};

static void malformed_tests(Bench& b) {
    const Event bid{'A', 7, 10, 100, BUY}, ask{'F', 8, 15, 110, SELL};
    const auto add = message(bid, target_locate);
    const auto other = message(ask, target_locate + 1);
    const auto payload = mold(1, {add});
    const auto good = frame(target_port, payload);
    unsigned cases = 0;

    // Reject before the first book update, then inject a correctly sequenced
    // packet. A late valid message must neither recover the book nor stall RX.
    auto reject = [&](const char* name, const Bytes& bytes, uint64_t next_seq = 1,
                      bool decode = false) {
        std::cout << "[CASE] " << name << '\n';
        b.reset();
        b.inject(bytes);
        b.idle(64);
        b.check(b.fault && !b.updates, "malformed message passed through");
        b.send(next_seq, ask);
        b.idle();
        b.check(!b.pulses && b.framing == unsigned(!decode) && b.decoding == unsigned(decode),
                "wrong error class or pulse count");
        b.check(!b.dut.book_valid && b.dut.m_status_stable && !b.updates && !b.trusted,
                "malformed stream reopened book");
        ++cases;
    };

    auto bad = good;
    bad.resize(38);  // Destination port present, UDP length absent.
    reject("short UDP header", bad);
    reject("empty selected datagram", frame(target_port, {}));
    bad = good;
    ++bad[17];
    reject("IP and UDP length mismatch", bad);
    bad = good;
    bad[20] = 0x20;
    reject("first fragment on selected port", bad);
    bad = good;
    ++bad[17];
    ++bad[39];
    reject("frame shorter than declared", bad, 2);
    bad = good;
    bad[17] -= 8;
    bad[39] -= 8;
    reject("frame longer than declared", bad, 2);

    reject("short Mold header", frame(target_port, Bytes(11, 'S')));
    reject("zero message length", frame(target_port, mold(1, {Bytes{}})));
    bad = payload;
    bad.resize(21);
    reject("partial length field", frame(target_port, bad));
    bad = payload;
    bad.resize(22 + 16);
    reject("truncated message body", frame(target_port, bad));
    bad = payload;
    bad.push_back(0);
    reject("extra bytes after final message", frame(target_port, bad));
    bad = mold(1, {other});
    bad[19] = 2;
    reject("second message missing", frame(target_port, bad), 2);

    for (auto msg : {add, message(ask, target_locate)}) {
        msg[19] = 'Z';
        reject("illegal Add side", frame(target_port, mold(1, {msg})), 2, true);
    }
    bad = add;
    bad.pop_back();
    reject("short Add", frame(target_port, mold(1, {bad})), 2, true);
    bad = other;
    bad.push_back(0);
    reject("long F before stock selection", frame(target_port, mold(1, {bad})), 2, true);

    // Correct Mold lengths and continuous sequence, but the Replace is 34B.
    b.reset();
    b.dut.m_tready = 0;
    b.send(1, bid);
    b.idle();
    b.check(b.held, "expected a pending BBO");
    auto replace = message({'U', 7, 15, 101, BUY, 135}, target_locate);
    replace.pop_back();
    b.inject(frame(target_port, mold(2, {replace, message(ask, target_locate)})));
    b.idle(80);
    b.check(b.held && b.decoding == 1 && !b.dut.book_valid, "silent Replace loss");
    b.dut.m_tready = 1;
    b.send(4, ask);
    b.idle();
    b.check(!b.pulses && !b.framing && b.decoding == 1 && b.dut.m_status_stable &&
            b.updates == 1 && !b.trusted && b.discarded == 1, "bad Replace recovery");
    ++cases;

    // Unidentifiable input, unrelated traffic and a System Event are harmless.
    b.reset();
    b.inject(Bytes(8, 0));
    bad = good;
    bad[14] = 0x44;
    b.inject(bad);
    b.inject(frame(target_port + 1, Bytes(11, 'S')));
    b.inject(frame(target_port, mold(1, {})));  // Heartbeat
    Bytes system_event(12, 0);
    system_event[0] = 'S';
    system_event[11] = 'O';
    b.inject(frame(target_port, mold(1, {system_event, other, add})));
    b.idle();
    b.check(!b.fault && b.updates == 1 && b.trusted == 1, "false alarm on filtered input");
    check_quote("bid", b.last.bid, {true, 100, 10});
    ++cases;
    std::cout << "[PASS] malformed: " << cases << " scenarios including negative controls\n";
}

int main(int argc, char** argv) {
    Verilated::commandArgs(argc, argv);
    Bench b;
    constexpr Event bid{'A', 7, 10, 100, BUY}, ask{'F', 8, 15, 110, SELL};
    try {
        b.reset();
        b.send(1, bid);
        b.idle();
        b.check(b.trusted == 1, "missing initial quote");
        check_quote("bid", b.last.bid, {true, 100, 10});
        // Missing #2 could replace ref 7. #3-4 concern a different stock.
        b.send(3, ask, target_locate + 1);
        b.idle();
        b.gap(1);
        b.send(4, ask, target_locate + 1);
        b.send(2, {'U', 7, 12, 101, BUY, 135});
        b.send(3, {'E', 135, 1});
        b.send(4, ask);
        b.idle();
        b.gap(2);
        b.check(b.trusted == 1 && b.updates == 1, "late replace restored book");

        b.reset();
        b.send(1, bid);
        b.idle();
        b.send(1, bid);
        b.send(2, ask);
        b.idle();
        b.gap(1);
        b.check(b.trusted == 1 && b.updates == 1, "duplicate packet accepted");

        b.reset();
        b.send(2, ask);
        b.send(1, bid);
        b.idle();
        b.gap(1);
        b.check(!b.updates && !b.trusted, "started after missing first packet");

        b.reset();
        b.send(1, bid);
        b.send(3, {'E', 135, 1});
        b.idle();
        b.gap(1);
        b.check(b.updates == 1 && !b.trusted && !b.discarded, "in-flight BBO escaped");

        b.reset();
        b.dut.m_tready = 0;
        b.send(1, bid);
        b.idle();
        b.check(b.held, "expected stalled quote");
        b.send(3, ask);
        b.idle();
        b.gap(1);
        b.check(b.held, "lost offer at mismatch");
        b.send(2, ask);
        b.idle();
        b.dut.m_tready = 1;
        b.idle();
        b.check(b.updates == 1 && !b.trusted && b.discarded == 1, "stale transfer miscount");

        b.reset();
        b.send(1, {'D', 777});
        b.idle();
        b.send(2, bid);
        b.idle();
        b.check(!b.pulses && !b.dut.m_status_stable && !b.dut.book_valid &&
                b.updates == 1 && !b.trusted, "local rejection did not stop updates");

        b.reset();
        b.send(1, ask);
        b.idle();
        b.check(!b.pulses && b.dut.book_valid && b.trusted == 1 && !b.last.bid.valid,
                "bad reset or stale bid after restart");
        check_quote("ask", b.last.ask, {true, 110, 15});
        std::cout << "[PASS] validity: 7 scenarios, " << b.cycles << " cycles\n";
        for (bool inject_gap : {false, true}) {
            b.reset();
            b.dut.m_tready = 0;
            b.send(1, bid);
            b.idle();
            if (inject_gap) {
                b.send(3, ask);
                b.idle();
                b.gap(1);
            }
            b.check(b.held && b.dut.m_tvalid, "missing held offer before reset");
            // A reset cancels even an offer preserved across a feed fault.
            // Reuse the old reference on the opposite side to expose stale slots.
            b.reset(1);
            b.send(1, {'A', 7, 20, 125, SELL});
            b.idle();
            b.check(!b.fault && b.trusted == 1 && !b.discarded && b.updates == 1 &&
                    !b.last.bid.valid, "stale transfer, sequence or slot after reset");
            check_quote("ask", b.last.ask, {true, 125, 20});
        }
        std::cout << "[PASS] reset: stalled BBO with and without sticky feed fault\n";
        malformed_tests(b);
        b.dut.final();
    } catch (const std::exception& e) {
        std::cerr << "[FAIL] " << e.what() << '\n';
        return 1;
    }
}
