# AX7103B single-frame test

For the second board session, use the [nine-frame replay projects](replay.md).
This page covers the original single-Add configuration (`USE_REPLAY=0`).

The [hardware validation report](hardware-validation.md) compares this procedure
with the archived ILA capture and the routed timing report.

The first hardware test replays a known Ethernet frame inside the FPGA.
It exercises the complete `tickflow_top` datapath from the first destination
MAC byte through the BBO transfer. The PHY and Ethernet MAC are outside
this test. A PC sender will need an Ethernet receive path with frame
buffering and a clock crossing into the 50 MHz stream.

## Build

- In a new Vivado project for `xc7a100tfgg484-2`, run
  [setup_ax7103b.tcl](../scripts/setup_ax7103b.tcl) from **Tools → Run Tcl Script**.
  Skip setup if the project already contains both IPs and the board RTL.
  Keep the simulation models in `tb/board_sim.sv` out of the FPGA build.
- Check [tickflow_board_top](../rtl/top/tickflow_board_top.sv) is the top.
  The only pins are `sys_clk_p` (R4), `sys_clk_n` (T4) and `rst_n` (T6).
  The clock wizard includes the differential input buffer and defines
  the 5 ns primary clock. Leave the old core-only `create_clock` disabled.
- Run synthesis and implementation. Check that the ILA is present,
  `report_clocks` shows 5 ns input and 20 ns core periods, and the routed
  design meets setup and hold timing. Review DRC and unconstrained paths.
  The previous core-only timing results do not cover this build.
- Generate the bitstream. In Hardware Manager, program the device using
  the `.bit` and matching `.ltx` from the same run.

## Capture

1. Select `ila_bbo` (1024 samples, zero input pipeline stages). Sample every
   clock. Set the trigger position to 128 and trigger on `probe0 == 1`.
2. **Arm the ILA first**, then press and release the active-low reset button.
   The power-up replay may have finished before Hardware Manager connected.
3. Look for one 100-byte frame and one BBO. Repeat with another reset.
   The button keeps the ILA clock running. Reset asserts immediately on a
   button press or lock loss and releases after three clean clock edges.
   The source then waits about 10.49 ms and sends one frame.

| Probe | Signal | Expected observation |
| --- | --- | --- |
| 0 | `first_fire` | First accepted byte at sample N |
| 1, 2, 3, 4 | `rx_valid`, `rx_ready`, `rx_data[7:0]`, `rx_last` | Count bytes when both valid and ready are high. Last byte at N + 99 without stalls |
| 5, 6 | `bbo_valid`, `book_valid` | Both high at N + 235. Output ready is tied high |
| 7, 8, 9 | `bid_valid`, `bid_price[31:0]`, `bid_share[38:0]` | 1, 10000, 100 in decimal |
| 10, 11, 12 | `ask_valid`, `ask_price[31:0]`, `ask_share[38:0]` | Valid is 0. Ignore price and size |
| 13 | `{pkg_lost, framing_error, decode_error}` | 000 |
| 14, 15, 16 | `stable`, `core_rst_n`, `sent` | Stable and out of reset during replay. Sent stays high after the final transfer |

For N = 128, expect TLAST at 227 and the BBO transfer at 363. The BBO
register updates just after edge N + 234. A synchronous ILA samples that
new value at N + 235, one clock later.

## Simulation reference

`make -C tb board` compares every byte with the C++ fixture and checks the
quote against the reference model. The frame carries one ITCH Add on UDP
port 12345, sequence 1, stock locate 1, buy reference 7 for 100 shares at
raw price 10000. The test also interrupts a frame on lock loss, replays
twice and stalls a second source on its final byte.

Simulation drives core clock
edges directly, models lock and probe ports, and shortens the startup wait.
It does not exercise the physical clock network, JTAG or Ethernet link.

## Save and reopen a trace

After the trace uploads, use **Export ILA Data** in the Waveform toolbar.
Save Native ILA for offline viewing and CSV for analysis. Save a new file
for each run. The project backup can change on the next capture.
With Hardware Manager open, run this command from the repository root
in the Tcl console to display the archived trace without a connected board.

```tcl
display_hw_ila_data [read_hw_ila_data {docs/data/ax7103b/2026-12-21-single-add/single-add.ila}]
```

[Vivado export options](https://docs.amd.com/r/2023.1-English/ug908-vivado-programming-debugging/Using-Waveform-ILA-Trigger-and-Export-Features) · [Offline waveform display](https://docs.amd.com/r/en-US/ug908-vivado-programming-debugging/Restoring-Captured-ILA-Data-from-a-File)
