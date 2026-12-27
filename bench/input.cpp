#include "input.hpp"
#include "trace.hpp"
#include "variants.hpp"
#include <fstream>
#include <iostream>
#include <type_traits>

namespace bench {
using namespace rfq;

Input load(const std::string& path, std::size_t skip) {
    std::ifstream market(path + ".market"), trace(path + ".trace");
    Input input{read_market(market), {}, skip};
    for (std::string line; std::getline(trace, line);)
        input.events.push_back(parse(line));
    if (!trace.eof() || skip >= input.events.size())
        throw std::runtime_error("invalid trace or prefix length");
    return input;
}

static std::string describe(Decision d, std::size_t live, Bounds b) {
    std::ostringstream out;
    out << d.status << ' ' << d.constraint << ' ' << d.projected << ' ' << d.limit
        << " | " << live << ' ' << b.low << ' ' << b.position << ' ' << b.high;
    return out.str();
}

template<class Engine>
void verify(const Input& input, const std::string& path) {
    using Reference = std::conditional_t<std::is_same_v<Engine, Gate<OrderMap>>, Gate<>, Gate<OrderMap>>;
    Reference reference(input.market);
    Engine candidate(input.market);
    std::ifstream oracle(path + ".expected");
    const bool shared = oracle.is_open();
    std::size_t peak{}, accepted{}, rejected{};
    for (const auto& e : input.events) {
        const auto want = reference.apply(e);
        const auto got = candidate.apply(e);
        auto fail = [&](std::size_t i, const std::string& expected) {
            throw std::logic_error("event " + std::to_string(e.seq) + " constraint " +
                std::to_string(i) + " expected " + expected + " observed " +
                describe(got, candidate.live(), candidate.bounds(i)));
        };
        if (got != want || candidate.live() != reference.live())
            fail(0, describe(want, reference.live(), reference.bounds(0)));
        for (std::size_t i = 0; i < reference.constraints(); ++i) {
            if (candidate.bounds(i) != reference.bounds(i))
                fail(i, describe(want, reference.live(), reference.bounds(i)));
        }
        if (shared) {
            std::string status;
            std::size_t live{};
            Amount low{}, position{}, high{}, leaves{};
            if (!(oracle >> status >> live >> low >> position >> high >> leaves))
                fail(0, "oracle row");
            const Bounds b{low * scale, position * scale, high * scale};
            if (got.status != status || candidate.live() != live || candidate.bounds(0) != b)
                fail(0, describe({status}, live, b));
        }
        if (got.status == "halted" || got.status == "invalid" || got.status == "duplicate" ||
            got.status == "capacity")
            fail(0, "valid benchmark decision");
        peak = std::max(peak, candidate.live());
        accepted += got.status == "accepted";
        rejected += got.status == "reject";
    }
    if (shared && !(oracle >> std::ws).eof()) throw std::runtime_error("extra oracle rows");
    std::cout << "peak," << peak << ",1\naccepted," << accepted
              << ",1\nrejected," << rejected << ",1\n";
}

// Keep verification out of the optimizer's inlining decisions for timed code.
template void verify<Gate<>>(const Input&, const std::string&);
template void verify<Gate<OrderMap>>(const Input&, const std::string&);
template void verify<Nested>(const Input&, const std::string&);
template void verify<FullScan>(const Input&, const std::string&);
template void verify<Recomputed>(const Input&, const std::string&);

} // namespace bench
