#include "rfq/gate.hpp"

using namespace rfq;
using enum Action;

void check(bool ok) {
    if (!ok) throw std::runtime_error("gate invariant failed");
}

int main() {
    OrderPool pool(2);
    pool.insert(1, {0, 2, false});
    pool.insert(4, {1, 4, true});
    pool.erase(1);
    pool.insert(7, {0, 1, false});
    check(!pool.find(1) && pool.find(4)->remaining == 4 && pool.find(7)->remaining == 1);

    OrderPool chain(64);
    for (Id i = 1; i <= 64; ++i) chain.insert(i * 65, {0, static_cast<Amount>(i), false});
    try {
        chain.insert(1, {0, 2, false});
        check(false);
    } catch (const std::length_error&) {}
    for (Id i = 1; i <= 64; ++i) {
        check(chain.find(i * 65)->remaining == static_cast<Amount>(i));
        chain.erase(i * 65);
        chain.insert(4160 + i * 65, {0, 1, true});
        check(!chain.find(i * 65));
    }

    const Market ordered{{{1000, {{1, -200}, {0, 300}}}}, {100, 100}};
    Gate<OrderPool, FlatMemberships, Bounds, true> scan(ordered);
    check(scan.apply({1, quote, 1, 0, 1}) == Decision{"reject", 2, -200, 100});
    check(scan.apply({2, quote, 2, 0, 11}) == Decision{"reject", 0, 1100, 1000});
    check(!scan.live() && scan.bounds(2) == Bounds{});
    Gate zero(ordered, 1);
    check(zero.apply({0, quote, 0, 0, 1}).status == "halted");

    const Market market{{{1000, {{0, 250}}}, {1000, {{0, -150}}}}, {1000}};
    Gate gate(market, 2);
    check(gate.apply({1, quote, 1, 0, 4}).status == "accepted");
    check(gate.apply({1, quote, 1, 0, 4}).status == "duplicate");
    check(gate.apply({2, hedge, 2, 1, -1}) == Decision{"reject", 2, 1150, 1000});
    check(gate.bounds(1) == Bounds{} && gate.live() == 1);
    check(gate.apply({3, hedge, 3, 1, 6}).status == "accepted");
    check(gate.apply({4, quote, 4, 0, -1}).status == "capacity");
    check(gate.apply({5, cancel, 3, 1}).status == "pending_cancel");
    check(gate.bounds(2) == Bounds{-900, 0, 1000});
    check(gate.apply({6, fill, 3, 1, 2}).status == "partial");
    check(gate.bounds(2) == Bounds{-900, -300, 700});
    check(gate.apply({7, release, 3, 1}).status == "released");
    check(gate.bounds(2) == Bounds{-300, -300, 700});
    check(gate.apply({8, quote, 8, 0, -1}).status == "accepted");
    check(gate.apply({9, fill, 1, 0, 1}).status == "halted");
    check(gate.apply({10, release, 1, 0}).status == "halted");

    Gate reused(market, 1);
    check(reused.apply({1, hedge, 1, 0, 1}).status == "accepted");
    check(reused.apply({2, release, 1, 0}).status == "released");
    check(reused.apply({3, quote, 3, 0, 1}).status == "accepted");
    check(reused.apply({4, fill, 1, 0, 1}).status == "halted");
    check(reused.live() == 1 && reused.bounds(0) == Bounds{0, 0, 100});
    Gate gap(market);
    check(gap.apply({2, hedge, 2, 0, 1}).status == "halted");
    Gate stale(market);
    check(stale.apply({1, release, 1, 0}).status == "halted");
    Gate bad(market);
    check(bad.apply({1, hedge, 1, 0, std::numeric_limits<Amount>::min()}).status == "invalid");
    check(bad.apply({2, hedge, 2, 0, 11}) == Decision{"reject", 0, 1100, 1000});
    check(bad.apply({3, hedge, 3, 0, -2}).status == "accepted");
    check(bad.apply({4, fill, 3, 0, 3}).status == "halted");
    check(bad.bounds(0) == Bounds{-200, 0, 0});
    try {
        Gate invalid(Market{{{1000, {{0, 1}, {0, 2}}}}, {1000}});
        check(false);
    } catch (const std::invalid_argument&) {}
}
