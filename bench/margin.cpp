#include "rfq/gate.hpp"
#include <atomic>
#include <chrono>
#include <fstream>
#include <iostream>

namespace {
using namespace rfq;
struct Sample {
    Bounds bounds;
    Amount quantity;
};

std::size_t accepted(const std::vector<Sample>& samples) {
    std::size_t count{};
    for (const auto& [b, q] : samples)
        count += within_limit(projected(b, q * scale), 10 * scale);
    return count;
}
} // namespace

int main(int argc, char** argv) try {
    if (argc != 2) throw std::invalid_argument("usage: risk_margin margin.txt");
    std::ifstream in(argv[1]);
    std::vector<Sample> samples;
    std::size_t expected{};
    Amount x, buy, sell, q, margin;
    while (in >> x >> buy >> sell >> q >> margin) {
        if (x < -10 || x > 10 || buy < 0 || buy > 10 - x || sell < 0 || sell > 10 + x ||
            !q || q < -10 || q > 10 || margin < -1)
            throw std::invalid_argument("invalid state");
        const Bounds b{(x - sell) * scale, x * scale, (x + buy) * scale};
        if (within_limit(projected(b, q * scale), 10 * scale) != (margin <= 10))
            throw std::logic_error("margin mismatch at row " + std::to_string(samples.size() + 1));
        expected += margin <= 10;
        samples.push_back({b, q});
    }
    if (!in.eof() || samples.size() != 4096) throw std::invalid_argument("expected 4096 states");

    using Clock = std::chrono::steady_clock;
    std::cout << "run,ns_per_check,accepted\n";
    for (int run = 0; run <= 10; ++run) {
        std::size_t checksum{};
        constexpr int repeats = 2000;
        const auto start = Clock::now();
        for (int i = 0; i < repeats; ++i) {
            std::atomic_signal_fence(std::memory_order_acq_rel);
            checksum += accepted(samples);
        }
        const auto elapsed = std::chrono::duration<double, std::nano>(Clock::now() - start);
        if (checksum != expected * repeats) throw std::logic_error("checksum mismatch");
        if (run) std::cout << run << ',' << elapsed.count() / (samples.size() * repeats)
                           << ',' << checksum << '\n';
    }
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
