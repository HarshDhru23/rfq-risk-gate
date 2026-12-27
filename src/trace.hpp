#pragma once

#include "rfq/gate.hpp"
#include <sstream>
#include <string>

namespace rfq {

inline Market read_market(std::istream& in) {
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

inline Event parse(const std::string& line) {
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

} // namespace rfq
