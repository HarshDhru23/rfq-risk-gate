# Risk model and benchmark design

## Safety contract

For confirmed exposure `x` and each order’s signed remaining lots times its constraint weight `d`, the attainable bounds are

```text
lower = x + Σ min(0, d)
upper = x + Σ max(0, d)
```

Every fill prefix stays inside this interval. With fixed weights and independent execution, filling only one sign of contribution attains each endpoint. Multiplying before choosing the sign handles negative weights. The product weight is 100 in signed 64-bit hundredths.

The demo caps `2.5 × A + 1.5 × B` at ±10. Both products have a 10-lot limit.

| Event | Decision | Group exposure after event |
|---|---|---|
| Buy 3 A | Reserve | [0, 7.5] |
| Hedge by selling 2 B | Reserve | [−3, 7.5] |
| Buy 2 B | Reject at 10.5 | [−3, 7.5] |
| Sell hedge fills | Confirm | [−3, 4.5] |
| Retry buying 2 B | Reserve | [−3, 7.5] |

A rejection consumes its sequence number. A fill transfers the executed quantity from pending to confirmed exposure. Cancellation requests allow late fills. Only a confirmed release removes the unfilled remainder without changing the position.

The [Python oracle](tests/oracle.py) enumerates fill subsets for up to ten live orders across 12 seeds of 500 events. Before timing, the [benchmark verifier](bench/input.cpp) compares decisions, live counts and every bound across stores. The shared peer traces also have [independently rebuilt reference states](bench/generate.py).

## Native Linux benchmark

[Run instructions](README.md#native-linux-experiments) · [Per-run data](bench/linux/measurements.csv) · [Measured revision](https://github.com/HarshDhru23/rfq-risk-gate/commit/8bbad00805bdd824b9649850e7335fd2fa4b1182)

Seed 42, Core Ultra 5 125H, performance CPU 7, Zorin OS 18.1, Linux 7.0.0-42, GCC 13.3 with `-O3 -DNDEBUG`. The host used the powersave governor and the SMT sibling remained available to the OS. Timing results are medians of ten warmed runs. Native comparisons alternate engine order. Setup, validation of results and teardown sit outside the measured loop.

| Groups | Pool ns/order | Map ns/order | Pool p99 ns | Pool p99.9 ns | Pool cycles/order |
|---:|---:|---:|---:|---:|---:|
| 0 | 6.21 | 19.18 | 37 | 62.5 | 33.89 |
| 1 | 8.52 | 20.73 | 34.5 | 72.5 | 37.25 |
| 8 | 19.32 | 29.68 | 46.5 | 107 | 73.19 |
| 17 | 32.34 | 41.70 | 65 | 166 | 126.58 |

The batch test averages 2,000 bursts of 300 accepted buys per run. A separate pass times 1,000,200 individual quotes per series, including 14 ns median clock overhead. The driver omits p99.9 below one million observations. Hardware counters run separately and reject multiplexing. Divide the CSV counter totals by the sample count for per-order values.

![Accepted quote p99 by group count](bench/linux/quotes.svg)

### What the experiments showed

- **Storage.** The preallocated pool and reserved map use identical risk rules. At 85% occupancy the allocation probe counted zero scalar allocations for the pool and 4,096 for the map over 16,384 events.
- **ID lookup.** Churn replaces a random hedge every four events. With 4,096 buckets this stride reaches only a quarter of them. Using 4,097 buckets reduced cancel p99 from 61 to 47 ns at 85% occupancy. In the same paired test dealer time rose from 14.18 to 14.32 ns/event, with overlapping ranges.
- **Layout.** Flat memberships took 38.77 ns/order versus 50.79 for per-product vectors at 4,096 products and 17 groups. With 300 products and zero groups, vectors were faster at 6.84 versus 7.56 ns/order.
- **Bounds.** Cached endpoints and recomputing from pending totals were close on dealer replay at 14.16 and 14.04 ns/event respectively.
- **Rejections.** The sweep varies rejection rates from 0% to 5% and 50%, with the failing group first or last. At 50% failing first, early exit took 20.49 ns/event versus 31.09 for a full scan. Each accepted order is followed by a release.

## External engine comparison

The [optional adapters](README.md#optional-peers) use one product and no weighted groups. Each comparison runs its own gate baseline. The simulator and Tickrail drivers use different capacities and checksum work.

| Peer and pinned source | Measured work |
|---|---|
| [Tickrail](https://github.com/upendrx/tickrail/tree/d4e4ee7ebf3fbdca9fc9b6bbc3cedbf62974fb83) · Rust 1.90 | Risk checks and order management. Tickrail also checks price, size, rate and kill state and accounts for cash and fees. The gate enforces sequence and whole-quote rules. |
| [C++ Trading Engine Simulator](https://github.com/unmesh-varade/cpp-trading-engine-simulator/tree/325fc97be33afb5ecf13833a31f228965fbc7b84) | Validate and reserve 300 accepted buys from flat. The simulator uses client and symbol strings, checks notional and nets pending orders. |
| [exchange-core](https://github.com/exchange-core/exchange-core/tree/cbb3c198a8ec447e90e1a0b5670bfb54cebfddbe) · Corretto 25 | Read-only arithmetic on 4,096 preloaded states with unit margins. JMH 1.37 ran five warm-up and ten measured one-second iterations. |

With a limit of 10, pending buys of 8 and sells of 8, the gate and Tickrail reject another buy of 4. The simulator accepts at net exposure 4, so only one-sided buys are comparable. Java returns a required margin of 12. A return of −1 means no additional margin is needed.

### Scheduled arrivals

The Tickrail comparison replays 200,000 events in ten-event cycles, including partial fills, cancel requests, late fills and releases. Each cycle has at most two live orders and ends flat. Both runners matched the Python reference.

![Response time from scheduled arrival at matched offered rates](bench/linux/load.svg)

Both runners receive the same rates, 14.04, 22.47 and 26.68 million events/s. These equal 50%, 80% and 95% of the slower runner’s capacity with completion timestamps enabled. Timing starts at scheduled arrival, so backlog counts toward response time. Neither runner dropped events. At the highest load, p99 varied from 0.13 to 1.77 µs for the gate and 2.60 to 328.43 µs for Tickrail. At the highest rate the gate ran at about 70% of its measured capacity and Tickrail at 95%.
