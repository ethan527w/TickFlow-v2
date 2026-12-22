# TickFlow hardware validation

**AX7103B · 21 December 2026 · Single ITCH Add**

[Print report (PDF)](hardware-validation.pdf) · [Capture files](data/ax7103b/2026-12-21-single-add/) · [Bench procedure](board.md)

The FPGA accepted the first byte at sample **128** and transferred one
best bid and offer (BBO) snapshot at **363**. The **235-cycle** interval
equals **4.70 µs** at the configured 50 MHz clock. RTL simulation produced
the same interval and the same bid of 100 shares at raw price 10,000.
This is one observation with an empty book and an always-ready consumer.

## Measured waveform

![ILA waveform from samples 100 to 390. Input bytes span 128 to 227. Bid fields change at 243 and BBO transfers at 363.](images/hardware-waveform.svg)

**Figure 1. Selected probes from the 1,024-sample capture.** The source
delivered 100 consecutive bytes in 99 inter-edge intervals. The last byte
preceded the BBO transfer by 136 cycles (2.72 µs). The bid fields changed
120 cycles before that transfer. Downstream logic must wait for
`bbo_valid && m_tready && book_valid` before using the quote.

| Event | RTL cycle | ILA sample | RTL offset | ILA offset |
| --- | ---: | ---: | ---: | ---: |
| First byte accepted | 5 | 128 | 0 | 0 |
| Last byte accepted | 104 | 227 | 99 | 99 |
| BBO transferred | 240 | 363 | 235 | 235 |

Offsets use the first input handshake in each run. In the
[RTL benchmark](data/ax7103b/2026-12-21-single-add/simulation.csv),
`bbo_valid` becomes visible after edge 239 (+234). The receiving register
samples it at edge 240 (+235). Comparing like handshake edges gives a
difference of **zero cycles**. The ILA measured clock intervals. All times in
microseconds use the nominal 20 ns period.

### Test conditions and checks

- **Setup.** Vivado 2023.1, Artix-7 `xc7a100tfgg484-2`, [board top](../rtl/top/tickflow_board_top.sv).
  A 200 MHz differential input drives a 50 MHz shared core and ILA clock.
  The ILA triggered on `first_fire` with zero input pipeline stages.
- **Stimulus.** The [ROM](../rtl/board/packet_generator.sv) replayed one Ethernet
  frame carrying UDP port 12345, MoldUDP64 sequence 1, stock locate 1,
  order reference 7 and side B. All 100 accepted bytes matched the fixture.
- **Output.** At sample 363, `bid_valid = 1`, `bid_price = 0x2710`,
  `bid_share = 0x64` and `ask_valid = 0`. Across the full capture, `book_valid`
  and `rx_ready` stayed high. No loss, framing or decode flag asserted.
- **Scope.** The stimulus bypassed the PHY and MAC. This run establishes
  neither wire-to-quote latency nor sustained throughput. Mixed orders,
  stalls and sequence gaps still need board tests.

## Board implementation

![Delay per stage and slice locations of the worst 50 MHz setup path. The last net takes 3.410 ns.](images/hardware-path.svg)

**Figure 2. Worst setup path in the instrumented board build.** Each bar
pairs the cell delay with its outgoing net. Stage 0 includes clock-to-Q.
The map connects slice sites in path order. Shared sites overlap, and the
lines show connectivity only. The final net drives 96 loads and takes
3.410 ns from `X15Y152` to `X81Y83` on this path.

The path runs from `match_idx_reg[0]_rep__5/C` to
`order_table_reg[9][price][13]/CE` in the order book. Routing accounts
for **13.639 ns (78.4%)** of the 17.397 ns data path. Logic accounts for
3.758 ns across the launch register and 18 combinational levels. Static
timing includes clock effects and setup requirements in the slack calculation.

| Routed timing | Worst slack | Total negative slack | Failing endpoints |
| --- | ---: | ---: | ---: |
| Setup | +2.183 ns | 0 ns | 0 / 43,466 |
| Hold | +0.048 ns | 0 ns | 0 / 43,450 |
| Pulse width | +1.100 ns | 0 ns | 0 / 21,857 |

All 27,525 routable nets were routed. The table gives design-wide minima.
The 50 MHz clock group had +0.057 ns hold slack. These figures apply to
the instrumented build, separate from the [14 ns core run](results.md#fpga-implementation).

| Placed resource | Used | Available | Utilization |
| --- | ---: | ---: | ---: |
| Slice LUTs | 11,692 | 63,400 | 18.44% |
| Flip-flops | 21,264 | 126,800 | 16.77% |
| Block RAM tiles | 5 | 135 | 3.70% |
| DSPs | 0 | 240 | 0% |

**Open review.** [Vivado report excerpts](data/ax7103b/2026-12-21-single-add/implementation.txt)
show one input without an input delay, four DRC warnings and 15 methodology
warnings. In particular, `LUTAR-1#5` flags the LUT combining reset and clock
lock before the synchronizer. A glitch could assert reset. Review that path
and the asynchronous input constraint before repeated reset and lock-loss
tests. The captured window contained no reset assertion.

## Reproduce the analysis

- [Native ILA](data/ax7103b/2026-12-21-single-add/single-add.ila) · [CSV](data/ax7103b/2026-12-21-single-add/single-add.csv) · [VCD](data/ax7103b/2026-12-21-single-add/single-add.vcd) · [SHA-256](data/ax7103b/2026-12-21-single-add/SHA256SUMS)
- The archived VCD advances by one timestamp per sample despite its 1 ps
  header. Use the CSV sample index and 20 ns clock period for elapsed time.
- Run from the repository root. The first command verifies the archive,
  checks the trace against the saved simulation row and regenerates both
  SVGs using Python 3.9+ and the standard library. The remaining commands
  rerun the [board test](../tb/tb_board.cpp) and compare the fresh benchmark.

```bash
python3 -B scripts/plot_hardware.py
make -C tb board perf
head -n 2 tb/obj_perf/perf.csv | diff - docs/data/ax7103b/2026-12-21-single-add/simulation.csv
```

Figure colors follow [Seaborn's colorblind palette](https://github.com/mwaskom/seaborn/blob/master/seaborn/palettes.py).
