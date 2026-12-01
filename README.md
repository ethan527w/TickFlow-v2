# TickFlow

![Language](https://img.shields.io/badge/Language-SystemVerilog-blue)
![Simulator](https://img.shields.io/badge/Simulator-Verilator-green)
![License](https://img.shields.io/badge/License-MIT-lightgrey)

An FPGA-based market data processing pipeline for Nasdaq TotalView-ITCH 5.0, written in SystemVerilog.

The project explores low-latency network processing, hardware order book reconstruction, and the trade-offs between different digital microarchitectures.

## Architecture

```text
Ethernet frame
    |
8-to-64-bit Gearbox
    |
Skid Buffer
    |
Ethernet / IPv4 / UDP Parser
    |
MoldUDP64 Framer
    |
ITCH Decoder
    |
Hardware Order Book (planned)
    |
Strategy / Risk / Order Entry (planned)
```

## Modules

| Module | Description |
|---|---|
| `axis_gearbox_8_to_64` | Converts an 8-bit stream to a 64-bit stream. |
| `axis_skid_buffer` | AXI-Stream buffering and backpressure handling. |
| `eth_ipv4_udp_parser` | Ethernet, IPv4, and UDP header parsing. |
| `moldudp64_framer` | Message framing, sequence checking, and byte alignment using a 16-byte buffer.* |
| `itch_decoder` | Decodes ITCH order messages (Add, Executed, Cancel, Delete, Replace). |
| `itch_pipeline` | Integrates the MoldUDP64 framer and ITCH decoder, with an abort signal for truncated message recovery. |
*To unaligned message alignment

## Repo Structure
```text
TickFlow-v2/
├── README.md
├── .gitignore
├── rtl/
│   ├── common/
│   │   ├── axis_gearbox_8_to_64.sv
│   │   └── axis_skid_buffer.sv
│   ├── parser/
│   │   └── eth_ipv4_udp_parser.sv
│   └── itch/
│       ├── moldudp64_framer.sv
│       ├── itch_decoder.sv
│       └── itch_pipeline.sv
└── tb/
    ├── Makefile
    ├── tb_gearbox_8_to_64.cpp
    ├── tb_skid_buffer.cpp
    ├── tb_eth_ipv4_udp_parser.cpp
    ├── tb_moldudp64_framer.cpp
    ├── tb_itch_decoder.cpp
    └── tb_itch_pipeline.cpp
```


## Simulation

Testbenches are written in C++ and run with Verilator.

Requirements: Verilator, a C++17 compiler, and GNU Make.

Run all testbenches:

```bash
make -C tb all
```

Run the market data pipeline tests:

```bash
make -C tb pipeline
```

| Testbench | Result |
|---|---:|
| MoldUDP64 framer | 10/10 |
| ITCH decoder | 19/19 |
| Integrated ITCH pipeline | 17/17 |

Tests cover message boundaries, byte ordering, sequence checking, malformed messages, randomized traffic, backpressure, and abort recovery.

## Status

The project is under active development. The MoldUDP64 and ITCH decoding stages have passed functional simulation.

I will try to implement the following ideas in few weeks:
- Hardware order book and best bid/offer calculation.
- A/B Arbitration for multiple src
- CAM-based vs. BRAM hash-table order lookup table. 
- Full pipeline integration, timing analysis, and FPGA latency measurements in Synthesis using Vivado

## References

- [Nasdaq TotalView-ITCH 5.0 Specification](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHSpecification_5.0.pdf)
- [Nasdaq MoldUDP64 Specification](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/moldudp64.pdf)
