# TickFlow module requirements

TickFlow reconstructs the displayed order book for one stock from an
Ethernet byte stream. Each successful book operation produces a best bid
and offer (BBO) snapshot. A consumer can use the snapshot without reading
the order table. Strategy, OUCH order entry, TCP/IP transport and execution
reports are future work outside the receive path.

## Top-level wiring

[`tickflow_top`](../rtl/top/tickflow_top.sv) has six direct instances.
Use one clock and one active-low reset for all sequential modules. The
stock filter is combinational. Pass the 16-bit `TARGET_PORT` (default 12345)
to the parser and the 16-bit `TARGET_STOCK_LOCATE` (default 1) to the filter.
The locate is a numeric identifier for the current trading day.

| Top port | Direction | Width | Connect to |
| --- | --- | ---: | --- |
| `clk`, `rst_n` | In | 1 each | Gearbox, skid buffer, parser, ITCH pipeline and book |
| `s_tdata` | In | 8 | Gearbox byte input |
| `s_tvalid`, `s_tlast` | In | 1 each | Gearbox valid and final byte of the frame |
| `s_tready` | Out | 1 | Gearbox input ready |
| `m_tvalid` | Out | 1 | Book offers one BBO snapshot |
| `m_tready` | In | 1 | Book output ready from the BBO consumer |
| `m_bid_valid`, `m_ask_valid` | Out | 1 each | Book has orders on the corresponding side |
| `m_bid_price`, `m_ask_price` | Out | 32 each | Best price in the input price scale |
| `m_bid_share`, `m_ask_share` | Out | 39 each | Total shares at the corresponding best price |
| `m_status_stable` | Out | 1 | Book's sticky local health flag |
| `pkg_lost` | Out | 1 | Sequence mismatch pulse from the ITCH pipeline |

Use a distinct net bundle per row. The prefixes below are suggestions.
For every link, connect producer `m_*` to consumer `s_*`. Only `tready`
travels backward. For example, skid `s_tready` drives `gb_tready`, which
connects to gearbox `m_tready`. The external `m_tready` connects only to
the book.

| Producer | Bundle | Consumer | Payload |
| --- | --- | --- | --- |
| `axis_gearbox_8_to_64` | `gb_*` | `axis_skid_buffer` | Ethernet beat |
| `axis_skid_buffer` | `skid_*` | `eth_ipv4_udp_parser` | Ethernet beat |
| `eth_ipv4_udp_parser` | `udp_*` | `itch_pipeline` | UDP payload beat |
| `itch_pipeline` | `event_*` | `stock_locate_filter` | Decoded event |
| `stock_locate_filter` | `book_*` | `order_book` | Selected event |

A **beat** carries `tdata[63:0]`, `tkeep[7:0]` and `tlast` alongside
`tvalid` and `tready`. Lane 0 carries the earliest byte. Input frames
start at the destination MAC and omit preamble, SFD and FCS. Use untagged
Ethernet, IPv4 with a 20-byte header and UDP. The parser uses the frame
boundary to end the payload. Extra trailing padding is outside this test.

An **event** carries all seven fields below in one transfer. There is no
`tkeep` or `tlast` on an event link. The producer holds valid and the
payload stable until a rising edge samples valid and ready together.

| Event field | Bits | Meaning |
| --- | ---: | --- |
| `msg_type` | 8 | ITCH message type A, F, E, C, X, D or U |
| `stock_locate` | 16 | Instrument selected by the filter |
| `order_ref` | 64 | Order identifier, old identifier for U |
| `new_order_ref` | 64 | Replacement identifier for U |
| `side` | 1 | A/F buy = 1, sell = 0 |
| `shares` | 32 | Added, reduced or replacement quantity |
| `price` | 32 | Resting price for A/F or new price for U |

## Stock locate filter

[`stock_locate_filter`](../rtl/itch/stock_locate_filter.sv) accepts the
event bundle on `s_*` and exposes it unchanged on `m_*`. It compares the
full 16-bit locate and controls the two handshakes. It has no clock, reset,
queue or registered latency. An unselected input can be consumed locally
while the book is busy. No event can bypass a stalled selected event.

| Input valid | Locate matches | Book ready | Input ready | Output valid | Input transfer | Output transfer |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 0 | Either | Either | Unconstrained | 0 | 0 | 0 |
| 1 | 0 | Either | 1 | 0 | 1 | 0 |
| 1 | 1 | 0 | 0 | 1 | 0 | 0 |
| 1 | 1 | 1 | 1 | 1 | 1 | 1 |

The transfer indicators are observations at the sampling edge. They are
useful in the testbench or assertions. They do not drive their own inputs.

```systemverilog
logic s_fire, m_fire;
assign s_fire = s_tvalid && s_tready;
assign m_fire = m_tvalid && m_tready;
```

For a matching locate, both transfers must agree. For a valid non-match,
only the input transfers. Holding ready low for an unselected event can
block the decoder indefinitely because it must keep presenting that event.
Filtering after the framer preserves sequence accounting for every stock.

## Order book

[`order_book`](../rtl/orderbook/order_book.sv) accepts one selected event
in `IDLE`. It maintains a single table keyed by order reference. The book
does not partition entries by locate, so the upstream filter is required.

| Type | Required update |
| --- | --- |
| A, F | Insert a new reference with positive shares, side and price. |
| E, C, X | Reduce shares on an existing reference. Remove the entry on full reduction. The execution price in C does not reprice the order. |
| D | Remove the existing reference. |
| U | Replace the old reference with a distinct new reference, positive quantity and new price. Preserve the old side. Commit both changes together or leave the old entry intact. |

The 128-slot table starts probing at `order_ref[6:0]` and wraps at slot
127. Lookup continues through tombstones. Fast insertion can reuse the
first tombstone. A duplicate farther down that probe chain can escape
detection. Input references must therefore be unique among live orders.

After a successful update, `BBO_SCAN` visits one slot per cycle for 128
cycles. Lookup, update, replacement and output stalls take additional
time. The book accepts no new event during the scan or pending output.
The best bid is the highest buy price and the best ask is the lowest sell
price. Each total includes every order at that price. The maximum sum is
`128 × (2^32 − 1) = 2^39 − 128`, which requires 39 bits.

Each successful operation offers one snapshot, even when prices are
unchanged or both sides become empty. An invalid side has no meaningful
price or quantity. Hold the snapshot until the output handshake. A rejected
operation, such as an unknown delete or excessive reduction, produces no
snapshot and clears `m_status_stable` until reset. Reset clears the book
and sets the flag to 1.

### Sequence and status

`itch_pipeline` contains the MoldUDP64 framer and ITCH decoder. The framer
starts at sequence 1. A sequence mismatch drops the packet, pulses
`pkg_lost` and leaves the expected sequence unchanged. Expose this pulse
independently of the BBO handshake. A missing packet can leave the book
stale even with `m_status_stable = 1`. The current milestone exposes both
signals separately. It does not implement feed recovery.

## Integration checks

Run from the repository root. The eight targets in `make -C tb all`
include the filter. The two top-level simulations are separate targets.

| Command | Acceptance criteria |
| --- | --- |
| `make -C tb filter` | All eight valid/match/ready combinations, payload checks and a synthetic 128-sample stall pass. |
| `make -C tb lint_top` | Resolve missing pins, undeclared nets, width errors and undriven signals before simulation. |
| `make -C tb top` | Four frames produce ten BBO transfers against the independent [reference model](../tb/order_book_model.hpp). |
| `make -C tb top_params` | Repeat with UDP port 45113 and locate 32769. Only bit 15 changes in each parameter, exposing truncated or unconnected overrides. |

The [top-level test](../tb/tb_tickflow_top.cpp) checks each intermediate
snapshot. Quantities below use the format `shares @ price`.

| Frame | Input | Expected output |
| ---: | --- | --- |
| 1 | Wrong destination port, sequence 97 | No BBO and no sequence error |
| 2 | Sequence 1, A / A (other stock) / F / A | Three snapshots, ending at bid 140 @ 10000 and ask 80 @ 10100 |
| 3 | Sequence 5, E / C / X / U | Four snapshots, ending at bid 60 @ 10050 and ask 75 @ 10100 |
| 4 | Sequence 9, D / D / D | Three snapshots, ending with an empty book |

The second frame consumes four sequence numbers even though only three
events reach the book. The consumer stalls the first snapshot for four
cycles. The test checks for duplicate outputs during a 512-cycle drain.
Its 20,000-cycle timeout is a simulation guard. It does not measure
post-implementation timing or physical network throughput.
