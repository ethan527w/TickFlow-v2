# TickFlow v2 · Reset and replay validation

**Passed on AX7103B · 28 December 2026 · 50 MHz**

[One-page report](reset-validation.pdf) · [Measured events](data/ax7103b/2026-12-28-reset/events.csv) · [Implementation review](reset-audit.md) · [Vivado session](data/ax7103b/2026-12-28-reset/captures/session.txt)

The FPGA produced nine best bid and offer (BBO) snapshots on a continuous
sequence. With sequence 8 missing, it produced five and invalidated the
book at sample 953. After a restart with the same image loaded, the book
started valid again and produced the same five quotes. Both gap runs
matched across **all 4,096 samples**, including the pre-trigger interval.

## Board measurements

![ILA samples for normal, gap and a second gap replay after reset](images/reset-replay.svg)

**Figure 1.** Each row is a separate acquisition. The trigger marks the
first accepted byte at sample 128. The axis omits part of the idle tail.
All three windows were checked through sample 4,095.

| Native ILA | Trigger time | Frames / bytes | RX stalls | BBOs | First / last BBO | Loss pulses | Final book |
| --- | --- | ---: | ---: | ---: | ---: | --- | --- |
| [Normal](data/ax7103b/2026-12-28-reset/captures/normal.ila) | 08:59:23 | 9 / 864 | 128 | 9 | 363 / 1,421 | None | Valid |
| [Gap](data/ax7103b/2026-12-28-reset/captures/gap.ila) | 09:00:11 | 9 / 864 | 79 | 5 | 363 / 891 | 953, 1,054 | Invalid |
| [Gap restart](data/ax7103b/2026-12-28-reset/captures/gap-restart.ila) | 09:01:14 | 9 / 864 | 79 | 5 | 363 / 891 | 953, 1,054 | Invalid |

- **Latency.** The first transfer took 235 cycles (4.70 µs at 50 MHz).
  The normal run ended with 90 shares bid at 10,080 and 200 offered at
  10,100, using raw ITCH prices.
- **Fault containment.** Both gap streams carried sequences 1–7, 9 and 10.
  `book_valid` fell on the first `pkg_lost` pulse, 72 cycles before the
  normal Replace quote. No BBO transferred during the remaining 3,143
  samples, including the detection cycle. The input still consumed all
  nine frames. No framing or decode error occurred.
- **Restart evidence.** The [session log](data/ax7103b/2026-12-28-reset/captures/session.txt)
  records one gap programming step followed by two separate arm, trigger
  and upload sequences. The final export at line 174 replaced the temporary
  save at line 166. No programming command occurs between the two triggers.
  The restart begins with an empty quote, `book_valid = 1` and sequence 1.

For each capture, the checker reconstructed frames from accepted bytes
and compared samples 128–4,095 to the Verilator trace. All **11,904**
post-trigger samples matched on control and valid data. The C++ testbench
checks each quote against an independent order book model.

## Release scope and limits

The verified design handles one stock, 128 order slots and seven ITCH
message types. The source replays Ethernet frames from on-chip ROM.
The test bypasses the PHY and MAC. Recovery rebuilds the book by replaying
from sequence 1. There is no automatic recovery of a live feed.

The source waits about 10.49 ms after reset. A 4,096-sample window spans
81.92 µs. The three captures show the result of restarting the stream.
They do not contain the reset edge or establish how the MMCM behaves on
loss of lock. During-traffic reset and lock interruptions were tested in
[simulation](reset-audit.md#simulation-evidence).

| Evidence | Result |
| --- | --- |
| [Functional regression](results.md#end-to-end-verification) | 40,406 BBOs across four seeds, 7 validity cases, 18 malformed/control cases and 2 stalled-quote resets passed |
| [Reset sweep](reset-audit.md#simulation-evidence) | 5,208 interrupted replays passed |
| [Routed implementation](reset-audit.md#implementation-evidence) | Both images met timing. Setup +3.520 ns, hold +0.057 ns and zero replay RAM reset warnings |
| [Earlier experiments](replay-validation.md) | The [single Add](hardware-validation.md) and December 22 replay reports remain tied to their original builds |

## Reproduce the checks

From the repository root in WSL, run the tests and validate the three
archived acquisitions. The [capture checksums](data/ax7103b/2026-12-28-reset/captures/SHA256SUMS)
cover the native archives and the session excerpt. Each ILA contains
its original `waveform.csv` and `waveform.vcd`.

```bash
make -C tb check reset_sweep
for seed in 42 0xdecaf1 20261228; do tb/obj_top/sim_top random "$seed"; done
python3 scripts/check_board_release.py
```

The [build manifest](data/ax7103b/2026-12-28-reset/SHA256SUMS) identifies
the tested source snapshot and programming files by content. Run
`sha256sum -c SHA256SUMS` in the build directory containing `src/` and
`images/`. See the [rebuild procedure](replay.md#rebuild-and-check-the-reset-candidate)
for a fresh implementation. To repeat the board session, use
`first_fire == 1`, trigger position 128 and a 4,096-sample window.
Load normal once, then gap once. Arm again before each RESET_N release.
Keep the gap image loaded for the final acquisition.

Use `python3 scripts/check_board_release.py --write` to regenerate the
event table and figure from the archived traces. The default command
checks that both match the measurements without rewriting them.

## Design review

- Trace how `ready` reaches the replay RAM enable and explain why fixing
  only the address would leave a hazard.
- Explain why a stalled BBO survives a feed error for discard but disappears
  on reset, and why an empty slot can retain its old payload.
- Distinguish 234 cycles to visible BBO data from 235 cycles to the sampled
  handshake. Explain why `sent` can precede the final quote.

## Next milestone

Start a separate host-to-FPGA receive experiment. First identify the PHY,
interface clocks and MAC frame boundaries. Deliver one fixture to the existing
byte interface and compare its 100 bytes and BBO against the ROM test.
Then exercise frame buffering, clock crossing, overflow and invalidation
with bursts. Measure accepted and dropped frames as well as usable BBOs.

At one accepted byte per 50 MHz clock the ideal core ceiling is 400 Mbit/s
before stalls. A finite FIFO can absorb a burst but cannot sustain a faster
continuous sender. Keep throughput optimization, automatic feed recovery,
A/B arbitration, strategy and order entry outside this release.
