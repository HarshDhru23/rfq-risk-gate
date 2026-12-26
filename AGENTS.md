# RFQ Risk Gate

## Working in this repository

Read `README.md` for the current CLI and `PLAN.md` for the experiment design. Check the implementation and tests before assuming a planned feature exists. Keep the market, dealer strategy, fixtures and core build self-contained. External engines are optional benchmark dependencies.

Use C++20 for the single-writer gate and Python for independent verification and data analysis. Prefer small changes, descriptive names and short comments for non-obvious invariants. Keep logs and formatting out of the order path. Put user-facing instructions in the README.

## Correctness contract

- `include/rfq/gate.hpp` owns the risk rules. `Gate<>` uses the preallocated `OrderPool`. Keep `Gate<OrderMap>` as the comparable storage baseline. Both use the same exposure math.
- Quantities are signed dealer lots. Limits, weights and exposure use signed 64-bit hundredths. Product weight is 100. Validate ranges before multiplication and addition.
- For each constraint, start both bounds at the confirmed position. Add negative pending contributions to the lower bound and positive ones to the upper. Determine sign **after** multiplying by the weight. Never offset opposite pending orders.
- Check the product first, then groups in configured order. Exact limits pass. A rejected submission consumes its sequence number but leaves all reservations and positions unchanged. Preserve the first failing constraint and projected value.
- Quotes fill in full. Hedges may fill partially. A cancel request keeps the remainder reserved and a late fill is valid. Only a fill or confirmed release removes the corresponding pending quantity.
- New order IDs equal the event sequence. Ignore previously seen positive sequences. A gap, zero sequence or impossible execution halts the stream. Preserve replay output and exit codes in `src/replay.cpp`.
- Keep `src/dealer.cpp` deterministic for a given seed. The Python oracle must stay independent of the incremental C++ algorithm.

## Linux checks

From the repository root, use separate build trees. CMake caches `PEER_DIR`, so explicitly clear it for standalone tests.

```sh
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DPEER_DIR= -DSANITIZE=OFF
cmake --build build-release -j 4
ctest --test-dir build-release --output-on-failure
cmake -S . -B build-san -DCMAKE_BUILD_TYPE=Debug -DPEER_DIR= -DSANITIZE=ON
cmake --build build-san -j 4
ctest --test-dir build-san --output-on-failure
./build-release/replay data/demo.market data/demo.trace --state
```

For code changes run both suites. Add regression cases in `tests/gate.cpp` and extend `tests/oracle.py` when semantics change. On a mismatch report seed, first event and expected versus observed state. The demo must reject event 3 at 1050 against 1000, then accept event 5.

## Performance work

- Benchmark Release builds only. Verify decision and state parity outside timing. Change one variable at a time and report regressions. Keep parsing, setup and teardown outside timed regions.
- `bench/bench.cpp` currently measures accepted buys in batches. Its ns/order values are batch averages. Collect individual timestamps in a separate pass for latency percentiles.
- Label CPU, affinity, OS, compiler, flags, commits and workload. Keep raw local runs in ignored `bench-results/`. Preserve `bench/sample.csv` as the original WSL sample unless deliberately refreshing the published comparison.
- Pin external peers to the revisions in `PLAN.md`. Compare equivalent work only. Keep clones in ignored `third_party/` or outside the repository. Avoid global system tuning or permission changes for profiling.
