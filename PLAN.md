# RFQ Risk Gate

## Problem

A dealer has outstanding customer quotes and exchange hedges. Can the next order be sent without breaching a product or weighted group limit, even if fills arrive in the worst possible order?

Build a single-writer C++20 risk library, a deterministic replay CLI and a small synthetic dealer. Accepting an order immediately reserves capacity. A rejection identifies the binding constraint and leaves positions and reservations unchanged. Keep pricing research, market connectivity and exchange matching outside v1.

## Standalone trading scenario

Generate requests for quotes (RFQs) using a fixed seed, integer reference prices and customer sides. The dealer buys when a customer sells. Quote one tick either side of the reference, skew one tick away from accumulating inventory, and hedge confirmed inventory toward zero. The gate has final authority on both quotes and hedges. Outcomes are explicitly simulated. This strategy exercises order lifecycles and makes no profitability claim.

Start flat. Products A and B have limits of 10 lots and share a factor with exposure 2.5 × A + 1.5 × B capped at ±10. Run this example.

| Event | Decision | Possible factor exposure |
|---|---|---|
| Quote to buy 3 A | Reserve | [0, 7.5] |
| Submit hedge to sell 2 B | Reserve | [−3, 7.5] |
| Quote to buy 2 B | Reject at 10.5 | [−3, 7.5] |
| Hedge fills | Confirm | [−3, 4.5] |
| Retry the 2 B quote | Reserve | [−3, 7.5] |

## Safety contract

For each linear constraint let x be confirmed exposure. For each outstanding order, d is its signed remaining quantity times the constraint weight. Product weights are 1. Maintain two inclusive bounds.

- Lower = x + Σ min(0, d)
- Upper = x + Σ max(0, d)

Every fill prefix falls between these bounds. Both endpoints are attainable by filling only one sign of contribution. This is exact for independently executable orders and fixed weights, including negative weights. With an initially valid state, fills and confirmed cancellations only shrink the interval.

Check the product then all affected groups before reserving. Allow partial hedge fills and whole RFQ fills. Keep the reservation through a cancellation request. Release the remaining quantity on confirmation, expiry or venue rejection. Reject invalid quantities and order IDs. Ignore duplicate sequence numbers and stop on gaps or impossible fills. Use signed 64-bit integer hundredths and validate input ranges before arithmetic.

## Systems optimization experiments

Generate 300 synthetic instruments and 48 overlapping groups in the repository. Include instruments in 0, 1, 8 and 17 groups. Measure the effect of membership count independently of order size, rejection rate and cache locality.

Start with a competitive C++ baseline using cached bounds, per-product vectors and a reserved `std::unordered_map`. Keep one writer and no locks. Introduce each change separately and keep the simplest version that wins reproducibly.

| Experiment | Change | Evidence to collect |
|---|---|---|
| Cache locality | Map products to dense IDs at load time. Flatten memberships into offsets and contiguous (group ID, weight) pairs. Keep bounds and limits together, names and diagnostics elsewhere. | Compare cycles and L1 data misses per check for 0, 1, 8 and 17 memberships. Repeat with a larger synthetic working set to find where cache capacity matters. |
| Allocation and lookup | Replace map nodes with a preallocated slot pool, free list and fixed-capacity order-ID index. Check handle generations on reuse. Touch memory before timing. | Count allocations after warm-up. Compare p99 fill and cancel latency at 25% and 85% occupancy. Test ID reuse, full capacity and long probe chains. |
| Incremental bounds | Cache both endpoints. A buy reservation raises the upper bound. A buy fill raises the lower bound while the upper stays fixed. A confirmed cancellation lowers the upper bound by the remaining quantity. Mirror for sells and account for weight sign. | Compare instructions per event against recomputing endpoints from confirmed and pending totals. Verify partial fills exactly. |
| Branch prediction | Compare early exit with scanning all affected groups and recording the first breach. Keep constraint order and atomic commit identical. | Sweep 0%, 5% and 50% rejections, placing failures first or last. Measure branch misses and p99 separately for accepts and rejects. |

**If profiling warrants it**, test a zero-group fast path or profile-guided optimization using a separate training trace. Avoid a second production thread, hand-written SIMD or kernel tuning unless a measured bottleneck justifies the added scope.

## External engine comparison

The optional adapters use the revisions below. The [README](README.md#optional-peers) gives the build commands. The core build has no peer dependencies.

| Engine | What the source checks | Comparison |
|---|---|---|
| [Tickrail risk](https://github.com/upendrx/tickrail/blob/d4e4ee7ebf3fbdca9fc9b6bbc3cedbf62974fb83/crates/risk/src/lib.rs#L60-L117) and [order manager](https://github.com/upendrx/tickrail/blob/d4e4ee7ebf3fbdca9fc9b6bbc3cedbf62974fb83/crates/oms/src/lib.rs#L106-L190) · Rust | Separate open buy and sell quantities, confirmed position and outstanding cancellations. Also checks size, price, rate and kill state. | **Primary peer.** Run the two-sided single-product lifecycle through `check_new`, `on_new_sent`, `on_cancel_sent` and `on_exec`. Provide a valid reference price and nonbinding auxiliary limits. Report the extra checks and fill accounting. |
| [C++ Trading Engine Simulator](https://github.com/unmesh-varade/cpp-trading-engine-simulator/blob/325fc97be33afb5ecf13833a31f228965fbc7b84/src/risk_engine.cpp#L9-L42) · C++17 | Adds a signed net reservation to the confirmed position. Checks fields, quantity and notional. | **Same-language baseline.** Time `validate` plus `reserve` on accepted orders in one-sided batches starting flat. Reset outside timing. Use the mixed-side case below as a semantic test only. |
| [exchange-core](https://github.com/exchange-core/exchange-core/blob/cbb3c198a8ec447e90e1a0b5670bfb54cebfddbe/src/main/java/exchange/core2/core/common/SymbolPositionRecord.java#L138-L184) · Java | Futures margin uses the larger buy-side or sell-side exposure including pending size. | **Arithmetic comparison only.** Set both margin factors to 1. On valid preloaded states, compare `calculateRequiredMarginForOrder` with our read-only check. Treat −1 as no extra margin needed, otherwise compare the result with the limit. Warm the JVM and use JMH for this isolated test. |

The shared `mixed` trace starts with the netting trap, then repeats signed ten-event lifecycles. Each round closes flat. It includes a partial hedge fill after a cancel request, a release, a whole quote fill and a late final fill. Both native runners check every decision, exposure endpoint, position and live count against data rebuilt by Python. Tickrail receives precomputed remaining quantities in execution reports. The simulator exposes net reservations indirectly through boundary probes. Java checks the exact margin or −1 on every row before JMH starts.

### Three tests that distinguish the engines

1. **Netting trap.** Start flat with a limit of 10. Submit buy 8, sell 8, buy 4 without fills. Our engine and Tickrail should reject the third order because buy exposure could reach 12. The C++ simulator's signed reservation predicts 4 and should accept. With unit margins, exchange-core should return 12 for the third check. Verify these predictions before timing.
2. **Same input and decision rule.** Use valid orders on one product, with weighted groups disabled. Time one-sided check-and-reserve batches against the C++ simulator and Tickrail. Then compare mixed orders, partial fills, cancel requests, late fills and cancel confirmations against Tickrail. Measure the Java calculation separately. No matching, transport, Python calls or file I/O inside the timed loop.
3. **Cost of overlapping limits.** Replay all 300 products against our baseline and optimized versions. Add a controlled sweep with the same accepted order stream and 0, 1, 8 or 17 nonbinding groups. The difference from zero groups isolates the cost of additional checks. The external components inspected here do not provide this same multi-group operation.

**Fairness rule.** Drive each native runner from the same versioned trace. Before timing, compare each decision and observable state with the oracle. Publish the first divergence and exclude that workload from speed ratios if semantics differ. Report remaining work per implementation, including ID lookup, order bookkeeping and ancillary checks. Never compare a risk call with published whole-exchange throughput.

## Measurement and publication

- **Inputs.** Replay seeded synthetic RFQs with seeded simulated outcomes. Add 300-order bursts and synthetic cancellation churn. Save trace hashes, seeds, event counts, acceptance rates and peak live orders. Consume a decision checksum to prevent dead-code elimination.
- **Repeatability.** Use one Linux host and the same pinned physical core, keep its SMT sibling idle, and record CPU, frequency policy, toolchains, flags and upstream commits. Use optimized native builds and warm up each runtime. Alternate run order over 10 repetitions. Report median and spread. Follow [Google Benchmark’s variance guidance](https://github.com/google/benchmark/blob/main/docs/reducing_variance.md).
- **Separate measurements.** Run throughput without per-event timers. Separately measure p50, p99 and p99.9 service time by operation and p99 per burst. Report timer overhead and require a million samples per p99.9 series. Collect cycles, instructions, branch misses and cache misses per event in separate [perf stat](https://man7.org/linux/man-pages/man1/perf-stat.1.html) passes where counters are available.
- **Latency under load.** For the two lifecycle engines, schedule arrivals at 50%, 80% and 95% of the slower engine's sustainable rate. Measure from scheduled arrival to completion, preserving backlog when the engine stalls. This avoids [coordinated omission](https://github.com/giltene/wrk2#readme). Report backlog and any drops separately.
- **Publish.** Include the demo, CI tests, pinned build instructions, raw CSV and two plots. Show p99 accepted-quote latency versus group count, then p99 response time versus offered load for our engine and Tickrail. Put the simulator batch and Java arithmetic results in separate tables.

## Workload notes

- `burst{0,1,8,17}` uses the same 300 buys of one to three lots. The cache sweep visits 300 or 4,096 products once each in shuffled order with 48 shared groups. The seeded dealer supplies the heterogeneous market.
- Churn replaces a random live hedge every four events, keeping the live count within one of its target. An odd number of buckets avoids confining this stride to a quarter of a power-of-two index. Full sequence IDs identify reused slots.
- At each rejection rate, the first and last cases use identical shuffled requests. Three lots hit the group limit exactly. Four breach it. Each accept is followed by release, so throughput includes releases. Service percentiles separate decisions.
- The Linux runner uses grouped per-thread perf events around the replay loop. Cycles, instructions, branches, branch misses, cache misses and L1 data-load misses exclude kernel time. Scheduling uses fixed deadlines with no drops. Backlog counts arrivals waiting at each completion. Calibration includes per-event clock reads.

## Original build order

| Budget | Deliverable |
|---|---|
| 3 h | Design the synthetic universe and dealer policy, define event schema and generate deterministic demo and benchmark traces. |
| 5 h | Build an independent Python oracle that enumerates fill subsets for up to 10 open orders, then implement the C++ baseline. |
| 4 h | Test exact limits, duplicate reports, stale IDs, cancel races and shared groups under ASan and UBSan. Save failing seeds and event indices. |
| 5–6 h | Add thin native runners for Tickrail and the C++ simulator, plus the isolated exchange-core check. Establish decision parity on each shared workload. |
| 5–7 h | Profile and benchmark the four systems experiments individually. Prioritize cache layout and order storage. |
| 2–3 h | Publish reproducible results, observed regressions, a one-command demo and the two plots. |

**Finish line.** Zero oracle mismatches on agreed semantics, zero steady-state allocations in the optimized core, and a measured account of what each optimization buys. If time runs short, drop optional tuning before cutting correctness tests or external comparisons.
