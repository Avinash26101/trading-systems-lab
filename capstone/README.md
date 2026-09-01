# Integrated HFT Trading Stack

This capstone connects the two flagship projects into one deterministic simulation:

`binary market-data replay -> strategy -> risk gateway -> order gateway -> matching engine -> fills -> portfolio -> PnL/equity`

## Components

- **Binary market-data replay**: compact fixed-layout records with magic/version/count validation.
- **SPSC ring buffer**: fixed-capacity producer/consumer queue with power-of-two indexing and acquire/release atomics for the single-producer/single-consumer topology.
- **Risk gateway**: max order quantity, absolute-position, and notional limits.
- **Simulated exchange**: routes client executions through the standalone matching engine against refreshed external bid/ask reference liquidity. Resting client limit orders are kept in a small price-time-ordered gateway model until they become marketable.
- **Strategy**: deterministic moving-average mean reversion.
- **Portfolio**: cash, position, fees, realized/unrealized PnL and mark-to-market equity.
- **Latency instrumentation**: end-to-end software pipeline latency with min/p50/p99/p99.9/max/mean statistics.
- **Equity output**: `equity.csv` for charting and analysis.

## Build

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/capstone/capstone_tests
```

For Windows/MSVC, use `cmake --build build --config Release` and run tests with `ctest --test-dir build -C Release --output-on-failure`.

## Run

```bash
./build/capstone/hft_stack_demo 250000 ./artifacts
```

The executable writes:

- `artifacts/market_data.bin`
- `artifacts/equity.csv`

## What makes this interview-ready

### 1. Deterministic sequencing
Every market tick has a monotonically increasing sequence number. The binary format includes a magic value and version so replay failures are detected early.

### 2. Risk before matching
Orders are checked before they reach the exchange. This gives a clear place to discuss kill switches, exposure limits, and hot-path validation.

### 3. Measured latency
The pipeline records actual local CPU time around each event. This is **not** exchange/network latency; it is a software-stack benchmark. Record CPU model, compiler, OS, build flags and dataset size before publishing numbers.

### 4. Reuse of the matching engine
The capstone exercises the standalone price-time-priority order book for reference-liquidity executions while the L1 simulator preserves simple resting-client-limit behavior.

## Production extensions

1. Replace CSV/binary vector loads with memory-mapped sequential replay.
2. Use explicit acquire/release atomics for a real threaded SPSC queue and pin producer/consumer to isolated cores.
3. Add sequence-gap detection and replay recovery.
4. Add multi-level external market depth and queue position modelling.
5. Add order acknowledgements, client sequence numbers and idempotency.
6. Add a risk kill switch triggered by drawdown/position/notional breaches.
7. Add a lock-free MPSC ingress only when topology requires it; don't add locks or threads without measuring them.
8. Add fixed-capacity object pools and preallocated event storage to reduce allocator activity.
9. Add `perf`, hardware counters, flamegraphs and cache-miss measurements.
10. Add property-based tests for order-book invariants and PnL conservation.
