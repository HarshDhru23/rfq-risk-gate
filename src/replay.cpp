#include "rfq/gate.hpp"
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

using namespace rfq;

Market read_market(std::istream& in) {
    std::size_t products, groups;
    if (!(in >> products >> groups) || products > 100000 || groups > 100000)
        throw std::runtime_error("invalid market header");
    Market m;
    m.products.resize(products);
    m.group_limits.resize(groups);
    for (auto& p : m.products)
        if (!(in >> p.limit)) throw std::runtime_error("missing product limit");
    for (auto& g : m.group_limits)
        if (!(in >> g)) throw std::runtime_error("missing group limit");
    while (in >> std::ws && !in.eof()) {
        std::size_t product;
        Edge edge{};
        if (!(in >> product >> edge.group >> edge.weight) || product >= products)
            throw std::runtime_error("bad membership");
        m.products[product].edges.push_back(edge);
    }
    return m;
}

Event parse(const std::string& line) {
    std::istringstream row(line);
    Event e{};
    std::string name, extra;
    if (!(row >> e.seq >> name >> e.order >> e.product >> e.qty) || row >> extra)
        throw std::runtime_error("bad event");
    if (name == "quote") e.action = Action::quote;
    else if (name == "hedge") e.action = Action::hedge;
    else if (name == "cancel") e.action = Action::cancel;
    else if (name == "fill") e.action = Action::fill;
    else if (name == "release") e.action = Action::release;
    else throw std::runtime_error("unknown event");
    return e;
}

int main(int argc, char** argv) try {
    const bool full = argc == 4 && std::string_view(argv[3]) == "--state";
    if (argc != 3 && !full) throw std::runtime_error("usage: replay MARKET TRACE [--state]");
    std::ifstream market(argv[1]), trace(argv[2]);
    if (!market || !trace) throw std::runtime_error("cannot open input");
    const auto config = read_market(market);
    Gate gate(config);
    const auto count = config.products.size();
    for (std::string line; std::getline(trace, line);) {
        const auto e = parse(line);
        const auto d = gate.apply(e);
        std::cout << e.seq << ' ' << d.status;
        if (d.status == "reject") {
            const bool group = d.constraint >= count;
            std::cout << (group ? " group=" : " product=")
                      << (group ? d.constraint - count : d.constraint)
                      << " projected=" << d.projected << " limit=" << d.limit;
        }
        if (full) {
            std::cout << " | " << gate.live();
            for (std::size_t i = 0; i < gate.constraints(); ++i) {
                const auto& b = gate.bounds(i);
                std::cout << ' ' << b.low << ' ' << b.position << ' ' << b.high;
            }
        }
        std::cout << '\n';
        if (d.status == "halted") return 2;
    }
    if (trace.bad()) throw std::runtime_error("trace read failed");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
