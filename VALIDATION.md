# Validation Report - v4

Date: 2026-09-01

## Local Release Build

Environment:

- Windows/MSVC using Visual Studio 18 2026
- MSVC 19.50.35722.0
- CMake 4.3.2

Commands:

```powershell
cmake -S . -B build
cmake --build build --config Release -j
ctest --test-dir build -C Release --output-on-failure
```

Result: Release configure, build, and tests completed successfully.

CTest result:

- `matching_tests`: PASS
- `backtest_tests`: PASS
- `capstone_tests`: PASS

Total: **3/3 passed**.

## End-to-End Smoke Runs

Commands:

```powershell
.\build\matching_engine\Release\matching_demo.exe
.\build\backtester\Release\backtest_demo.exe
.\build\matching_engine\Release\matching_benchmark.exe
.\build\capstone\Release\hft_stack_demo.exe 250000 .\artifacts_live
```

Result: all executables completed successfully. The integrated stack generated:

- `artifacts_live/market_data.bin`
- `artifacts_live/equity.csv`

## Matching Engine Checks

Coverage includes:

- price-time priority across price levels
- FIFO at identical prices
- partial execution
- cancellation and best-price cleanup
- clear-and-reuse behavior
- duplicate/invalid order rejection
- randomized invariant checks over thousands of order/cancel operations
- active-order count vs public-book order count
- crossed-book invariant after each randomized step

## Backtester Checks

Coverage includes:

- partial market fills limited by displayed quantity
- subsequent position-aware orders
- repeatable `run()` behavior
- input validation for crossed/invalid markets and quantities

The mean-reversion strategy uses actual current position rather than a boolean assumption about whether a previous order filled. Sharpe is reported for the sampled observation period, not annualized by default.

## Capstone Checks

Coverage includes:

- SPSC queue full/empty behavior
- binary market-data round trip
- binary corruption detection
- risk quantity / notional / projected-position limits
- Level-1 market-order liquidity consumption through the matching engine
- external maker-ID normalization for portfolio fills
- locked reference market handling without external self-matching
- resting client limit orders
- later reference-price-triggered limit fills
- cancellation
- partial-fill compatibility with position-aware strategy logic
- end-to-end trading-stack execution
- sequence gap/out-of-order accounting
- latency collection

## Sanitizers

The repository keeps a GCC/Clang AddressSanitizer/UndefinedBehaviorSanitizer recipe in `README.md`. That sanitizer pass was not rerun during this Windows/MSVC validation.

## Deliberate Model Boundaries

The system is correct within its stated deterministic simulation model. It is not a production exchange or real-money execution system.

Not modeled as production infrastructure:

- exchange-specific wire protocols
- kernel-bypass networking / DPDK
- NIC hardware timestamping
- PTP clock synchronization
- FPGA acceleration
- real packet-loss recovery protocols
- persistence/recovery after process failure
- venue-specific matching/auction rules
- true network latency

Those omissions are intentional and documented rather than hidden.
