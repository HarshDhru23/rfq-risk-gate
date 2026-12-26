#include "rfq/gate.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>

using namespace rfq;

namespace {
constexpr std::size_t symbols = 300;
constexpr std::size_t groups = 48;

Market universe() {
    Market m;
    m.group_limits.assign(groups, 30 * scale);
    for (std::size_t p = 0; p < symbols; ++p) {
        Product product{12 * scale, {}};
        const std::size_t count = p == 0 ? 17 : p < 5 ? 8 : p < 100 ? 1 : 0;
        for (std::size_t j = 0; j < count; ++j) {
            const Amount weight = 50 + 25 * ((p + j) % 9);
            product.edges.push_back({(p + 7 * j) % groups, j % 2 ? -weight : weight});
        }
        m.products.push_back(std::move(product));
    }
    return m;
}

void write_market(const Market& m, std::ostream& out) {
    out << symbols << ' ' << groups << '\n';
    for (const auto& p : m.products) out << p.limit << '\n';
    for (auto limit : m.group_limits) out << limit << '\n';
    for (std::size_t p = 0; p < symbols; ++p)
        for (auto [g, weight] : m.products[p].edges)
            out << p << ' ' << g << ' ' << weight << '\n';
}

Amount quote_price(Amount mid, Amount inventory, int customer_side) {
    const int skew = (inventory > 0) - (inventory < 0);
    return mid + customer_side - skew;
}

struct Pending {
    Id id;
    std::size_t product;
    Amount size;
    bool won;
};

class Dealer {
    Gate<> gate_;
    std::mt19937 rng_;
    Id seq_{};
    std::ostream& trace_;
    std::vector<Amount> mid_ = std::vector<Amount>(symbols, 10000);

    Amount inventory(std::size_t p) const { return gate_.bounds(p).position / scale; }

    bool send(Action action, Id id, std::size_t p, Amount qty) {
        constexpr std::string_view names[]{"quote", "hedge", "fill", "cancel", "release"};
        Event e{++seq_, action, id, p, qty};
        const auto decision = gate_.apply(e);
        if (decision.status == "halted" || decision.status == "invalid")
            throw std::logic_error("invalid simulated event");
        trace_ << seq_ << ' ' << names[static_cast<int>(action)] << ' '
               << id << ' ' << p << ' ' << qty << '\n';
        return decision.status == "accepted";
    }

public:
    Dealer(const Market& m, unsigned seed, std::ostream& out)
        : gate_(m), rng_(seed), trace_(out) {}

    void interval() {
        std::vector<Pending> batch;
        const auto count = rng_() % 301;
        for (unsigned i = 0; i < count; ++i) {
            const auto p = rng_() % symbols;
            mid_[p] += static_cast<int>(rng_() % 3) - 1;
            const int side = rng_() % 2 ? 1 : -1;
            const Amount size = 1 + rng_() % 6;
            const auto price = quote_price(mid_[p], inventory(p), side);
            const Amount tolerance = rng_() % 3;
            const bool won = side * (price - mid_[p]) <= tolerance;
            const Id id = seq_ + 1;
            if (send(Action::quote, id, p, -side * size))
                batch.push_back({id, p, size, won});
        }
        for (const auto& q : batch)
            send(q.won ? Action::fill : Action::release, q.id, q.product, q.won ? q.size : 0);

        for (std::size_t p = 0; p < symbols; ++p) {
            const auto qty = std::clamp<Amount>(-inventory(p), -3, 3);
            const Id id = seq_ + 1;
            if (qty && send(Action::hedge, id, p, qty))
                send(Action::fill, id, p, qty < 0 ? -qty : qty);
        }
    }
};
}

int main(int argc, char** argv) try {
    if (argc != 3) throw std::runtime_error("usage: dealer DIRECTORY SEED");
    const std::filesystem::path dir(argv[1]);
    const auto seed = std::stoul(argv[2]);
    std::filesystem::create_directories(dir);
    std::ofstream config(dir / "dealer.market"), trace(dir / "dealer.trace");
    const auto market = universe();
    write_market(market, config);
    Dealer dealer(market, seed, trace);
    for (int i = 0; i < 100; ++i) dealer.interval();
    if (!config.flush() || !trace.flush()) throw std::runtime_error("cannot write scenario");
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
