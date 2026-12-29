# Reset architecture review

**Target** · AX7103B, XC7A100T-2, 50 MHz, on-chip replay

**Scope** · The 13 RTL modules, two replay profiles and the single-Add simulation

The [December 22 implementation](replay-validation.md#implementation-review)
met its clock constraint. Its replay RAM still had 20 reported
`REQP-1840` violations per profile, the reporting limit. The reset button
and MMCM lock shared one LUT driving asynchronous clears (`LUTAR-1#5`).
Positive setup slack alone did not address either problem.

## What changed

```text
RESET_N ──► u_button (3 FF) ──┐
                               AND ──► core_rst_n ──► transfer masks
LOCKED  ──► u_lock   (3 FF) ──┘                  └──► clocked reset branches
```

1. Each raw input can clear only its own release chain. A falling input
   blocks transfers even when the clock is stopped. The AND sits after
   both chains and drives no asynchronous clear in the application RTL.
2. State clears on a rising edge. With both inputs high, each cleared
   chain shifts `000 → 001 → 011 → 111`. The core samples reset on all
   three edges. It can advance on edge four. A new assertion restarts
   that source's count. This stretches a captured pulse without
   providing mechanical debounce.
3. The address counter initializes in registered `IDLE` before the first
   `LOAD`. Its clocked update has no reset input. Read enable depends on
   `LOAD` or `SEND && ready && !last_byte`. Ready comes from the gearbox
   valid bit and the registered skid-buffer ready bit. A reset coinciding
   with a read can leave an unused byte in the register. The next
   `LOAD` fetches address zero and the first length before `SEND`.
4. `book_valid` and `m_tvalid` both fall on reset, even with a stalled
   quote. An ordinary feed fault preserves an existing offer for discard.
   Reset cancels it. Diagnostics such as `pkg_lost` may persist up to
   the first reset edge. The standalone [core contract](requirement.md#reset-contract)
   requires the caller to span a rising edge.

The address and enable both matter. An asynchronously cleared register
on either path can violate the RAM input timing. See AMD
[UG949 on reset selection](https://docs.amd.com/r/2024.1-English/ug949-vivado-design-methodology/Synchronous-Reset-vs.-Asynchronous-Reset).
The [board XDC](../constraints/ax7103b.xdc) is unchanged. No timing
exception or dummy input delay was added.

## Register inventory

| Module | State on reset | Data retained or qualified |
| --- | --- | --- |
| `reset_synchronizer` | Three async-clear FFs per input, initialized low | `ASYNC_REG`, no shift-register extraction |
| `tickflow_board_top` | Combines qualified releases | Clocking Wizard and ILA keep their own control |
| `packet_generator` | Wait, byte index and done clear | Constant frame, source valid and sent masked |
| `packet_replay` | IDLE, zero packet index, byte offset and wait counter | IDLE zeros the ROM address. LOAD fetches byte and length |
| `axis_gearbox_8_to_64` | Partial byte count, data, keep, last and valid clear | Partial words discarded |
| `axis_skid_buffer` | Input ready, main output and both valid bits reinitialized | Skid data, keep and last ignored until refilled |
| `eth_ipv4_udp_parser` | HEADER, counters, header carry, length and error state clear | Require a fresh frame |
| `moldudp64_framer` | HEADER1, sequence 1, pool, lengths and faults reset | Old message fragments discarded |
| `itch_decoder` | Buffer, beat, skip, valid and decode error clear | Only valid events consumed |
| `itch_pipeline` | Wiring only | No local state |
| `stock_locate_filter` | Combinational | No local state |
| `order_book` | IDLE, all tags EMPTY, scan, probe and best quotes clear, stable high | 128 payloads retain bits, only OCCUPIED entries participate |
| `tickflow_top` | Sticky feed fault and held-offer flag clear | Reset masks outgoing trust and valid |

The table stores 128 × 129 payload bits. Clearing the two-bit tags makes
the previous 16,512 payload bits unreachable. Reusing a reference on the
opposite side after reset tests this invariant.

## Simulation evidence

```bash
make -C tb check reset_sweep
for seed in 42 0xdecaf1 20261228; do tb/obj_top/sim_top random "$seed"; done
```

| Check | Result |
| --- | --- |
| Clean build, Verilator 5.050 | Eight unit/integration targets, two top configurations, single Add, both replay profiles and performance workloads passed |
| Four random seeds including `0x5449434B` | 40,000 target events and 406 drain deletes, 40,406 BBOs checked against the C++ model |
| Fault handling | 7 validity, 18 malformed/control and 2 stalled-quote reset cases passed |
| Negative controls | The tests rejected all three temporary mutations to the valid mask, ROM restart address and release depth |
| Directed board restarts | 11 cuts × 2 inputs per profile, plus staggered release and a second assertion after two edges |
| Extended board sweep | 2 profiles × 2 inputs × (1,301 offsets + 1 held-TLAST case) = 5,208 interrupted runs passed |
| Archived ILA and CSV | Both formats in both profiles matched samples 128–4095 on control and valid payloads |

The sweep injects a low pulse while the simulation clock is stopped low
and restores the input before the next rising edge. Offsets 0–1300 span
the first transfer through the drained state. The extra case holds the last
byte of an independent copy of the source. Each restart must replay all
864 bytes from frame one and reproduce the transfer cycles, stalls, error
pulses and quotes. The board model uses `QUIET_BITS=3` in place of 19.

Two nonfatal Verilator diagnostics remain. `UNUSEDSIGNAL` identifies the
stock locate after filtering. `PROCASSINIT` identifies the intentional
FPGA startup value of the synchronizer. Neither warning is suppressed.

## Implementation evidence

The first revision replaced the asynchronous reset on `rom_addr` with
a synchronous reset. Vivado then mapped the ROM to `rom_addr_reg_rep`.
The two release chains now reached `ADDRARDADDR[4:13]` through the reset
mux, producing 20 reported `REQP-1840` violations again. Initializing the
address in IDLE removes that mux from the memory control path. Both
revisions passed the same functional tests. The routed checks distinguish
them.

Vivado 2023.1 reported the following results for each nine-frame profile.
The normal and gap designs use different ROM contents. Both returned
the same timing and utilization in each build.

| Measure per build | Dec 22 original | Dec 28 candidate |
| --- | ---: | ---: |
| Replay RAM `REQP-1840` entries | 20 (limit reached) | **0** |
| Application `LUTAR-1` entries | 1 | **0** |
| Top synthesis FDCE + FDPE, excluding out-of-context IP | 1,540 | 6 |
| Routed DRC / methodology warnings | 25 / 15 | 4 / 14 |
| Setup / hold slack (ns) | +1.647 / +0.033 | **+3.520 / +0.057** |
| Worst pulse-width slack (ns) | +1.100 | +1.100 |
| Routed nets / routable nets | 27,610 / 27,610 | 27,985 / 27,985 |
| Placed LUTs / registers | 11,699 / 21,332 | 12,021 / 21,344 |
| Block RAM tiles / DSPs | 19 / 0 | 19 / 0 |

Timing passed at 20 ns with zero failing endpoints. The revised builds
use 322 more LUTs and 12 more registers. The worst setup path is still
the book write enable, from `match_idx_reg[3]_rep/C` to
`order_table_reg[126][order_ref][9]/CE`. Of 16.166 ns, routing accounts
for 13.399 ns (82.9%). The slack difference is specific to these builds.

The remaining DRC (`PDCN-1569` × 3, `RTSTAT-10` × 1) and methodology
(`LUTAR-1` × 4, `PDRC-190` × 10) findings point to `dbg_hub`. The
only input without an input delay is the asynchronous button `rst_n`.
Both reports show zero unconstrained internal endpoints. All four bus
skew checks passed per profile.

[Normal report excerpts](data/ax7103b/2026-12-28-reset/normal/implementation.txt)
· [Gap report excerpts](data/ax7103b/2026-12-28-reset/gap/implementation.txt)
· [Rebuild and report checks](replay.md#rebuild-and-check-the-reset-candidate)

The [December 28 captures](closeout.md) reproduced all nine normal quotes
and the same five quotes on both gap acquisitions without reprogramming
between them. The captures show the post-reset behavior. They do not
measure reset pulse width, metastability or clock quality during lock loss.
