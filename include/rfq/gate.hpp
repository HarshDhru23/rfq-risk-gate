#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace rfq {

using Id = std::uint64_t;
using Amount = std::int64_t;
constexpr Amount scale = 100;
constexpr Amount max_input = 1'000'000'000;

struct Edge {
    std::size_t group;
    Amount weight;
};

struct Product {
    Amount limit;
    std::vector<Edge> edges;
};

struct Market {
    std::vector<Product> products;
    std::vector<Amount> group_limits;
};

struct Bounds {
    Amount low{}, position{}, high{};
    bool operator==(const Bounds&) const = default;

    const Bounds& bounds() const { return *this; }
    void reserve(Amount d) { (d > 0 ? high : low) += d; }
    void release(Amount d) { (d > 0 ? high : low) -= d; }
    void fill(Amount d) {
        position += d;
        (d > 0 ? low : high) += d;
    }
};

enum class Action { quote, hedge, fill, cancel, release };
struct Event {
    Id seq;
    Action action;
    Id order;
    std::size_t product{};
    Amount qty{};
};

struct Decision {
    std::string_view status;
    std::size_t constraint{};
    Amount projected{};
    Amount limit{};
    bool operator==(const Decision&) const = default;
};

struct Order {
    std::size_t product;
    Amount remaining;
    bool whole;
    bool cancelling{};
};

class OrderMap {
    std::unordered_map<Id, Order> live_;

public:
    explicit OrderMap(std::size_t capacity) { live_.reserve(capacity); }
    void insert(Id id, Order order) { live_.emplace(id, order); }
    void erase(Id id) { live_.erase(id); }
    Order* find(Id id) {
        auto it = live_.find(id);
        return it == live_.end() ? nullptr : &it->second;
    }
};

class OrderPool {
    static constexpr std::size_t end = std::numeric_limits<std::size_t>::max();
    struct Slot {
        Id key;
        Order order;
        std::size_t next;
    };
    std::vector<Slot> slots_;
    std::vector<std::size_t> heads_;
    std::size_t free_{};

    std::size_t& bucket(Id id) { return heads_[id % heads_.size()]; }

public:
    // An odd modulus spreads IDs even when lifecycles advance by 2 or 4 events.
    explicit OrderPool(std::size_t capacity) : slots_(capacity), heads_(capacity | 1, end) {
        for (std::size_t i = 0; i < capacity; ++i)
            slots_[i].next = i + 1 < capacity ? i + 1 : end;
        if (!capacity) throw std::invalid_argument("empty order pool");
    }

    void insert(Id id, Order order) {
        if (free_ == end) throw std::length_error("full order pool");
        auto& head = bucket(id);
        const auto index = free_;
        free_ = slots_[index].next;
        slots_[index] = {id, order, head};
        head = index;
    }

    Order* find(Id id) {
        for (auto i = bucket(id); i != end; i = slots_[i].next)
            if (slots_[i].key == id) return &slots_[i].order;
        return nullptr;
    }

    void erase(Id id) {
        auto* link = &bucket(id);
        while (*link != end) {
            const auto index = *link;
            auto& slot = slots_[index];
            if (slot.key == id) {
                *link = slot.next;
                slot.next = free_;
                free_ = index;
                return;
            }
            link = &slot.next;
        }
    }
};

// Inputs are validated when loading the market and submitting the order.
inline Amount projected(const Bounds& b, Amount delta) {
    return (delta > 0 ? b.high : b.low) + delta;
}

inline bool within_limit(Amount value, Amount limit) {
    return value <= limit && value >= -limit;
}

class FlatMemberships {
    std::vector<std::size_t> offsets_{0};
    std::vector<Edge> edges_;

public:
    void append(Edge edge) { edges_.push_back(edge); }
    void finish_product() { offsets_.push_back(edges_.size()); }
    std::span<const Edge> operator[](std::size_t p) const {
        return {edges_.data() + offsets_[p], offsets_[p + 1] - offsets_[p]};
    }
};

template<class Store = OrderPool, class Memberships = FlatMemberships,
         class Exposure = Bounds, bool ScanAll = false>
class Gate {
    struct Constraint {
        Amount limit;
        Exposure exposure{};
    };

    std::vector<Constraint> limits_;
    Memberships memberships_;
    std::size_t products_, capacity_, live_{};
    Store orders_;
    Id last_{};
    bool stopped_{};

    template<class F>
    void visit(std::size_t product, Amount qty, F operation) {
        for (auto [index, weight] : memberships_[product])
            operation(limits_[index].exposure, qty * weight);
    }

    Decision halt() {
        stopped_ = true;
        return {"halted"};
    }

    Decision submit(const Event& e) {
        if (e.product >= products_ || e.order != e.seq || e.qty == 0 ||
            e.qty < -max_input || e.qty > max_input)
            return {"invalid"};
        if (live_ == capacity_) return {"capacity"};

        Decision first{"accepted"};
        for (auto [index, weight] : memberships_[e.product]) {
            const auto& [limit, exposure] = limits_[index];
            const auto next = projected(exposure.bounds(), weight * e.qty);
            if (!within_limit(next, limit)) {
                if constexpr (!ScanAll) return {"reject", index, next, limit};
                if (!first.limit) first = {"reject", index, next, limit};
            }
        }
        if constexpr (ScanAll) {
            if (first.limit) return first;
        }

        orders_.insert(e.order, {e.product, e.qty, e.action == Action::quote});
        ++live_;
        visit(e.product, e.qty, [](Exposure& b, Amount d) { b.reserve(d); });
        return {"accepted"};
    }

    Decision update(const Event& e) {
        Order* order = orders_.find(e.order);
        if (!order || order->product != e.product) return halt();
        if (e.action == Action::fill) {
            const auto left = order->remaining;
            const auto size = left < 0 ? -left : left;
            if (e.qty <= 0 || e.qty > size || (order->whole && e.qty != size))
                return halt();
            const auto filled = left < 0 ? -e.qty : e.qty;
            visit(e.product, filled, [](Exposure& b, Amount d) { b.fill(d); });
            order->remaining -= filled;
            if (order->remaining) return {"partial"};
        } else if (e.action == Action::cancel && !e.qty) {
            order->cancelling = true;
            return {"pending_cancel"};
        } else if (e.action == Action::release && !e.qty) {
            visit(e.product, order->remaining, [](Exposure& b, Amount d) { b.release(d); });
        } else {
            return halt();
        }
        orders_.erase(e.order);
        --live_;
        return {e.action == Action::fill ? "filled" : "released"};
    }

public:
    explicit Gate(const Market& m, std::size_t capacity = 4096)
        : products_(m.products.size()), capacity_(capacity), orders_(capacity) {
        auto add_limit = [&](Amount limit) {
            if (limit <= 0 || limit > max_input * scale)
                throw std::invalid_argument("invalid limit");
            limits_.push_back({limit});
        };
        if (!products_ || !capacity) throw std::invalid_argument("empty gate");
        std::vector<std::size_t> seen(m.group_limits.size(), products_);
        for (std::size_t p = 0; p < products_; ++p) {
            const auto& product = m.products[p];
            add_limit(product.limit);
            memberships_.append({p, scale});
            for (auto [g, w] : product.edges) {
                if (g >= seen.size() || seen[g] == p || !w || w < -max_input || w > max_input)
                    throw std::invalid_argument("invalid membership");
                seen[g] = p;
                memberships_.append({products_ + g, w});
            }
            memberships_.finish_product();
        }
        for (auto limit : m.group_limits) add_limit(limit);
    }

    Decision apply(const Event& e) {
        if (stopped_ || !e.seq) return halt();
        if (e.seq <= last_) return {"duplicate"};
        if (e.seq != last_ + 1) return halt();
        last_ = e.seq;
        if (e.action == Action::quote || e.action == Action::hedge)
            return submit(e);
        return update(e);
    }

    decltype(auto) bounds(std::size_t index) const { return limits_.at(index).exposure.bounds(); }
    std::size_t constraints() const { return limits_.size(); }
    std::size_t live() const { return live_; }
};

} // namespace rfq
