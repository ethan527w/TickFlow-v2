# AX7103B nine-frame replay

Both profiles passed simulation and hardware validation. The
[original measurements](replay-validation.md) cover the 22 December builds.
The [28 December board report](closeout.md) covers the revised reset
architecture, including a second gap acquisition without reprogramming.

## Run the normal project first

1. Open `normal/tickflow_normal.xpr` in the replay project directory.
   Confirm `tickflow_board_top`, `USE_REPLAY=1`, part `xc7a100tfgg484-2`
   and the two memory files from the **normal** folder. The gap project
   uses the same filenames under **gap**. Never add both pairs to one project.
2. Run synthesis and implementation. Check the ILA survives, inspect ROM
   inference and utilization, review DRC and methodology, and verify setup,
   hold and pulse width in the routed report. The first board's timing result
   does not cover the new ROMs or deeper ILA.
3. Generate the bitstream. Program with the matching `.bit` and `.ltx`
   from this project's `impl_1`. Keep these paired by profile. Both builds
   use the same top and output filenames.
4. Use one 4,096-sample window, capture every cycle, trigger position **128**
   and basic trigger **first_fire == 1** (probe 0). Leave auto-retrigger off.
   Arm first, then press and release RESET_N. The [17 probes](board.md#capture)
   have the same mapping as the original build. Save a native ILA archive
   before starting another acquisition.
5. Repeat for `gap/tickflow_gap.xpr` using its own build outputs. The reset
   button restarts the selected ROM from frame 1. It cannot change profiles.

### Clocks and reset

[Board constraints](../constraints/ax7103b.xdc) still use R4/T4 for the
200 MHz differential input and T6 for active-low reset. The Clocking Wizard
defines the 5 ns input clock and generates the 20 ns core clock. Check
`report_clocks`. Do not add another primary clock on the core or constrain
the button as synchronous data.

The board qualifies the reset button and clock lock independently. Either
request blocks transfers immediately. State clears on a rising edge and
both release chains must complete before the source can run. A second
press restarts the wait. The button has no synchronous input delay.

## Expected capture

The two sources deliver the same nine messages, one per frame. Only the
last two sequence numbers differ. Each source sends **864 bytes** without
preamble or FCS. Each frame starts with a LOAD cycle. Under backpressure,
the registered data and TLAST stay stable until accepted. Output ready is
tied high. Count quotes only with both `book_valid` and `bbo_valid` high.

| Frame | Normal / gap seq | Event | Normal BBO sample | Bid (shares @ raw price) | Ask |
| ---: | --- | --- | ---: | --- | --- |
| 1 | 1 / 1 | Add buy 7 | 363 | 100 @ 10000 | empty |
| 2 | 2 / 2 | Add sell 8 | 495 | 100 @ 10000 | 200 @ 10100 |
| 3 | 3 / 3 | Add buy 9 | 627 | 50 @ 10050 | 200 @ 10100 |
| 4 | 4 / 4 | Execute 20 on 9 | 759 | 30 @ 10050 | 200 @ 10100 |
| 5 | 5 / 5 | Cancel 10 on 9 | 891 | 20 @ 10050 | 200 @ 10100 |
| 6 | 6 / 6 | Replace 9 with 10 | 1025 | 80 @ 10080 | 200 @ 10100 |
| 7 | 7 / 7 | Delete 10 | 1157 | 100 @ 10000 | 200 @ 10100 |
| 8 | 8 / 9 | Add buy 11 | 1289 | 30 @ 10020 | 200 @ 10100 |
| 9 | 9 / 10 | Add buy 12 | 1421 | 90 @ 10080 | 200 @ 10100 |

- **Normal.** Expect nine BBOs, 128 input stall cycles and no errors.
  `sent` rises at 1128. It marks the end of input, so wait for the final
  BBO at 1421. The first transfer remains 235 cycles after the trigger.
- **Gap.** Expect the first five quotes only and 79 input stall cycles.
  The framer still expects 8 when it sees 9 and 10. Both mismatches pulse
  `pkg_lost`, at samples **953 and 1054**. `book_valid` falls on the first
  pulse and stays low. That happens before orders 6 and 7 could produce
  quotes. `sent` rises at 1079. No framing or decode error is expected.
- The ILA index equals the simulation offset plus 128. The remaining
  capture window checks for stray transfers. This test bypasses Ethernet
  PHY and MAC hardware.

## Reproduce and compare

From the repository root, run the following commands in WSL. The C++
scoreboard builds an independent wire image and checks BBOs against the
reference book. Both profiles restart after button and lock interruptions.
A second replay instance stalls for five cycles on the final byte.
Simulation replaces the two vendor IPs and shortens the startup wait.

```bash
python3 scripts/build_replay.py --check
make -C tb board replay
make -C tb reset_sweep  # every offset from first_fire through +1300
python3 scripts/check_replay.py normal /path/to/normal.ila
python3 scripts/check_replay.py gap /path/to/gap.ila
```

The checker accepts native ILA or unmodified Vivado CSV exports with original
probe names and default radices. It checks control and valid data at samples
128 through 4095 against `tb/obj_replay/{normal,gap}.csv`. Rerun the tests after
`make -C tb clean`. Both [archived captures](data/ax7103b/2026-12-22-replay/)
passed in native and CSV form.

### Build new projects from source

- [build_replay.py](../scripts/build_replay.py) writes the two ROM pairs
  under [vectors/ax7103b](../vectors/ax7103b/) when run without `--check`.
  Each `packets.mem` has 1,024 hexadecimal bytes with unused storage zero-filled.
  Each `lengths.mem` has nine 16-bit hexadecimal lengths. Only the declared
  frame lengths are transmitted. Updating a ROM requires a new bitstream.
- [packet_replay.sv](../rtl/board/packet_replay.sv) reads one byte ahead
  using a synchronous ROM. [tickflow_board_top.sv](../rtl/top/tickflow_board_top.sv)
  defaults to this source. The standalone setup script selects the original
  single-frame configuration when used without the replay project creator.
- To recreate both projects, use a fresh Vivado 2023.1 command shell from
  a Windows-accessible source tree with `rtl/`, `constraints/`, `scripts/`
  and `vectors/`. Pick an unused output directory. The script stops before
  synthesis and leaves project sources referenced in place.

```text
vivado -mode batch -source scripts/create_replay.tcl -tclargs E:/tickflow_replay_new
```

The prepared Windows projects reference their sibling `src/` snapshot.
Keep that directory with both projects. WSL edits do not automatically
update the Windows copy.

### Rebuild and check the reset candidate

Use the Vivado 2023.1 command prompt with a Windows source copy at
`E:/tickflow_reset_rc/src`. After creating both fresh projects as above,
run each profile once. The verification script stops after routing.

```bat
cd /d E:\tickflow_reset_rc\normal
vivado -mode batch -source ../src/scripts/verify_reset.tcl -tclargs normal
cd ..\gap
vivado -mode batch -source ../src/scripts/verify_reset.tcl -tclargs gap
cd ..
python src/scripts/check_reset.py .
```

Review `reset_timing.rpt` in each project. Inspect any input without a
delay, and confirm that the original `REQP-1840` warnings have disappeared
from the routed DRC. The checker expects the two three-stage chains at
top synthesis and checks both profiles for timing, routing, RAM inference
and unexpected DRC or methodology findings. It rejects the old builds.
Use `--archive <new-directory>` to record excerpts and full report hashes.

After both checks pass, run from the parent directory. The export script
checks the routed RAM and synchronizer cells and writes matching
`images/normal.bit`, `images/normal.ltx`, `images/gap.bit` and
`images/gap.ltx`. It leaves board programming to Hardware Manager.

```bat
vivado -mode batch -source src/scripts/export_replay.tcl -tclargs normal
vivado -mode batch -source src/scripts/export_replay.tcl -tclargs gap
```

Use the [board report](closeout.md#board-measurements) for capture names,
trigger settings and observed results. Preserve previous images and traces separately.
