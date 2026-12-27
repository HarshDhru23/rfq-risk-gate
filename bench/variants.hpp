#pragma once

#include "rfq/gate.hpp"

namespace bench {

class NestedMemberships {
    std::vector<std::vector<rfq::Edge>> products_{1};

public:
    void append(rfq::Edge edge) { products_.back().push_back(edge); }
    void finish_product() { products_.emplace_back(); }
    std::span<const rfq::Edge> operator[](std::size_t p) const { return products_[p]; }
};

struct Totals {
    rfq::Amount negative{}, position{}, positive{};

    rfq::Bounds bounds() const { return {position + negative, position, position + positive}; }
    void reserve(rfq::Amount d) { (d > 0 ? positive : negative) += d; }
    void release(rfq::Amount d) { (d > 0 ? positive : negative) -= d; }
    void fill(rfq::Amount d) {
        position += d;
        release(d);
    }
};

using Nested = rfq::Gate<rfq::OrderPool, NestedMemberships>;
using Recomputed = rfq::Gate<rfq::OrderPool, rfq::FlatMemberships, Totals>;
using FullScan = rfq::Gate<rfq::OrderPool, rfq::FlatMemberships, rfq::Bounds, true>;

} // namespace bench
