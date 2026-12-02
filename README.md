# TickFlow

![Language](https://img.shields.io/badge/Language-SystemVerilog-blue)
![Simulator](https://img.shields.io/badge/Simulator-Verilator-green)
![License](https://img.shields.io/badge/License-MIT-lightgrey)

TickFlow is an FPGA market data pipeline for Nasdaq TotalView-ITCH 5.0, written in SystemVerilog. It explores low-latency packet processing, hardware order book reconstruction, and digital microarchitecture trade-offs.

## Architecture

![TickFlow datapath from the AXI4-Stream gearbox through the ITCH decoder](docs/images/tickflow-datapath.png)

The gearbox, skid buffer, and Ethernet/IPv4/UDP parser are verified individually. The MoldUDP64 framer and ITCH decoder are also tested together in `itch_pipeline`. Full MAC-to-decoder integration and the hardware order book are planned.

| Module | Function |
| --- | --- |
| `axis_gearbox_8_to_64` | Packs an 8-bit input stream into 64-bit AXI4-Stream beats. |
| `axis_skid_buffer` | Buffers AXI4-Stream traffic under downstream backpressure. |
| `eth_ipv4_udp_parser` | Parses Ethernet, IPv4, and UDP headers and extracts the selected UDP payload. |
| `moldudp64_framer` | Checks sequence numbers and aligns messages using a 16-byte buffer. |
| `itch_decoder` | Decodes seven order lifecycle message types (A, F, E, C, X, D, U). |
| `itch_pipeline` | Connects the framer and decoder and propagates aborts for truncated messages. |

## Repository layout

- `rtl/common/` contains the gearbox and skid buffer.
- `rtl/parser/` contains the Ethernet/IPv4/UDP parser.
- `rtl/itch/` contains the MoldUDP64 framer, ITCH decoder, and integrated pipeline.
- `tb/` contains the six C++ testbenches and their Makefile.
- `docs/images/` contains the architecture diagram and simulation waveform.

## Verification

**All six Verilator targets passed.** The full regression covers **63 scenarios** when each named case, explicit packet or frame vector, and the skid-buffer randomized run are counted once.

| Make target | Verified scenarios | Count |
| --- | --- | ---: |
| `skid` | One 200-cycle run with randomized valid/ready handshakes and backpressure | 1 |
| `gearbox` | Eight input packet lengths with beat-by-beat data, TKEEP, and TLAST checks | 8 |
| `parser` | Eight input frame vectors covering four nonempty UDP payloads, one empty UDP payload, and three filtered frames | 8 |
| `framer` | Named MoldUDP64 cases including alignment, sequence gaps, and malformed packets | 10 |
| `itch` | Named decoder cases including all seven message types, backpressure, and reset | 19 |
| `pipeline` | Named integration cases including randomized traffic, stalls, and abort recovery | 17 |
| **Total** | **46 named cases, 16 explicit packet/frame vectors, and one randomized run** | **63** |

The gearbox and parser each exercise their vectors in a single testbench run. Randomized inputs inside named cases count toward their parent case. For example, one decoder case processes 200 randomized ITCH messages and one integration case sends 100 randomized MoldUDP64 packets.

### Run the regression

Requires Verilator, GNU Make, and a C++17 compiler. The full regression was verified with Verilator 5.032 on Ubuntu against the RTL and testbench sources at [`cdc9808`](https://github.com/ethan527w/TickFlow-v2/commit/cdc980831a738c66937c1ce4abaa4b88129b7520).

```bash
make -C tb skid gearbox parser framer itch pipeline
```

### Integration waveform

![ITCH pipeline simulation with downstream AXI4-Stream stalls highlighted](docs/images/itch-pipeline-backpressure.png)

The trace shows back-to-back ITCH messages. The highlighted intervals show downstream stalls where `m_tvalid` is asserted and `m_tready` is deasserted.

## Roadmap

- Integrate the full receive datapath and measure timing and latency in Vivado.
- Implement a hardware order book and compute the best bid and offer.
- Add A/B feed arbitration and compare CAM-based and BRAM hash-table order lookup.
- Explore strategy, risk, and order entry stages.

## References

- [Nasdaq TotalView-ITCH 5.0 specification](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHSpecification_5.0.pdf)
- [Nasdaq MoldUDP64 specification](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/moldudp64.pdf)
