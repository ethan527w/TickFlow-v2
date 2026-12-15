# Requirement of files and modules

This project, the Tickflow, is a flow-orderbook system that reads the NASDAQ ITCH protocol. 

I've decided to seperate the development into multiple modules. Generally four big parts: the entrance (AXI4-Stream+ITCH Protocol), the order book (literally), the output module (OUCH Protocol), and the output-confirming part (OUCH+TCP/IP)

It's foreseenable that the first several parts will be easier to implement than the later OUCH/TCPIP part. And whatever which part I'm doing, making sure the definition of each module, SV file, testbenches, and even internal signals is crucial. That's the main point of making this requirement markdown file. 

So, I'll start with the order book part since I realized the imporatance of definition requirement in the order book part. 

## Order Book

The central function of this module is to 

1. get the message from the previous modules
2. process information and match the best ask and bid
3. generate BBO and pass it to the stragedy module

### order_book.sv

input and output - handshakes and necessary info exchange
```sv
input  logic        s_tvalid,
    output logic        s_tready,
    input  logic [ 7:0] s_msg_type,
    input  logic [15:0] s_stock_locate,
    input  logic [63:0] s_order_ref,
    input  logic [63:0] s_new_order_ref,  // type U only
    input  logic        s_side,
    input  logic [31:0] s_shares,
    input  logic [31:0] s_price,

    //Downstream - output BBO to trading strategy
    //so it depends on the trading strategy
    output logic        m_tvalid,
    input  logic        m_tready,
    output logic        m_bid_valid,
    output logic [31:0] m_bid_price,
    output logic [38:0] m_bid_share,     //sum of all best bid so 128x(2^32-1), 128 is #of slot
    output logic        m_ask_valid,
    output logic [31:0] m_ask_price,
    output logic [38:0] m_ask_share,
    output logic        m_status_stable  // 0 if order book is untrustable
```



# TickFlow top-level interface

Implement `tickflow_top` in `rtl/top/tickflow_top.sv`. The P0 testbench
`tb/tb_tickflow_top.cpp` drives a single clock and observes only these ports.
The default UDP destination is **12345** and the selected stock locate is **1**.
Suggested 16-bit parameters are `TARGET_PORT` and `TARGET_STOCK_LOCATE`.
The test uses their defaults.

| Direction | Port | Width | Contract |
| --- | --- | ---: | --- |
| In | `clk`, `rst_n` | 1 each | Rising edge, active-low reset shared by all stages |
| In | `s_tdata` | 8 | One Ethernet frame byte, starting at the destination MAC |
| In | `s_tvalid`, `s_tlast` | 1 each | Byte valid and last byte of this frame |
| Out | `s_tready` | 1 | Gearbox input ready |
| Out | `m_tvalid` | 1 | A complete BBO snapshot is available |
| In | `m_tready` | 1 | Consumer can accept the snapshot |
| Out | `m_bid_valid`, `m_ask_valid` | 1 each | Whether that side has any resting orders |
| Out | `m_bid_price`, `m_ask_price` | 32 each | Unsigned ITCH price, unchanged scale |
| Out | `m_bid_share`, `m_ask_share` | 39 each | Total shares at that best price |
| Out | `m_status_stable` | 1 | P0 forwards the order book's sticky local status |
| Out | `pkg_lost` | 1 | Sequence mismatch pulse from `itch_pipeline` |

## Connections

1. Drive `axis_gearbox_8_to_64` from the byte input. The source can pause on
   backpressure. The test omits preamble, SFD and FCS.
2. Connect gearbox → `axis_skid_buffer` → `eth_ipv4_udp_parser` →
   `itch_pipeline`. Each link carries data[63:0], keep[7:0], last and valid
   forward, ready backward. Lane 0 carries the earliest byte. The parser
   expects untagged Ethernet and a 20-byte IPv4 header.
3. Reuse the framer and decoder already inside `itch_pipeline`. Filter the
   decoded events by stock locate **after** sequence tracking. Forward
   `msg_type[7:0]`, `stock_locate[15:0]`, `order_ref[63:0]`,
   `new_order_ref[63:0]`, `side`, `shares[31:0]` and `price[31:0]` to
   `order_book`. BUY is 1 and SELL is 0. Replace inherits the old side.
4. Expose the book outputs directly. A snapshot transfers on a rising edge
   with both valid and ready high. Hold the snapshot while stalled. An
   empty book still produces a snapshot with both side-valid bits low.
   Ignore price and size on an invalid side.

| Decoder event | Book ready | Decoder ready | Book valid |
| --- | --- | --- | --- |
| No valid event | Either | Don't care | 0 |
| Other stock | Either | 1 | 0 |
| Selected stock | 0 | 0 | 1 |
| Selected stock | 1 | 1 | 1 |

Do not gate the book's valid with its ready. A filtered event must retire
even when the book is busy. A sequence mismatch can occur without any
BBO transfer. P0 does not define recovery or guarantee a trustworthy
book after packet loss. Keep the pulse observable independently of ready.

## Acceptance test

Run `make -C tb all` for the seven existing targets. Once the RTL exists,
run `make -C tb top` separately. The scenario is deterministic.

| Frame | Input | Expected result |
| --- | --- | --- |
| 1 | Wrong UDP port, sequence 97 | No event or sequence error |
| 2 | Sequence 1, A / A (other stock) / F / A | Three snapshots, final bid 140 @ 10000 and ask 80 @ 10100 |
| 3 | Sequence 5, E / C / X / U | Four snapshots, final bid 60 @ 10050 and ask 75 @ 10100 |
| 4 | Sequence 9, D / D / D | Three snapshots, ending with an empty book |

The scoreboard computes all ten snapshots from input events using the
map-based model in `tb/order_book_model.hpp`. It never reads internal
decoder signals. The first snapshot stalls for four cycles. The source
holds each byte until accepted. The test watches for early, missing or
extra outputs, mismatched quotes, status errors and a 20,000-cycle timeout.
The timeout is a test guard, not a latency target.
