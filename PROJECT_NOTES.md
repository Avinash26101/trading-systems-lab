# Portfolio / Interview Notes

## Matching engine design

### Hot path
`submit_* -> validate -> match -> emit trade -> optionally rest`

The engine keeps price levels ordered and uses FIFO queues per price. Matching always consumes the best opposite price first. Within a level, the oldest active order is consumed first.

### Cancellation model
Each resting order stores its iterator inside the per-price FIFO list, so cancellation removes the order directly from the level and erases the ID from the active-order index. A next iteration can move this to intrusive linked lists or fixed-capacity indexed handles to reduce allocator activity further.

### Production improvements
- fixed-capacity order pool
- intrusive per-price FIFO
- custom allocator / NUMA-aware pools
- SPSC/MPSC queues depending on topology
- sequence numbers and replay
- risk gateway
- binary wire protocol
- CPU pinning and isolated cores
- timestamping at ingress/egress
- p99.9/p99.99 latency histogram

## Backtester design

### Event flow
`CSV/synthetic ticks -> Strategy -> SignalOrder -> Execution simulator -> cash/position -> equity metrics`

The example strategy is intentionally simple. The engineering goal is deterministic event processing, execution modelling, and measurable statistics - not claiming a profitable strategy.

### Important caveats
- This is an educational simulator, not a production trading engine.
- Market orders use displayed bid/ask plus configurable adverse slippage.
- Limit-order handling is simplified and should be extended with queue position and partial fills for a stronger portfolio project.
- Sharpe is reported for the sampled observation period; annualize only with a period matching your actual data.

## Strong next step
Connect the two projects:

`Market replay -> strategy -> order gateway -> matching engine -> fills -> portfolio/PnL`

That creates one coherent simulated exchange/trading stack and is an excellent capstone.

## Integrated capstone

The `capstone/` target connects market-data replay, strategy, pre-trade risk, the matching engine, fills, and portfolio accounting. It also adds a binary replay format, fixed-capacity SPSC queue, latency percentile measurement, and an equity curve.

The latency number reported by the capstone is only the local software-pipeline time measured with `steady_clock`. It should never be described as exchange/network latency.
