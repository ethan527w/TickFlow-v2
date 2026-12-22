# Add order latency and throughput

[View the short results summary and charts](results.md).

Run `make -C tb perf` from the repository root. The [benchmark](../tb/tb_tickflow_perf.cpp)
simulates `tickflow_top` and writes one row per BBO to `tb/obj_perf/perf.csv`.
The CSV is a build artifact and `make -C tb clean` removes it.
Run `python3 scripts/plot_perf.py` (Python 3.9 or later, standard library only).
Figures 1–3 use that CSV. Figure 4 uses the ordered cell locations from the
[14 ns Vivado implementation](results.md#critical-setup-path) and stays fixed
when the RTL simulation is rerun.

## Experiment

The baseline uses Verilator 5.050 on Ubuntu with RTL from `de701f3`.
The simulation measures cycles. Only the projected BBO/s figures use a
clock period, taken from the separate 14 ns implementation run.
Each run starts from reset with an empty 128-slot book. The source continuously
offers one byte per cycle and holds it when stalled. The sink is always ready.
Each 100-byte frame contains one Add for 100 shares at price 10000 on the buy
side, UDP port 12345, stock locate 1. MoldUDP64 sequences start at 1. Only
the reference distribution changes between the two 64-frame runs.

- **Single** uses reference 7.
- **Distinct** draws 64 different references from 1 through 127 without
  replacement using the low seven bits of MT19937 with seed `0x5449434b`.
- **Slot 7** uses `7 + 128*i` for `i = 0..63`. All references are unique
  and have the same seven low bits. This stress case models a growing
  probe chain. Live traffic may have a different distribution.

The [map-based model](../tb/order_book_model.hpp) computes expected quotes
from the input events. The benchmark checks every transferred BBO, book
acceptance order, status, per-event probe and scan counts, and Add latency.
A 512-cycle drain checks for extra output. Internal timing observations use
Verilator's `--public-flat-rw` and depend on the book instance name and FSM
encoding. The regular top-level tests still use only external ports.

## Measurements

All 129 BBOs matched the reference model. Latencies below are arithmetic
means over all events in each run, including the first one.

| Measurement | Single | Distinct | Slot 7 |
| --- | ---: | ---: | ---: |
| Total lookup cycles | 1 | 64 | 2080 |
| Scan cycles per Add | 128 | 128 | 128 |
| First byte to BBO valid | 234 | 384.656 | 476.234 |
| Last byte to BBO valid | 135 | 285.656 | 377.234 |
| Last byte to book acceptance | 5 | 155.656 | 215.734 |
| Book acceptance to BBO valid | 130 | 130 | 161.500 |
| Total stalled input cycles | 0 | 1858 | 3688 |
| Mean cycles between BBO transfers | — | 132 | 164 |
| BBOs per 1000 cycles in the output window | — | 7.576 | 6.098 |

### Reading the timestamps

`first_byte`, `last_byte`, `book_accept` and `bbo_fire` identify rising
edges with a valid/ready transfer. `bbo_valid` records the edge immediately
after which the registered result becomes visible. Subtract edge indices
without adding one. With the sink ready, transfer occurs one edge after
availability. The following edges were measured for the single Add.

| First byte | Last byte | Book acceptance | BBO visible | BBO transfer |
| ---: | ---: | ---: | ---: | ---: |
| 5 | 104 | 109 | 239 | 240 |

The 234 cycles from first byte to availability comprise 99 cycles between
the first and last byte, 5 more to book acceptance, then 130 in the book.
A delay before the first byte is accepted is outside that frame's latency.
Input stalls count all cycles with input valid and ready low. In a burst,
the last-byte-to-book interval includes pipeline transit and waiting behind
earlier orders.

### Why the collision penalty differs by metric

For an Add with P probes, the current book spends P cycles in LOOKUP, one
in UPDATE and 128 in BBO_SCAN. The average P rises from 1 to 32.5. This
adds 31.5 cycles to book service (+24.23%). Mean first-byte latency rises
by 91.578 cycles because the interval from last byte to book acceptance
also grows by 60.078 cycles.

Output rate is `(N - 1) / (last_fire - first_fire)`. Each burst provides
63 intervals. For a continuously supplied book, each interval includes
the next order's service plus one cycle to transfer the BBO and another
to accept the next order. The collision run's intervals therefore cover
probe counts 2 through 64, averaging 33. Its mean interval is 164 cycles,
compared with 132 for distinct slots. The measured output rate ratio is
`132 / 164 = 80.49%`. This window excludes fill and drain. It describes
these finite bursts only.
