#include "rfq/gate.hpp"
#include <array>
#include <chrono>
#include <iostream>
#include <random>

#ifdef WITH_PEER
#include "risk_engine.hpp"
#endif

using namespace rfq;

namespace {
using Clock = std::chrono::steady_clock;
constexpr int batch = 300;
constexpr int repeats = 2000;
using Requests = std::array<Event, batch>;

Market market(int groups) {
    Market m{{{100000, {}}}, {}};
    for (int g = 0; g < groups; ++g) {
        m.products[0].edges.push_back({static_cast<std::size_t>(g), 75 + g});
        m.group_limits.push_back(100000);
    }
    return m;
}

template<class Factory, class Input, class Submit>
void measure(int run, const char* name, int groups, Factory make, const Input& orders, Submit submit) {
    Clock::duration elapsed{};
    int accepted = 0;
    for (int i = 0; i < repeats; ++i) {
        auto engine = make();
        const auto start = Clock::now();
        for (const auto& order : orders) accepted += submit(engine, order);
        elapsed += Clock::now() - start;
    }
    if (accepted != repeats * batch) throw std::logic_error("unexpected rejection");
    const auto ns = std::chrono::duration<double, std::nano>(elapsed).count();
    if (run) std::cout << run << ',' << name << ',' << groups << ',' << ns / accepted << '\n';
}

template<class Store>
void local(int run, const char* name, int groups, const Requests& orders) {
    const auto m = market(groups);
    measure(run, name, groups, [&] { return Gate<Store>(m, batch); }, orders,
            [](auto& engine, const auto& order) { return engine.apply(order).status == "accepted"; });
}

#ifdef WITH_PEER
bool reserve(trading::RiskEngine& peer, const trading::Order& o) {
    if (peer.validate(o)) return false;
    peer.reserve(o);
    return true;
}

void compare_peer(int run, const Requests& orders) {
    std::array<trading::Order, batch> converted{};
    for (int i = 0; i < batch; ++i) {
        const auto& o = orders[i];
        converted[i] = {o.order, "client", "A", trading::Side::Buy, 100, o.qty, o.qty};
    }
    measure(run, "cpp_simulator", 0, [] {
        return trading::RiskEngine({1000, 1000000, 1000});
    }, converted, reserve);
}

void verify_netting_case() {
    trading::RiskEngine peer({10, 10000, 10});
    Gate gate(Market{{{1000, {}}}, {}});
    Id id = 0;
    for (Amount q : {8, -8, 4}) {
        ++id;
        const auto side = q > 0 ? trading::Side::Buy : trading::Side::Sell;
        const auto size = q > 0 ? q : -q;
        const bool theirs = reserve(peer, {id, "client", "A", side, 100, size, size});
        const bool ours = gate.apply({id, Action::quote, id, 0, q}).status == "accepted";
        if (!theirs || ours != (id < 3)) throw std::logic_error("unexpected netting semantics");
    }
}
#endif
}

int main() {
    Requests orders{};
    std::mt19937 rng(42);
    Id id = 0;
    for (auto& o : orders) {
        ++id;
        o = {id, Action::quote, id, 0, 1 + static_cast<Amount>(rng() % 3)};
    }
#ifdef WITH_PEER
    verify_netting_case();
#endif
    std::cout << "run,engine,groups,ns_per_accepted_order\n";
    for (int run = 0; run <= 10; ++run) {
#ifdef WITH_PEER
        if (run % 2) compare_peer(run, orders);
#endif
        for (int groups : {0, 1, 8, 17}) {
            if (run % 2) local<OrderMap>(run, "map", groups, orders);
            local<OrderPool>(run, "pool", groups, orders);
            if (!(run % 2)) local<OrderMap>(run, "map", groups, orders);
        }
#ifdef WITH_PEER
        if (!(run % 2)) compare_peer(run, orders);
#endif
    }
}
