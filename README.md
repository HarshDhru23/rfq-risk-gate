# RFQ Risk Gate

A single-threaded C++20 engine that checks dealer quotes and hedges against instrument and weighted group limits. It reserves buy and sell capacity separately until orders fill or the venue confirms release.

## Build and run

Requires CMake 3.20+, a C++20 compiler and Python 3.10+ for tests.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DPEER_DIR= -DSANITIZE=OFF
cmake --build build -j 4
ctest --test-dir build --output-on-failure
./build/replay data/demo.market data/demo.trace --state
```

The third order would take the group to 10.50 against a limit of 10.00. The gate rejects it. After the sell hedge fills, the same request fits.

## Run the dealer

```sh
./build/dealer build/sample 42
./build/replay build/sample/dealer.market build/sample/dealer.trace > build/decisions.txt
```

The seed controls 100 intervals of synthetic RFQs across 300 instruments and 48 groups. The dealer skews quotes by inventory and hedges up to three lots per product after each batch. All prices and fills are simulated.

Trace rows contain `sequence action order_id product quantity`. New orders use their sequence as ID. Buys are positive, sells negative. Fills use positive quantities. A cancel request keeps capacity reserved until a release. Sequence gaps and impossible fills stop replay.

The market file starts with product and group counts, followed by product limits, group limits and `product group weight` rows. IDs are zero-based. Limits, weights and exposures use hundredths. With `--state`, each decision includes the live order count and lower, confirmed and upper exposure for every product then group.

## Benchmark

```sh
./build/risk_bench > build/results.csv
```

Compare a preallocated order pool with a hash map for 300 accepted buys per batch. CSV values are batch time divided by order count. Setup and teardown are excluded.

[Sample run](bench/sample.csv) on a Core Ultra 5 125H, WSL Ubuntu, CPU 0, GCC 15.2, `-O3 -DNDEBUG`. Each cell shows the median batch average in ns/order across 10 runs of 2,000 batches after warm-up.

| Groups | Pool | Map | C++ simulator |
|---:|---:|---:|---:|
| 0 | 8.2 | 26.9 | 89.1 |
| 1 | 9.7 | 30.1 | — |
| 8 | 22.7 | 40.9 | — |
| 17 | 39.9 | 61.2 | — |

### Native Linux experiments

Choose an allowed CPU with an idle SMT sibling. Use a new output directory per build and seed. The standalone suite uses only C++ and the Python standard library.

```sh
cpu=7
out=bench-results/$(git rev-parse --short HEAD)-$(date -u +%Y%m%dT%H%M%SZ)
cmake --build build --target risk_alloc risk_margin -j 4
for mode in speed latency allocations counters; do
  taskset -c "$cpu" python3 bench/run.py "$out" "$mode" --build build
done
python3 bench/report.py "$out"
```

Each run verifies decisions, live counts and bounds before timing. The driver alternates engines over ten runs. Allocation counting uses a separate binary. The counters pass requires permission for user-space `perf_event_open` and six simultaneous events. It rejects multiplexing. Raw counts cover the measured loops only. `summary.csv` reports per-event counts and the minimum, median and maximum across runs.

For a single case, use `taskset -c "$cpu" build/risk_lab pool "$out/cases/burst8" latency 3334`. Select `pool`, `map`, `nested` (per-product vectors), `totals` (recomputed bounds) or `scan` (all groups). The last argument counts trace repetitions. Append the manifest’s `skip` for churn to preload 25% or 85% occupancy. The latency pass includes clock overhead and omits p99.9 below one million observations.

Compare bucket counts with the same driver and compiler on each side. Only the gate header changes.

```sh
mkdir -p build-before/include/rfq
git show 61a5482:include/rfq/gate.hpp > build-before/include/rfq/gate.hpp
c++ -std=c++20 -O3 -DNDEBUG -Ibuild-before/include -Isrc bench/lab.cpp bench/input.cpp -o build-before/risk_lab
taskset -c "$cpu" python3 bench/run.py "$out" buckets --build build
```

### Optional peers

Use detached checkouts of the [pinned revisions](PLAN.md#external-engine-comparison) under `third_party/{simulator,tickrail,exchange-core}`. Run each block independently after generating the cases above.

```sh
cmake -S . -B build-peer -DCMAKE_BUILD_TYPE=Release -DPEER_DIR="$PWD/third_party/simulator"
cmake --build build-peer --target risk_bench -j 4
taskset -c "$cpu" build-peer/risk_bench "$out/cases/burst0.trace" > "$out/simulator.csv"

# Rust 1.90 and Cargo
cargo build --release --locked --target-dir build-rust --manifest-path bench/tickrail/Cargo.toml
taskset -c "$cpu" python3 bench/run.py "$out" peers --build build
python3 bench/report.py "$out"

# JDK 25 and Maven 3.9
taskset -c "$cpu" build/risk_margin "$out/cases/margin.txt" > "$out/margin.csv"
taskset -c "$cpu" bash bench/java.sh "$out"
```

Only the zero-group buy batches match the simulator’s netting rules. Tickrail also checks price, size, rate and kill state and accounts for cash and fees. Its load comparison schedules 200,000 events at 50%, 80% and 95% of the slower runner’s median instrumented capacity. The Java comparison isolates read-only arithmetic on 4,096 valid states with unit margins. See [PLAN.md](PLAN.md) for the workloads and limitations.
