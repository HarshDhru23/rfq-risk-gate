#include "counters.hpp"
#include "trace.hpp"
#include "variants.hpp"
#include <charconv>
#include <chrono>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <type_traits>

#ifdef COUNT_ALLOCATIONS
namespace bench { extern std::size_t allocations; }
#endif

namespace {
using namespace rfq;
using Clock = std::chrono::steady_clock;
using Ns = std::chrono::nanoseconds;

auto ns(Clock::duration d) { return std::chrono::duration_cast<Ns>(d).count(); }

std::size_t number(std::string_view s) {
    std::size_t n{};
    auto end = s.data() + s.size();
    auto result = std::from_chars(s.data(), end, n);
    if (result.ec != std::errc{} || result.ptr != end)
        throw std::invalid_argument("invalid number");
    return n;
}

struct Input {
    Market market;
    std::vector<Event> events;
    std::size_t skip;
    std::span<const Event> measured() const { return std::span(events).subspan(skip); }
};

Input load(const std::string& path, std::size_t skip) {
    std::ifstream market(path + ".market"), trace(path + ".trace");
    Input input{read_market(market), {}, skip};
    for (std::string line; std::getline(trace, line);)
        input.events.push_back(parse(line));
    if (!trace.eof() || skip >= input.events.size())
        throw std::runtime_error("invalid trace or prefix length");
    return input;
}

void metric(std::string_view name, double value, std::size_t samples = 1) {
    std::cout << name << ',' << value << ',' << samples << '\n';
}

std::string describe(Decision d, std::size_t live, Bounds b) {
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
    metric("peak", peak);
    metric("accepted", accepted);
    metric("rejected", rejected);
}

template<class Engine>
Engine prepare(const Input& input) {
    Engine engine(input.market);
    for (const auto& e : std::span(input.events).first(input.skip)) engine.apply(e);
    return engine;
}

std::uint64_t token(const Decision& d) {
    return d.status.front() + d.status.size() + d.constraint + static_cast<Id>(d.projected);
}

template<class Engine>
std::uint64_t replay(Engine& engine, std::span<const Event> events) {
    std::uint64_t checksum{};
    for (const auto& e : events) checksum += token(engine.apply(e));
    return checksum;
}

void percentiles(std::string_view name, std::vector<Ns::rep>& times) {
    std::sort(times.begin(), times.end());
    const auto n = times.size();
    for (auto p : {500, 990, 999}) {
        if (p == 999 && n < 1'000'000) continue;
        const auto value = times[(p * n - 1) / 1000];
        metric(std::string(name) + (p == 500 ? "_p50" : p == 990 ? "_p99" : "_p999"), value, n);
    }
}

std::string_view operation(Action action, Decision d) {
    if (d.status != "accepted") return d.status;
    return action == Action::quote ? "quote" : "hedge";
}

template<class Engine>
std::uint64_t latency(const Input& input, std::size_t repeats) {
    std::map<std::string_view, std::vector<Ns::rep>> samples;
    std::uint64_t checksum{};
    for (std::size_t i = 0; i < repeats; ++i) {
        auto engine = prepare<Engine>(input);
        for (const auto& e : input.measured()) {
            const auto start = Clock::now();
            const auto decision = engine.apply(e);
            const auto end = Clock::now();
            checksum += token(decision);
            samples[operation(e.action, decision)].push_back(ns(end - start));
        }
    }
    for (auto& [name, series] : samples) percentiles(name, series);
    return checksum;
}

template<class Engine>
std::uint64_t load_test(const Input& input, std::size_t rate) {
    if (rate > 1'000'000'000) throw std::invalid_argument("rate exceeds clock resolution");
    auto engine = prepare<Engine>(input);
    std::vector<Ns::rep> responses(input.measured().size());
    std::size_t i{}, backlog{};
    std::uint64_t checksum{};
    std::vector<Ns::rep> schedule(responses.size());
    for (std::size_t j = 0; j < schedule.size(); ++j)
        schedule[j] = j * 1'000'000'000ULL / rate;
    const auto origin = Clock::now();
    Ns::rep now{};
    for (const auto& e : input.measured()) {
        while (now < schedule[i]) now = ns(Clock::now() - origin);
        const auto decision = engine.apply(e);
        now = ns(Clock::now() - origin);
        checksum += token(decision);
        responses[i++] = now;
    }
    metric("completion_ns", now, i);
    std::size_t arrived{};
    for (std::size_t j = 0; j < i; ++j) {
        while (arrived < i && schedule[arrived] <= responses[j]) ++arrived;
        backlog = std::max(backlog, arrived - j - 1);
        responses[j] -= schedule[j];
    }
    percentiles("response", responses);
    metric("backlog", backlog);
    metric("drops", 0);
    return checksum;
}

template<class Engine>
void measure(const Input& input, std::string_view mode, std::size_t repeats) {
    const auto expected = [&] {
        auto warm = prepare<Engine>(input);
        return replay(warm, input.measured());
    }();
    std::uint64_t checksum{};
    if (mode == "load") {
        checksum = load_test<Engine>(input, repeats);
        repeats = 1;
    } else if (mode == "latency") {
        checksum = latency<Engine>(input, repeats);
    } else {
        bench::Counters counters;
        std::vector<Ns::rep> batches(repeats);
        const auto n = input.measured().size() * repeats;
        if (mode == "counters") counters.open_group();
        for (std::size_t i = 0; i < repeats; ++i) {
            auto engine = prepare<Engine>(input);
            if (mode == "speed") {
                const auto start = Clock::now();
                checksum += replay(engine, input.measured());
                batches[i] = ns(Clock::now() - start);
            } else if (mode == "counters") {
                counters.start();
                checksum += replay(engine, input.measured());
                counters.stop();
#ifdef COUNT_ALLOCATIONS
            } else if (mode == "allocations") {
                const auto before = bench::allocations;
                checksum += replay(engine, input.measured());
                batches[i] = bench::allocations - before;
#endif
            } else throw std::invalid_argument("unknown measurement mode");
        }
        if (mode == "counters") {
            constexpr const char* names[]{"cycles", "instructions", "branches", "branch_misses",
                                          "cache_misses", "l1_misses"};
            std::size_t i{};
            for (auto value : counters.read_group()) metric(names[i++], value, n);
        } else {
            double total{};
            for (auto batch : batches) total += batch;
            if (mode == "speed") {
                metric("ns_per_event", total / n, n);
                percentiles("batch", batches);
            } else metric("allocations", total, n);
        }
    }
    if (expected * repeats != checksum) throw std::logic_error("checksum mismatch");
    std::cout << "checksum," << checksum << ",1\n";
}
} // namespace

int main(int argc, char** argv) try {
    std::cout.precision(16);
    if (argc == 2 && std::string_view(argv[1]) == "timer") {
        std::vector<Ns::rep> times(1'000'000);
        for (auto& t : times) {
            const auto start = Clock::now();
            t = ns(Clock::now() - start);
        }
        percentiles("timer", times);
        return 0;
    }
    if (argc < 5 || argc > 6)
        throw std::invalid_argument("usage: risk_lab ENGINE TRACE_PREFIX MODE REPEATS_OR_RATE [SKIP]");
    const std::string_view engine = argv[1];
    const auto input = load(argv[2], argc == 6 ? number(argv[5]) : 0);
    const auto n = number(argv[4]);
    if (!n || n > std::numeric_limits<std::size_t>::max() / input.measured().size())
        throw std::invalid_argument("invalid count");
    auto run = [&]<class Engine>() {
        verify<Engine>(input, argv[2]);
        measure<Engine>(input, argv[3], n);
    };
    if (engine == "pool") run.operator()<Gate<>>();
    else if (engine == "map") run.operator()<Gate<OrderMap>>();
    else if (engine == "scan") run.operator()<bench::FullScan>();
    else if (engine == "nested") run.operator()<bench::Nested>();
    else if (engine == "totals") run.operator()<bench::Recomputed>();
    else throw std::invalid_argument("unknown engine");
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
