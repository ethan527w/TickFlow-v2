# TickFlow

![Language](https://img.shields.io/badge/Language-SystemVerilog-blue)
![Simulator](https://img.shields.io/badge/Simulator-Verilator-green)
![License](https://img.shields.io/badge/License-MIT-lightgrey)

TickFlow is an FPGA market data pipeline for Nasdaq TotalView-ITCH 5.0, written in SystemVerilog. It explores low-latency packet processing, hardware order book reconstruction, and digital microarchitecture trade-offs.

## Architecture

![TickFlow datapath from the AXI4-Stream gearbox through the ITCH decoder](docs/images/tickflow-datapath.png)

`tickflow_top` connects the receive path shown above to a stock locate filter and a single-symbol order book. The filter consumes events for other stocks after MoldUDP64 sequence tracking. See the [module requirements and wiring guide](docs/requirement.md) for the interfaces and limits.

| Module | Function |
| --- | --- |
| `axis_gearbox_8_to_64` | Packs an 8-bit input stream into 64-bit AXI4-Stream beats. |
| `axis_skid_buffer` | Buffers AXI4-Stream traffic under downstream backpressure. |
| `eth_ipv4_udp_parser` | Selects a UDP port and checks header lengths and delivered byte count. |
| `moldudp64_framer` | Checks sequence numbers and aligns messages using a 16-byte buffer. |
| `itch_decoder` | Checks message length and Add side, then decodes seven order lifecycle types (A, F, E, C, X, D, U). |
| `itch_pipeline` | Connects the framer and decoder and propagates aborts for truncated messages. |
| `stock_locate_filter` | Selects one stock after sequence tracking and consumes other events locally. |
| `order_book` | Tracks up to 128 live orders using linear probing and tombstones. Recomputes best prices and aggregate quantities after each successful update, including Replace. |
| `tickflow_top` | Stops book updates and clears `book_valid` on sequence, framing, decoding or local book faults. |

Use a BBO only on `m_tvalid && m_tready && book_valid`. Discard cached quotes as soon as `book_valid` falls, including during output stalls. A late packet cannot rearm the book. See [sequence and status](docs/requirement.md#sequence-and-status) for reset and replay requirements.

## Repository layout

- `rtl/common/` contains the gearbox and skid buffer.
- `rtl/parser/` contains the Ethernet/IPv4/UDP parser.
- `rtl/itch/` contains the MoldUDP64 framer, ITCH decoder, integrated pipeline and stock filter.
- `rtl/top/` contains the Ethernet-to-BBO core and the AX7103B board wrapper.
- `rtl/board/` contains the reset synchronizer, single-Add source and multi-frame replay controller.
- `vectors/ax7103b/` contains the byte and length ROMs for the normal and gap builds.
- `rtl/orderbook/` contains the order book and BBO logic.
- `tb/` contains the C++ testbenches, shared reference model and Makefile.
- `docs/images/` contains the architecture diagram, waveform and benchmark figures.

## Verification

The eight baseline targets and top-level simulations passed a fresh Verilator 5.050 build on Ubuntu. Both directed configurations check four Ethernet frames and ten BBO transfers against an independent C++ model. See the [integration checks](docs/requirement.md#integration-checks) and [randomized results](docs/results.md#end-to-end-verification).

| Make target | Verified scenarios | Count |
| --- | --- | ---: |
| `skid` | One 200-cycle randomized valid/ready run followed by a drain check | 1 |
| `gearbox` | Eight input packet lengths with beat-by-beat data, TKEEP, and TLAST checks | 8 |
| `parser` | Eight input frame vectors covering four nonempty UDP payloads, one empty UDP payload, and three filtered frames | 8 |
| `framer` | Named MoldUDP64 cases including alignment, sequence gaps, and malformed packets | 10 |
| `itch` | Named decoder cases including all seven message types, raw B/S wire bytes, backpressure and reset | 20 |
| `pipeline` | Named integration cases including randomized traffic, stalls, and abort recovery | 17 |
| `orderbook` | Test groups covering 1,871 events, including 412 replacements and 15 rejected events | 23 |
| `filter` | Individual samples covering all handshake combinations, payload integrity and a synthetic stall | 139 |
| `top` | BBO snapshots with UDP port 12345 and stock locate 1 | 10 |
| `top_params` | BBO snapshots with UDP port 45113 and stock locate 32769 | 10 |
| `random` | Target events per seed across all seven ITCH types, plus final deletes | 10,000 |
| `validity` | Seven book health cases, two resets with a stalled BBO and 18 [malformed input and control scenarios](docs/requirement.md#malformed-input) | 27 |
| `board` | Complete replays checked through the ILA ports after an interrupted frame, with a separate stalled source | 2 |
| `replay` | Nine-frame profiles checked against the C++ model, including loss of lock, final-byte stalls and sticky invalidation | 2 |
| `reset_sweep` | Interrupted replays across both profiles, both reset sources and 1,301 clock offsets, plus a held final byte | 5,208 |

The gearbox and parser each exercise their vectors in a single testbench run. Randomized inputs inside named cases count toward their parent case. For example, one decoder case processes 200 randomized ITCH messages and one integration case sends 100 randomized MoldUDP64 packets.

### Run the regression

Requires Verilator, GNU Make, a C++17 compiler and Python 3.9+. The core lint reports an unused field because the book stores the stock locate after the upstream filter has selected the stock.

```bash
make -C tb check              # unit, integration, random, fault, board and performance tests
make -C tb reset_sweep        # extended reset test
python3 scripts/check_board_release.py  # compare the three archived board captures
make -C tb random SEED=42
```

### Add order benchmark

When 64 distinct order references all hashed to slot 7, mean latency rose by
**91.58 cycles**. Nearly two thirds of that increase occurred before the
book accepted the order.

![Mean latency and collision penalty for single and burst Adds](docs/images/perf-latency.svg)

Run `make -C tb perf` to measure latency and output spacing in RTL simulation.
For two 64-order bursts, the mean BBO transfer interval rose from 132 cycles
with distinct starting slots to 164 cycles with all references hashing to
slot 7. The [performance report](docs/performance.md) gives the measurement
boundaries, workload, per-event CSV location and limitations.

### FPGA implementation

On an Artix-7 XC7A100T-2, the core met a **14 ns** clock constraint after
routing with **+0.158 ns** setup slack. The [implementation results](docs/results.md#fpga-implementation)
cover the critical path, resource use and unconstrained external interfaces.

On the AX7103B, one 100-byte Add reached the BBO output **235 cycles**
after the first byte handshake (4.70 µs at 50 MHz). The ILA capture and
RTL simulation agree on the transfer cycle and quote. The test used an
on-chip source. See the [hardware validation report](docs/hardware-validation.md)
and [capture procedure](docs/board.md).

In the [nine-frame hardware experiment](docs/replay-validation.md), the FPGA
transferred nine BBOs in the normal run. When the stream skipped sequence 8,
the book lost validity at sample 953 and no further quote transferred.
Both traces matched simulation from trigger to the end of the capture.

The [reset and replay validation](docs/closeout.md) passed on 28 December
2026. After a sequence fault, the board restarted without reprogramming.
Both gap runs matched across **all 4,096 samples**. Each produced five
quotes and stopped at the same fault. Both builds met 50 MHz timing with
**+3.520 ns setup** and **+0.057 ns hold** slack and zero `REQP-1840` findings.

![Measured BBO transfers and validity before and after restarting the gap replay](docs/images/reset-replay.svg)

[Replay procedure](docs/replay.md) · [Reset review](docs/reset-audit.md) · [Final board report (PDF)](docs/reset-validation.pdf)

### Integration waveform

![ITCH pipeline simulation with downstream AXI4-Stream stalls highlighted](docs/images/itch-pipeline-backpressure.png)

The trace shows back-to-back ITCH messages. The highlighted intervals show downstream stalls where `m_tvalid` is asserted and `m_tready` is deasserted.

## Roadmap

- Integrate the Ethernet receive path and measure packet delivery from a host.
- Evaluate feed recovery after a detected fault.
- Add A/B feed arbitration and compare CAM-based and BRAM hash-table order lookup.
- Explore strategy, risk, and order entry stages.

## References

- [Nasdaq TotalView-ITCH 5.0 specification](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHSpecification_5.0.pdf)
- [Nasdaq MoldUDP64 specification](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/moldudp64.pdf)
