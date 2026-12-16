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
| `eth_ipv4_udp_parser` | Parses Ethernet, IPv4, and UDP headers and extracts the selected UDP payload. |
| `moldudp64_framer` | Checks sequence numbers and aligns messages using a 16-byte buffer. |
| `itch_decoder` | Decodes seven order lifecycle message types (A, F, E, C, X, D, U). |
| `itch_pipeline` | Connects the framer and decoder and propagates aborts for truncated messages. |
| `stock_locate_filter` | Selects one stock after sequence tracking and consumes other events locally. |
| `order_book` | Tracks up to 128 live orders using linear probing and tombstones. Recomputes best prices and aggregate quantities after each successful update, including Replace. |
| `tickflow_top` | Connects the Ethernet byte input to the BBO output and exposes sequence mismatches separately from book status. |

## Repository layout

- `rtl/common/` contains the gearbox and skid buffer.
- `rtl/parser/` contains the Ethernet/IPv4/UDP parser.
- `rtl/itch/` contains the MoldUDP64 framer, ITCH decoder, integrated pipeline and stock filter.
- `rtl/top/` contains the Ethernet-to-BBO top level.
- `rtl/orderbook/` contains the order book and BBO logic.
- `tb/` contains the C++ testbenches, shared reference model and Makefile.
- `docs/images/` contains the architecture diagram and simulation waveform.

## Verification

The eight baseline targets and both top-level RTL simulations passed a fresh Verilator 5.050 build on Ubuntu. Each top-level run checked four Ethernet frames and ten BBO transfers against an independent C++ model, with four cycles of backpressure on the first snapshot. See the [integration checks](docs/requirement.md#integration-checks) for the frames and expected results.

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

The gearbox and parser each exercise their vectors in a single testbench run. Randomized inputs inside named cases count toward their parent case. For example, one decoder case processes 200 randomized ITCH messages and one integration case sends 100 randomized MoldUDP64 packets.

### Run the regression

Requires Verilator, GNU Make and a C++17 compiler. Verilator reports one unused-field warning because the book stores the stock locate after the upstream filter has already selected the stock.

```bash
make -C tb lint_top all top top_params
```

### Integration waveform

![ITCH pipeline simulation with downstream AXI4-Stream stalls highlighted](docs/images/itch-pipeline-backpressure.png)

The trace shows back-to-back ITCH messages. The highlighted intervals show downstream stalls where `m_tvalid` is asserted and `m_tready` is deasserted.

## Roadmap

- Measure end-to-end latency and throughput in simulation and evaluate FPGA timing in Vivado.
- Extend abnormal-input tests and define how sequence gaps affect book validity.
- Add A/B feed arbitration and compare CAM-based and BRAM hash-table order lookup.
- Explore strategy, risk, and order entry stages.

## References

- [Nasdaq TotalView-ITCH 5.0 specification](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHSpecification_5.0.pdf)
- [Nasdaq MoldUDP64 specification](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/moldudp64.pdf)
