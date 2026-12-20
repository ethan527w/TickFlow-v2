# TickFlow results

## End-to-end verification

- **20,199/20,199 BBOs** matched the independent C++ model in Verilator 5.050.
- Two seeds covered **20,000 target events** across A/F/E/C/X/D/U, including **4,554 replacements**, plus 199 deletes to empty the book. The filter consumed 4,978 other-stock messages.
- Frames carried 1–12 messages. The source inserted random byte gaps and the consumer applied random and periodic stalls. Order references shared 16 starting slots.

| Seed | Ethernet frames | BBOs checked | Stalled BBO cycles |
| --- | ---: | ---: | ---: |
| `0x5449434B` | 2,043 | 10,123 | 51,242 |
| `42` | 2,028 | 10,076 | 54,747 |

- **7/7 validity scenarios passed** in 9,107 cycles. Cases covered a gap before another stock and a late Replace, duplicate sequence, missing first packet, in-flight BBO, stalled BBO, unknown Delete and reset.
- On a detected mismatch, `book_valid` fell immediately. The book accepted no further events until reset. A stalled snapshot remained stable and transferred once for discard.
- The [validity test](../tb/tb_tickflow_validity.cpp) caught **5/5 injected RTL faults** in temporary copies. These delayed invalidation by one cycle, cleared the fault too early, admitted updates after failure, withdrew a stalled offer or exposed an in-flight result.

## Malformed input

- **18/18 scenarios passed** in the same `validity` target. Six tested UDP/IP headers and lengths, six tested MoldUDP64 framing, five tested ITCH decoding and one checked harmless traffic after reset.
- A 34-byte Replace with a matching Mold length kept `pkg_lost = 0`. The decoder asserted `decode_error` and `book_valid` fell while a BBO was stalled. The consumer discarded that BBO on handshake. No subsequent update entered the book.
- The two randomized runs and Add benchmark passed again with these checks enabled. The benchmark CSV was byte-for-byte unchanged. These measurements cover RTL cycles only.

```bash
make -C tb random validity
make -C tb random SEED=42
```

## Add benchmark

- **129/129 BBOs** matched the independent order book model.
- **RTL simulation** · Verilator 5.050 · One Add per 100-byte frame · Output always ready.
- **Workload** · One isolated Add, then two independent 64-order bursts. Each run starts empty.

## Latency

- A single Add took **234 cycles** from the first accepted byte to BBO availability.
- With collisions, mean burst latency rose **91.58 cycles**. The book took 31.50 extra cycles and the interval from the last byte to book acceptance grew by 60.08 cycles.

![Mean latency split by stage for a single Add, distinct slots and a shared slot. Totals are 234, 384.66 and 476.23 cycles.](images/perf-latency.svg)

## Hash collisions

- Each update scanned **128 slots**. With all references starting at slot 7, lookup grew from 1 to 64 probes.

![Book latency stayed at 130 cycles with distinct slots and rose from 130 to 193 cycles with a shared starting slot.](images/perf-book.svg)

## Throughput

- BBO spacing rose from **132 to 164 cycles** on average. Throughput fell **19.51%**.

![Distinct starting slots delivered 7.576 BBOs per 1,000 cycles. A shared starting slot delivered 6.098.](images/perf-throughput.svg)

[Measurement details](performance.md) · [Benchmark code](../tb/tb_tickflow_perf.cpp)
