#pragma once

#include "rfq/gate.hpp"
#include <string>

namespace bench {

struct Input {
    rfq::Market market;
    std::vector<rfq::Event> events;
    std::size_t skip;
    std::span<const rfq::Event> measured() const { return std::span(events).subspan(skip); }
};

Input load(const std::string& path, std::size_t skip);

template<class Engine>
void verify(const Input& input, const std::string& path);

} // namespace bench
