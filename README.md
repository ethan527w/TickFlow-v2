# TickFlow

![Language](https://img.shields.io/badge/Language-SystemVerilog-blue)
![Simulator](https://img.shields.io/badge/Simulator-Verilator-green)
![License](https://img.shields.io/badge/License-MIT-lightgrey)

TickFlow is an FPGA market data pipeline for Nasdaq TotalView-ITCH 5.0, written in SystemVerilog. It explores low-latency packet processing, hardware order book reconstruction, and digital microarchitecture trade-offs.

## Architecture

![TickFlow datapath from the AXI4-Stream gearbox through the ITCH decoder](docs/images/tickflow-datapath.png)

The gearbox, skid buffer, Ethernet/IPv4/UDP parser and single-symbol order book have standalone tests. The MoldUDP64 framer and ITCH decoder are also tested together in `itch_pipeline`. The [top-level interface and test plan](docs/top_level.md) describe the pending Ethernet-to-BBO integration.

| Module | Function |
| --- | --- |
| `axis_gearbox_8_to_64` | Packs an 8-bit input stream into 64-bit AXI4-Stream beats. |
| `axis_skid_buffer` | Buffers AXI4-Stream traffic under downstream backpressure. |
| `eth_ipv4_udp_parser` | Parses Ethernet, IPv4, and UDP headers and extracts the selected UDP payload. |
| `moldudp64_framer` | Checks sequence numbers and aligns messages using a 16-byte buffer. |
| `itch_decoder` | Decodes seven order lifecycle message types (A, F, E, C, X, D, U). |
| `itch_pipeline` | Connects the framer and decoder and propagates aborts for truncated messages. |
| `order_book` | Tracks up to 128 live orders using linear probing and tombstones. Recomputes best prices and aggregate quantities after each successful update, including Replace. |

## Repository layout

- `rtl/common/` contains the gearbox and skid buffer.
- `rtl/parser/` contains the Ethernet/IPv4/UDP parser.
- `rtl/itch/` contains the MoldUDP64 framer, ITCH decoder, and integrated pipeline.
- `rtl/orderbook/` contains the order book and BBO logic.
- `tb/` contains the C++ testbenches, shared reference model and Makefile.
- `docs/images/` contains the architecture diagram and simulation waveform.

## Verification

The seven targets in `make -C tb all` passed a fresh Verilator 5.050 build on Ubuntu. These results cover the modules and the framer-to-decoder pipeline. The separate `top` target requires `rtl/top/tickflow_top.sv`.

| Make target | Verified scenarios | Count |
| --- | --- | ---: |
| `skid` | One 200-cycle randomized valid/ready run followed by a drain check | 1 |
| `gearbox` | Eight input packet lengths with beat-by-beat data, TKEEP, and TLAST checks | 8 |
| `parser` | Eight input frame vectors covering four nonempty UDP payloads, one empty UDP payload, and three filtered frames | 8 |
| `framer` | Named MoldUDP64 cases including alignment, sequence gaps, and malformed packets | 10 |
| `itch` | Named decoder cases including all seven message types, raw B/S wire bytes, backpressure and reset | 20 |
| `pipeline` | Named integration cases including randomized traffic, stalls, and abort recovery | 17 |
| `orderbook` | Test groups covering 1,871 events, including 412 replacements and 15 rejected events | 23 |

The gearbox and parser each exercise their vectors in a single testbench run. Randomized inputs inside named cases count toward their parent case. For example, one decoder case processes 200 randomized ITCH messages and one integration case sends 100 randomized MoldUDP64 packets.

### Run the regression

Requires Verilator, GNU Make and a C++17 compiler. The book stores the stock locate without filtering it, so Verilator reports an unused-field warning. Filter decoded events before submitting them to the book.

```bash
make -C tb all
```

### Integration waveform

![ITCH pipeline simulation with downstream AXI4-Stream stalls highlighted](docs/images/itch-pipeline-backpressure.png)

The trace shows back-to-back ITCH messages. The highlighted intervals show downstream stalls where `m_tvalid` is asserted and `m_tready` is deasserted.

## Roadmap

- Integrate the full receive datapath and measure timing and latency in Vivado.
- Verify end-to-end BBO output and define how sequence gaps affect book validity.
- Add A/B feed arbitration and compare CAM-based and BRAM hash-table order lookup.
- Explore strategy, risk, and order entry stages.

## References

- [Nasdaq TotalView-ITCH 5.0 specification](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHSpecification_5.0.pdf)
- [Nasdaq MoldUDP64 specification](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/moldudp64.pdf)
