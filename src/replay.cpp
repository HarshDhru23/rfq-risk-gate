#include "trace.hpp"
#include <fstream>
#include <iostream>

using namespace rfq;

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
