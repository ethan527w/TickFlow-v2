# Nine-frame replay and sequence gaps

**AX7103B · 22 December 2026 · 50 MHz**

[Two-page report](replay-validation.pdf) · [Experiment setup](replay.md) · [Capture archive](data/ax7103b/2026-12-22-replay/)

The FPGA delivered **nine BBO snapshots** in the normal run and **five** when
the feed skipped sequence 8. The first sequence alarm and the loss of book
validity occurred at the same sample. No quote transferred from that point
through the end of the capture. Both runs matched simulation on control
signals and valid data for all 3,968 samples from trigger to capture end.

## Normal order lifecycle

![Per-frame input transfers, backpressure and BBO samples. The final three frames stalled for 47, 32 and 49 cycles.](images/replay-timeline.svg)

**Figure 1. Measured input and output timing.** Dots mark BBO handshakes.
The ask appeared after the second Add and stayed at 200 shares at raw price
10,100. Execute and Cancel reduced the best bid from 50 shares to 30 and
then 20. Replace moved it to 80 at 10,080. Deleting the replacement
restored the original 100 at 10,000.

| Observation | Normal | Gap |
| --- | ---: | ---: |
| MoldUDP64 sequence numbers | 1–9 | 1–7, 9, 10 |
| Accepted frames / bytes | 9 / 864 | 9 / 864 |
| Input stall cycles | 128 | 79 |
| First BBO sample | 363 | 363 |
| Last BBO sample | 1,421 | 891 |
| BBO transfers | 9 | 5 |
| Sequence mismatch pulses | 0 | 2 |
| Framing / decode errors | 0 / 0 | 0 / 0 |
| Final book validity | Valid | Invalid |

The first transfer took **235 cycles** from sample 128 (4.70 µs at the
configured 50 MHz), matching the [single-Add run](hardware-validation.md).
In the normal run, seven output intervals lasted 132 cycles. The interval
ending at Replace lasted 134. Input finished at sample 1127, while the last
quote transferred 294 cycles later. The `sent` flag tracks input completion.

The groups differed by 49 stall cycles. In the normal run, frame 9 waited
from sample 979 through 1027 before its first byte was accepted. The gap run
accepted it at 979 with the book already invalid. The reduced stall count
reflects the loss of book updates and cannot establish a higher processing rate.

## Sequence gap

![At sample 953 the gap run detects sequence 9 and invalidates the book. Only the normal trace transfers Replace at sample 1025.](images/replay-gap.svg)

**Figure 2. Captures aligned on the first accepted byte.** The upper traces
compare transfers. The remaining signals come from the gap run. Both runs
transferred Cancel at 891. The framer still expected 8 when it received 9
and 10, producing two `pkg_lost` pulses at **953** and **1054** for one gap.

- The first alarm preceded the normal Replace transfer by **72 cycles**
  (1.44 µs). Even though frames 6 and 7 had finished at 713 and 844,
  neither quote had transferred when the fault occurred.
- The raw bid showed 80 shares at 10,080 from sample 908. It remained visible
  after the alarm, with `bid_valid` high. Discard cached quotes when
  `book_valid` falls. Consume a BBO only on `bbo_valid && m_tready && book_valid`.
- Book validity stayed low and no BBO transferred for all **3,143 samples**
  from 953 through 4095 inclusive. Recovery and repeated faults remain
  outside the scope of this test.

## Implementation review

Both Vivado 2023.1 projects targeted `tickflow_board_top` on
`xc7a100tfgg484-2`. Both reported the same timing and utilization below.
All 27,610 routable nets were routed in each project.

| Post-route timing | Worst slack | Failing endpoints |
| --- | ---: | ---: |
| Setup | +1.647 ns | 0 / 44,039 |
| Hold | +0.033 ns | 0 / 44,023 |
| Pulse width | +1.100 ns | 0 / 21,954 |

The worst setup path ran from `match_idx_reg[2]/C` to
`order_table_reg[55][order_ref][28]/CE`. Routing contributed 14.073 ns
(78.1%) of the 18.016 ns path. Logic contributed 3.943 ns.

| Placed resource | Used | Available | Utilization |
| --- | ---: | ---: | ---: |
| Slice LUTs | 11,699 | 63,400 | 18.45% |
| Flip-flops | 21,332 | 126,800 | 16.82% |
| Block RAM tiles | 19 | 135 | 14.07% |
| DSPs | 0 | 240 | 0% |

**Reset review remains open.** Vivado inferred Block RAM for the 1,024 × 8
replay byte ROM. Each routed DRC report lists 25 warnings, including 20
`REQP-1840` entries on that RAM. The rule hit its reporting limit.
Asynchronous reset can change its input controls outside the default timing
analysis. Each project also reports 15 methodology warnings, including
`LUTAR-1#5` on the reset combining LUT, and one input without a delay.
Review the RAM controls and reset synchronization before testing resets
during traffic. The two captures contain no such reset.

## Evidence and reproducibility

| Run | Native archive | Raw samples | Event table | Vivado excerpts |
| --- | --- | --- | --- | --- |
| Normal | [ILA](data/ax7103b/2026-12-22-replay/normal/normal.ila) | [CSV](data/ax7103b/2026-12-22-replay/normal/normal.csv) | [9 frames](data/ax7103b/2026-12-22-replay/normal/events.csv) | [Normal reports](data/ax7103b/2026-12-22-replay/normal/implementation.txt) |
| Gap | [ILA](data/ax7103b/2026-12-22-replay/gap/gap.ila) | [CSV](data/ax7103b/2026-12-22-replay/gap/gap.csv) | [9 frames](data/ax7103b/2026-12-22-replay/gap/events.csv) | [Gap reports](data/ax7103b/2026-12-22-replay/gap/implementation.txt) |

Each run used one 4,096-sample ILA window. The on-chip source sent the same
nine ITCH messages, one per Ethernet frame, to an initially empty book.
Only the final two sequence numbers changed. The sink stayed ready.
This measures the replay-to-BBO path. The PHY, MAC, host, sustained
throughput and timing variation across repeated runs remain unmeasured.

Run from the repository root. The C++ test compares the ROM against a
separate frame builder and checks quotes against the reference book.
The [capture checker](../scripts/check_replay.py) then compares hardware with
simulation. The [figure generator](../scripts/plot_replay.py) reads measured
samples, verifies each archive against its CSV and VCD, and rebuilds both
figures and event tables. Blank BBO fields indicate no transfer for that
frame. Use the sample index and 20 ns period for elapsed time.

```bash
make -C tb replay
for profile in normal gap; do
    python3 -B scripts/check_replay.py "$profile" \
        "docs/data/ax7103b/2026-12-22-replay/$profile/$profile.ila"
done
python3 -B scripts/plot_replay.py
```
