# TickFlow module requirements

TickFlow reconstructs the displayed order book for one stock from an
Ethernet byte stream. Each successful book operation produces a best bid
and offer (BBO) snapshot. A consumer can use the snapshot without reading
the order table. Strategy, OUCH order entry, TCP/IP transport and execution
reports are future work outside the receive path.

## Top-level wiring

[`tickflow_top`](../rtl/top/tickflow_top.sv) has six direct instances.
Use one clock and one active-low synchronous reset for the core. The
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
| `framing_error` | Out | 1 | Selected UDP datagram or MoldUDP64 framing fault |
| `decode_error` | Out | 1 | Invalid supported ITCH message |
| `book_valid` | Out | 1 | Live trust flag for the book and any cached BBO |

Use a distinct net bundle per row. The prefixes below are suggestions.
For every link, connect producer `m_*` to consumer `s_*`. Only `tready`
travels backward. For example, skid `s_tready` drives `gb_tready`, which
connects to gearbox `m_tready`. The top level gates transfers into and out
of the book using the [validity rules](#sequence-and-status).

| Producer | Bundle | Consumer | Payload |
| --- | --- | --- | --- |
| `axis_gearbox_8_to_64` | `gb_*` | `axis_skid_buffer` | Ethernet beat |
| `axis_skid_buffer` | `skid_*` | `eth_ipv4_udp_parser` | Ethernet beat |
| `eth_ipv4_udp_parser` | `udp_*` | `itch_pipeline` | UDP payload beat |
| `itch_pipeline` | `event_*` | `stock_locate_filter` | Decoded event |
| `stock_locate_filter` | `filtered_valid/ready`, `book_*` | `order_book` via validity gate | Selected event |

A **beat** carries `tdata[63:0]`, `tkeep[7:0]` and `tlast` alongside
`tvalid` and `tready`. Lane 0 carries the earliest byte. Input frames
start at the destination MAC and omit preamble, SFD and FCS. Use untagged
Ethernet, IPv4 with a 20-byte header and UDP. Strip padding before this
interface. The parser checks the declared lengths against the frame boundary.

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
This table assumes a healthy book. During a fault, the top level keeps
the filter output ready and discards matching events too.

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

The MoldUDP64 framer expects sequence 1 after reset. It advances once per
complete message, including other stocks. A mismatched packet is dropped
without advancing the expected sequence. This includes duplicates and
out-of-order packets. The missing range could contain a Delete or Replace
for the selected stock, regardless of the next packet's contents.

- `pkg_lost` pulses for one cycle when the framer detects a mismatch.
- `framing_error` combines the parser and MoldUDP64 framing error pulses.
- `decode_error` pulses on the first invalid beat of a supported message.
- `m_status_stable` reports only local order book health.
- `book_valid` falls in the same cycle as any reported fault and stays low until
  reset. Invalidate cached quotes immediately, even when no BBO transfers.
- While invalid, continue draining the input and block new book updates.
  An operation already accepted can finish internally. Suppress its result
  unless the quote was already offered and stalled.
- A stalled offer keeps `m_tvalid` and its payload stable through handshake.
  Keep accepting transfers and discard any with `book_valid = 0`. The live
  flag is independent of the stalled payload.

```systemverilog
assign use_bbo = m_tvalid && m_tready && book_valid;
```

### Reset contract

Drive `rst_n` low across at least one rising edge at the standalone core.
Keep the source idle during reset even if `s_tready` is high. Restart on
the first byte of a new frame. A reset cancels a stalled quote, including
one preserved through a feed fault. Both `m_tvalid` and `book_valid`
are masked while reset is low. Registered diagnostics can retain their
previous value until the first reset edge.

The [board wrapper](reset-audit.md) stretches a button press or loss of
lock through three clock edges following the last release. The core
invalidates all 128 slots by clearing their tags. On release the empty
book is ready for a clean stream starting at sequence 1. After a loss,
replay from that starting point and wait for catch-up before using live
quotes. The core has no automatic feed recovery, catch-up indicator or silence timeout.
It cannot detect a missing final packet without later sequence evidence.

### Malformed input

| Stage | Invalidates the book | Ignored without a fault |
| --- | --- | --- |
| Ethernet / IPv4 / UDP | Selected port with incomplete UDP header, empty payload, first fragment with more fragments, inconsistent IP/UDP lengths or actual byte count | Other ports, unidentifiable short frames, unsupported IP headers, non-initial fragments |
| MoldUDP64 | Truncated header, length or body, zero message length, missing messages or trailing bytes | Correctly sequenced header-only heartbeat and end-of-session packets |
| ITCH | A/F/E/C/X/D/U length or beat format error, A/F side other than B or S | Unimplemented message types |

The decoder checks supported types before filtering by stock. Even a bad
message for another stock invalidates the book. A properly framed but
malformed Replace advances the Mold sequence and can leave `pkg_lost` low.
The decoder must independently report the failure and suppress the event.

The pipeline streams messages without packet rollback. A later error can
invalidate earlier results but cannot retract a completed transfer. Error
signals identify detection events, not a count of bad packets. Checksums,
session identity and full ITCH field validation are outside this scope.

## Integration checks

Run from the repository root. The eight targets in `make -C tb all`
include the filter. The top-level simulations are separate targets.

| Command | Acceptance criteria |
| --- | --- |
| `make -C tb filter` | All eight valid/match/ready combinations, payload checks and a synthetic 128-sample stall pass. |
| `make -C tb lint_top` | Resolve missing pins, undeclared nets, width errors and undriven signals before simulation. |
| `make -C tb top` | Four frames produce ten BBO transfers against the independent [reference model](../tb/order_book_model.hpp). |
| `make -C tb top_params` | Repeat with UDP port 45113 and locate 32769. Only bit 15 changes in each parameter, exposing truncated or unconnected overrides. |
| `make -C tb random` | Check 10,000 target events plus drain deletes against the model with mixed stocks, 1–12 messages per frame, collision pressure, input gaps and BBO stalls. Override with `SEED=42`. |
| `make -C tb validity` | Check sequence gaps, late Replace, duplicates, stalled and in-flight quotes, local rejection, single-edge reset of a stalled quote, malformed input and harmless traffic. Monitor book handshakes, error classes and BBO transfers. |
| `make -C tb reset_sweep` | Inject reset and loss of lock throughout both replay profiles. Check release, restart, byte sequence, stalls, quotes and sticky faults. |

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
