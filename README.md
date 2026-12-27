# RFQ Risk Gate

A single-writer C++20 pre-trade risk gate for dealer quotes and hedges. It checks product and weighted group limits before reserving capacity, even when outstanding orders can fill in any order.

## How the gate works

Starting flat with a limit of 10 lots, a pending buy of 8 and a pending sell of 8 leave room to buy only 2 more. A new buy of 4 would let the two buys fill first and take the position to 12.

For each constraint, the [gate](include/rfq/gate.hpp) starts both bounds at confirmed exposure. It multiplies each outstanding quantity by its weight, adds negative contributions to the lower bound and positive ones to the upper bound. It checks the product first, then groups in configured order. Exact limits pass. A rejection reports the first breach and leaves exposure unchanged.

The gate updates these bounds incrementally. It stores group memberships contiguously and live orders in a preallocated pool. Quotes fill in full, hedges can fill partially, and a cancel request keeps the remainder reserved until a fill or confirmed release.

## Build and run

Requires CMake 3.20+, a C++20 compiler and Python 3.10+ for tests. The core build is self-contained.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DPEER_DIR= -DSANITIZE=OFF
cmake --build build -j 4
ctest --test-dir build --output-on-failure
./build/replay data/demo.market data/demo.trace --state
```

In the demo, event 3 would take the group to 10.50 against a limit of 10.00. The gate rejects it. After the sell hedge fills, the same request passes at event 5.

## Dealer strategy

The [simulated dealer](src/dealer.cpp) runs 100 intervals across 300 products and 48 groups. It quotes one tick either side of the reference price, shifting both prices one tick down when long or up when short. After resolving each batch, it hedges up to three lots per product toward flat. Quotes and hedges both pass through the gate.

```sh
./build/dealer build/sample 42
./build/replay build/sample/dealer.market build/sample/dealer.trace > build/decisions.txt
```

<details>
<summary>Replay format</summary>

Trace rows contain `sequence action order_id product quantity`. New orders use their sequence as ID. Buys are positive, sells negative. Fills use positive quantities. Duplicate positive sequences are ignored. A zero sequence, gap or impossible execution halts replay.

The market starts with product and group counts, then product limits, group limits and `product group weight` rows. IDs are zero-based. Limits, weights and exposure use hundredths. With `--state`, replay prints the live count and lower, confirmed and upper exposure for each product then group.

</details>

## Native Linux results

On the 53,106-event dealer replay, the pool took **14.16 ns/event** versus **23.93 ns/event** for a reserved hash map. With 85% of slots occupied, switching to an odd bucket count reduced p99 cancel time from **61 to 47 ns**. The allocation probe recorded no pool allocations after setup.

| Shared workload | RFQ Risk Gate | Peer |
|---|---:|---:|
| Two-sided orders, fills and cancellations | 6.90 ns/event | Tickrail · 12.57 ns/event |
| 300 accepted buys, check and reserve | 6.55 ns/order | C++ simulator · 51.95 ns/order |
| Read-only unit-margin arithmetic | 0.884 ns/check | exchange-core · 2.081 ns/check |

Times are medians of ten runs pinned to CPU 7 on an Intel Core Ultra 5 125H. The gate used GCC 13.3 in Release mode. Compare within each row. The peers perform different checks and the timings exclude matching and transport. See [workloads, tradeoffs and pinned revisions](PLAN.md) and [individual measurements](bench/linux/measurements.csv). The [original WSL sample](bench/sample.csv) is separate.

## Native Linux experiments

Choose an allowed CPU with an idle SMT sibling. Use a fresh output directory per build and seed.

```sh
cpu=7
out=bench-results/$(git rev-parse --short HEAD)-$(date -u +%Y%m%dT%H%M%SZ)
cmake --build build --target risk_alloc -j 4
for mode in speed latency allocations; do
  taskset -c "$cpu" python3 bench/run.py "$out" "$mode" --build build
done
taskset -c "$cpu" build/risk_bench > "$out/batches.csv"
python3 bench/report.py "$out"
```

For hardware counters, run `taskset -c "$cpu" python3 bench/run.py "$out" counters --build build` and regenerate the report. This requires permission for six simultaneous user-space perf events.

<details>
<summary>Single cases and bucket comparison</summary>

Run one case with `taskset -c "$cpu" build/risk_lab pool "$out/cases/burst8" latency 3334`. Select `pool`, `map`, `nested`, `totals` or `scan`. The last argument counts repetitions. For churn, append the manifest’s `skip` value to preload orders.

Use the same driver and compiler for both bucket counts. Only the gate header changes.

```sh
mkdir -p build-before/include/rfq
git show 61a5482:include/rfq/gate.hpp > build-before/include/rfq/gate.hpp
c++ -std=c++20 -O3 -DNDEBUG -Ibuild-before/include -Isrc bench/lab.cpp bench/input.cpp -o build-before/risk_lab
taskset -c "$cpu" python3 bench/run.py "$out" buckets --build build
```

</details>

### Optional peers

Use detached checkouts of the [pinned revisions](PLAN.md#external-engine-comparison) under `third_party/{simulator,tickrail,exchange-core}`. Each comparison uses cases generated above.

<details>
<summary>Peer build and run commands</summary>

```sh
# C++ simulator
cmake -S . -B build-peer -DCMAKE_BUILD_TYPE=Release -DPEER_DIR="$PWD/third_party/simulator"
cmake --build build-peer --target risk_bench -j 4
taskset -c "$cpu" build-peer/risk_bench "$out/cases/burst0.trace" > "$out/simulator.csv"

# Tickrail with Rust 1.90 and Cargo
cargo build --release --locked --target-dir build-rust --manifest-path bench/tickrail/Cargo.toml
taskset -c "$cpu" python3 bench/run.py "$out" peers --build build
python3 bench/report.py "$out"

# exchange-core with JDK 25 and Maven 3.9
cmake --build build --target risk_margin -j 4
taskset -c "$cpu" build/risk_margin "$out/cases/margin.txt" > "$out/margin.csv"
taskset -c "$cpu" bash bench/java.sh "$out"
```

</details>
