#pragma once

#include "tickflow_test.hpp"

#include <array>
#include <iostream>
#include <random>

// Track quantities only to generate legal operations. The separate GoldenModel
// computes every expected quote before the DUT sees the Ethernet frames.
inline void random_orders(Scenario& scenario, uint32_t seed) {
    struct Live {
        uint64_t ref;
        uint32_t shares;
        bool side;
    };
    std::vector<Live> live;
    std::mt19937 rng(seed);
    auto pick = [&](uint32_t limit) -> uint32_t { return rng() % limit; };
    uint64_t serial = 1ULL << 56;
    // Bias starts toward 16 buckets and exercise the high bit of each ref.
    auto new_ref = [&]() { return (serial++ << 7) | pick(16); };
    auto price = [&](bool side) { return (side == BUY ? 10000u : 10100u) + pick(8); };

    auto next_event = [&]() -> Event {
        const auto action = pick(100);
        if (live.empty() || (action < 32 && live.size() < TABLE_DEPTH)) {
            const bool side = pick(2);
            live.push_back({new_ref(), 1 + pick(1000), side});
            const auto& o = live.back();
            return {pick(2) ? MSG_ADD : MSG_ADD_MPID, o.ref, o.shares, price(side), side};
        }
        const auto index = pick(live.size());
        const auto old = live[index];
        if (action < 54) {
            auto& o = live[index];
            o.ref = new_ref();
            o.shares = 1 + pick(1000);
            return {MSG_REPLACE, old.ref, o.shares, price(old.side), !old.side, o.ref};
        }
        const uint8_t reductions[] = {MSG_EXEC, MSG_EXEC_P, MSG_CANCEL};
        const uint8_t type = action < 77 ? reductions[pick(3)] : MSG_DELETE;
        const auto qty = type == MSG_DELETE || pick(3) == 0
                       ? old.shares : 1 + pick(old.shares);
        if (qty == old.shares) {
            live[index] = live.back();
            live.pop_back();
        } else {
            live[index].shares -= qty;
        }
        return {type, old.ref, type == MSG_DELETE ? 0u : qty};
    };

    constexpr unsigned events = 10000;
    std::array<unsigned, 256> counts{};
    uint64_t sequence = 1;
    unsigned generated = 0, filtered = 0;
    while (generated < events) {
        std::vector<Stimulus> packet;
        const auto length = 1 + pick(12);
        while (packet.size() < length && generated < events) {
            if (pick(5) == 0) {
                // A better bid would be immediately visible if filtering failed.
                packet.push_back({{MSG_ADD, new_ref(), 1, 20000, BUY}, target_locate ^ 0x8000});
                ++filtered;
            } else {
                const Event e = next_event();
                packet.push_back({e});
                ++counts[e.type];
                ++generated;
            }
        }
        scenario.packet(sequence, packet);
        sequence += packet.size();  // Includes every non-target message.
    }
    for (const auto& o : live) scenario.packet(sequence++, {{{MSG_DELETE, o.ref}}});
    const auto final = scenario.model.get_bbo();
    if (final.bid.valid || final.ask.valid || scenario.expected.size() != events + live.size())
        throw std::logic_error("Invalid random stream or incomplete drain");
    std::cout << "[RUN] " << events << " target events";
    for (char type : std::string("AFECXDU")) {
        if (!counts[type]) throw std::logic_error("Missing event type");
        std::cout << " " << type << "=" << counts[type];
    }
    std::cout << " other_stock=" << filtered << " drain=" << live.size() << '\n';
}
