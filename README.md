# RFQ Risk Gate

A single-threaded C++20 engine that checks dealer quotes and hedges against instrument and weighted group limits. It reserves buy and sell capacity separately until orders fill or the venue confirms release.

## Build and run

Requires CMake 3.20+, a C++20 compiler and Python 3.10+ for tests.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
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

[Sample run](bench/sample.csv) on a Core Ultra 5 125H, WSL Ubuntu, CPU 0, GCC 15.2, `-O3 -DNDEBUG`. Each cell shows median ns/order across 10 runs of 2,000 batches after warm-up. These are batch averages, not individual latency percentiles.

| Groups | Pool | Map | C++ simulator |
|---:|---:|---:|---:|
| 0 | 8.2 | 26.9 | 89.1 |
| 1 | 9.7 | 30.1 | — |
| 8 | 22.7 | 40.9 | — |
| 17 | 39.9 | 61.2 | — |

To include the optional [C++ simulator](https://github.com/unmesh-varade/cpp-trading-engine-simulator), check out revision `325fc97be33afb5ecf13833a31f228965fbc7b84` separately and configure CMake with `-DPEER_DIR=/path/to/checkout`. Compare only the zero-group rows. The simulator nets pending orders and uses different ID and validation logic. See [PLAN.md](PLAN.md) for the comparison protocol.
