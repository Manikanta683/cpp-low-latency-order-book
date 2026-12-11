# C++ Low-Latency Limit Order Book

A limit order book with price-time priority, written in pure C++17 with no
external dependencies. Built to learn how a matching engine actually works
— and to be able to talk about it precisely in quant interviews.

## What it does

- **Price-time priority matching**: bids high-to-low, asks low-to-high,
  FIFO within each price level. Trades execute at the resting order's price.
- **Order types**: Limit, Market, IOC (immediate-or-cancel), FOK
  (fill-or-kill, with a pre-check that rejects without touching the book
  when the quantity is not available at acceptable prices).
- **Add / cancel / modify**: cancel is O(1) via an id -> order handle map.
  A price change or quantity increase loses time priority (re-queued);
  a quantity decrease keeps its place in the queue.
- **Trade tape**: every execution is recorded with buy/sell ids, price,
  quantity and sequence number.
- **Latency benchmark**: per-operation nanosecond timing over 1,000,000
  mixed operations (see below — real measured numbers).
- **Market-making simulation**: a simple quoting market maker on top of
  the book, on synthetic data (see below — it loses money).

## Build and test

```bash
make            # builds demo, tests, benchmark, market maker
make test       # runs the test suite
make bench      # runs the latency benchmark
make sim        # runs the market-making simulation
make demo       # small usage demo
```

Requires only a C++17 compiler (`g++` 11+ works). No libraries to install,
no package downloads. Tests use a minimal built-in harness — no GoogleTest.

## Tests

26 tests, 120 checks, all passing (`make test`).

Covered: full and partial fills, incoming remainder resting, price
priority, time priority, market orders sweeping multiple levels, empty-book
market orders, IOC partial/no-liquidity, FOK fill/reject/price-limit,
cancel (including after partial fill), modify price/qty-up (loses priority)
and qty-down (keeps priority), invalid input and duplicate ids, depth and
volume queries, trade-tape ordering, sell-side symmetry, and a 10,000-order
consistency stress test.

## Measured performance

Measured on this machine (4-core x86_64 VM, `g++` 13.3, `-O2`, no
`-march=native`) over 1,000,000 mixed operations: 70% limit adds, 15%
cancels, 15% market orders, prices clustered near the mid, 732,882 trades
executed. Each operation timed individually with `steady_clock`.

| operation    | p50 | p99 | mean (range over 3 runs) |
|--------------|-----|-----|--------------------------|
| limit add    | ~250–261 ns | ~4.2–4.6 µs | ~466–711 ns |
| cancel       | ~200–260 ns | ~1.1–1.3 µs | ~338–429 ns |
| market order | ~230–241 ns | ~4.7–4.8 µs | ~637–969 ns |

Throughput: **~1.1–1.6M ops/sec** (~640–880 ns/op amortised).

Notes, stated plainly:

- p50 is the representative number for a single operation. The mean is
  higher because it includes allocation and map-node costs; the p99 tail
  is the cost of touching many price levels and cold cache lines.
- Max latencies (tens of ms) are OS scheduling jitter on a shared VM, not
  engine cost — that is why p50/p99 are reported instead of max.
- This is a clean `std::map` + `std::list` design, not a tuned HFT book:
  no lock-free structures, no cache-line optimisation, no intrusive
  allocator, single-threaded. Hundreds of nanoseconds is the honest
  result for this design. A production low-latency book (array of price
  levels, pool allocator, no `std::map`) would be faster, and that is
  named as future work rather than claimed here.

## Market-making simulation

`make sim` runs a market maker quoting both sides of a synthetic
random-walk mid-price (50,000 steps, 2-tick half-spread, 10 units a side,
inventory skew), against toy noise flow plus 10% informed flow that trades
just before the price moves against the maker.

Result (fixed seed, reproducible):

- Maker fills: 19,919 trades, 109,538 units
- Final inventory: −504 units
- **PnL: −47,030 ticks (−0.94 ticks/step)**

The market maker **loses money** in this simulation: the spread it earns
from uninformed flow does not cover what informed flow takes from it.
That is the honest outcome of these toy parameters. The simulation is a
demo of the mechanics (quoting, cancelling, inventory, marking to mid),
not a strategy, and the loss is reported rather than tuned away. Change
the informed fraction or the spread and the number changes — which is
itself the point: the PnL is an artefact of the model, not an edge.

## Design notes

- Prices are integer ticks (e.g. cents). No floating point in the book,
  so price comparisons are exact.
- Each price level is a `std::list` (FIFO). A hash map from order id to
  (side, price, list iterator) gives O(1) cancel/modify; list iterators
  stay valid when other elements are inserted or erased.
- The book is single-threaded. There is no self-trade prevention, no
  persistence, no networking, and no order-book snapshot/recovery. Those
  are out of scope and listed as limitations, not silently missing.

## Limitations / future work

- `std::map` price levels: replace with a fixed tick-grid array for
  O(1) level access.
- Pool-allocated intrusive order nodes instead of `std::list` nodes.
- Self-trade prevention modes.
- Multi-threaded order intake (lock-free ring buffer) — currently the
  engine itself is single-threaded.
- Snapshot / recovery and persistent trade tape.
