#pragma once

#include <cstdint>
#include <unordered_map>

constexpr uint8_t MSG_ADD = 'A', MSG_ADD_MPID = 'F';
constexpr uint8_t MSG_EXEC = 'E', MSG_EXEC_P = 'C', MSG_CANCEL = 'X';
constexpr uint8_t MSG_DELETE = 'D', MSG_REPLACE = 'U';
constexpr unsigned TABLE_DEPTH = 128;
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
