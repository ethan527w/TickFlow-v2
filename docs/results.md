# TickFlow results

[December 28 board validation](closeout.md) · Three captures matched simulation. Both gap acquisitions produced identical samples with no intervening programming step.

[Reset review](reset-audit.md) · 40,406 BBO comparisons and 5,208 interrupted replays in simulation.

[Nine-frame replay and sequence gap](replay-validation.md) · Nine BBOs with consecutive sequence numbers, five before invalidation with sequence 8 missing.

[Hardware validation on AX7103B](hardware-validation.md) · One Add, 235 cycles from first byte to BBO transfer at 50 MHz.

[Verification](#end-to-end-verification) · [Latency](#latency) · [Hash collisions](#hash-collisions) · [Throughput](#throughput) · [FPGA implementation](#fpga-implementation)

## End-to-end verification

- **40,406/40,406 BBOs** matched the independent C++ model in Verilator 5.050.
- Four seeds covered **40,000 target events** across A/F/E/C/X/D/U, including **9,019 replacements**, plus 406 deletes to empty the book. The filter consumed 9,970 other-stock messages.
- Frames carried 1–12 messages. The source inserted random byte gaps and the consumer applied random and periodic stalls. Order references shared 16 starting slots.

| Seed | Ethernet frames | BBOs checked | Stalled BBO cycles |
| --- | ---: | ---: | ---: |
| `0x5449434B` | 2,043 | 10,123 | 51,242 |
| `42` | 2,028 | 10,076 | 54,747 |
| `0xdecaf1` | 2,042 | 10,080 | 54,140 |
| `20261228` | 2,061 | 10,127 | 52,257 |

- **7/7 validity scenarios passed** in 9,107 cycles. Cases covered a gap before another stock and a late Replace, duplicate sequence, missing first packet, in-flight BBO, stalled BBO, unknown Delete and reset.
- Two additional single-edge reset tests cancelled stalled BBOs with and without a sticky fault. Reusing the bid reference for a sell produced only the new ask.
- On a detected mismatch, `book_valid` fell immediately. The book accepted no further events until reset. A stalled snapshot remained stable and transferred once for discard.
- The [validity test](../tb/tb_tickflow_validity.cpp) caught **5/5 injected RTL faults** in temporary copies. These delayed invalidation by one cycle, cleared the fault too early, admitted updates after failure, withdrew a stalled offer or exposed an in-flight result.

## Malformed input

- **18/18 scenarios passed** in the same `validity` target. Six tested UDP/IP headers and lengths, six tested MoldUDP64 framing, five tested ITCH decoding and one checked harmless traffic after reset.
- A 34-byte Replace with a matching Mold length kept `pkg_lost = 0`. The decoder asserted `decode_error` and `book_valid` fell while a BBO was stalled. The consumer discarded that BBO on handshake. No subsequent update entered the book.
- The two randomized runs and Add benchmark passed again with these checks enabled. The benchmark CSV was byte-for-byte unchanged. These measurements cover RTL cycles only.

```bash
make -C tb random validity
for seed in 42 0xdecaf1 20261228; do tb/obj_top/sim_top random "$seed"; done
```

## Add benchmark

- **129/129 BBOs** matched the independent order book model.
- **RTL simulation** · Verilator 5.050 · One Add per 100-byte frame · Output always ready.
- **Workload** · One isolated Add, then two independent 64-order bursts. Each run starts empty.

### Latency

![Mean latency split by stage for a single Add, distinct slots and a shared slot. Totals are 234, 384.66 and 476.23 cycles.](images/perf-latency.svg)

**Figure 1. Mean latency from first accepted byte to BBO availability.**
The isolated Add took 234 cycles. The 64-Add bursts differed by 91.58 cycles
per Add. Of that increase, 60.08 cycles (65.6%) accrued between the last byte
and book acceptance, and 31.50 cycles (34.4%) accrued inside the book. Frame
reception took 99 cycles in all three runs. Differences use unrounded means.

### Hash collisions

![Book latency stayed at 130 cycles with distinct slots and rose from 130 to 193 cycles with a shared starting slot.](images/perf-book.svg)

**Figure 2. Book acceptance to BBO availability by position in the burst.**
Every Add required one update cycle, 128 scan cycles and one cycle per probe.
Distinct starting slots required 64 probes in total. With all references
starting at slot 7, probe count rose from 1 to 64 (2,080 total). Mean book
latency rose from 130 to 161.5 cycles (32.5 lookup + 1 update + 128 scan).
The final Add took 63 extra cycles.

### Throughput

![Each line marks one BBO transfer. Distinct slots delivered 7.576 BBOs per 1,000 cycles and slot 7 delivered 6.098.](images/perf-throughput.svg)

**Figure 3. BBO transfers aligned at the first handshake.** Each tick marks
one transfer. The 63 intervals between 64 transfers grew by 2,016 cycles in
total, exactly the increase in probe count. The first Add took one probe in
both runs. The mean output rate fell by **19.51%**.

| Starting slots | First to last transfer (cycles) | Mean interval (cycles) | Projected BBO/s at 14 ns |
| --- | ---: | ---: | ---: |
| Distinct | 8,316 | 132 | 541,126 |
| Shared slot 7 | 10,332 | 164 | 435,540 |

The projections use `1e9 / (14 × mean interval in cycles)`. They exclude fill
and drain and assume a continuously ready consumer. No board throughput was measured.

[Measurement details](performance.md) · [Benchmark code](../tb/tb_tickflow_perf.cpp)

## FPGA implementation

Vivado 2023.1 targeted `xc7a100tfgg484-2` with `tickflow_top` as the top module. These are historical runs from December 18, 2026. Each row represents a separate implementation.

| Clock period | Target | Setup WNS | Hold WHS | Failing setup endpoints |
| ---: | ---: | ---: | ---: | ---: |
| 10 ns | 100.00 MHz | −3.094 ns | +0.100 ns | 29,932 / 35,856 |
| 14 ns | 71.43 MHz | +0.158 ns | +0.082 ns | 0 / 35,846 |

### Critical setup path

![The match index drives share selection, comparison, next-state and write-enable logic before reaching the price register's CE pin. The final net runs from SLICE_X14Y97 to SLICE_X62Y19.](images/perf-implementation.svg)

**Figure 4. Worst setup path in the 14 ns implementation.** (a) The 14
combinational levels are grouped by function inferred from the netlist and
[order book RTL](../rtl/orderbook/order_book.sv). (b) Points show the reported
SLICE sites. Letters mark the last site of each group. Straight segments
show connectivity in path order. They do not trace physical routing tracks.
Some cells share a site.

| Data path component | Delay (ns) | Share |
| --- | ---: | ---: |
| Logic, including clock-to-Q | 2.733 | 19.92% |
| Routing | 10.985 | 80.08% |
| Total | 13.718 | 100.00% |

- **Endpoints.** Both runs started at bit 2 of the order book's match index. In the 14 ns run, `match_idx[2]` drove 586 loads. The final net drove 96 loads and took 3.032 ns to reach the clock enable of price bit 17 in slot 37.
- **Timing margin.** The enable arrived at 18.090 ns against a required time of 18.248 ns, leaving 0.158 ns. These timestamps include clock propagation. The 14 ns run establishes a passing target, not a maximum clock frequency.
- **Scope.** All 23,684 routable nets were routed. Internal timing passed, but 12 inputs and 151 outputs lacked delay constraints. The [50 MHz board build](hardware-validation.md) uses a different top and pin constraints.

### Resource use after placement

| Resource | Used | Available | Utilization |
| --- | ---: | ---: | ---: |
| Slice LUTs | 9,915 | 63,400 | 15.64% |
| Flip-flops | 18,132 | 126,800 | 14.30% |
| Block RAM tiles | 0 | 135 | 0% |
| DSPs | 0 | 240 | 0% |

The 14 ns measurements come from the routed timing summary, route status
and placed utilization reports. The [figure generator](../scripts/plot_perf.py)
stores the ordered slice coordinates from the first max-delay path separately
from the simulation CSV.
