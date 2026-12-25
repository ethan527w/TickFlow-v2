"""Build deterministic AX7103B byte and frame-length ROMs. Python 3.9+."""
import argparse
from pathlib import Path
from struct import pack, unpack

OUT = Path(__file__).resolve().parents[1] / "vectors" / "ax7103b"
DEPTH = 1024


def add(ref, side, shares, price):
    return b"A", ref, pack(">cI8sI", side, shares, b"TEST    ", price)


EVENTS = (
    add(7, b"B", 100, 10000),
    add(8, b"S", 200, 10100),
    add(9, b"B", 50, 10050),
    (b"E", 9, pack(">IQ", 20, 9)),
    (b"X", 9, pack(">I", 10)),
    (b"U", 9, pack(">QII", 10, 80, 10080)),
    (b"D", 10, b""),
    add(11, b"B", 30, 10020),
    add(12, b"B", 90, 10080),
)


def frame(seq, event):
    kind, ref, fields = event
    itch = pack(">cHH6sQ", kind, 1, 0, (1).to_bytes(6, "big"), ref) + fields
    mold = pack(">10sQHH", b"TEST000001", seq, 1, len(itch)) + itch
    udp = pack(">HHHH", 54321, 12345, 8 + len(mold), 0) + mold
    ip = pack(">BBHHHBBHII", 0x45, 0, 20 + len(udp), 1, 0x4000, 64, 17, 0,
              0xc0000201, 0xef010101)
    total = sum(unpack(">10H", ip))
    while total >> 16:
        total = (total & 0xffff) + (total >> 16)
    ip = ip[:10] + pack(">H", total ^ 0xffff) + ip[12:]
    # Input begins at the destination MAC and omits preamble and FCS.
    return bytes.fromhex("01005e010101 020000000001 0800") + ip + udp


def frames(profile):
    # One ITCH message per frame. The last two messages remain valid Adds.
    return [frame(i + int(profile == "gap" and i >= 8), event)
            for i, event in enumerate(EVENTS, start=1)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="fail on stale ROMs without rewriting")
    args = parser.parse_args()
    for name in ("normal", "gap"):
        packets = frames(name)
        data = b"".join(packets)
        if len(packets) != 9 or not all(packets) or len(data) > DEPTH:
            raise ValueError("Check NUM_PACKETS, frame lengths and ROM_DEPTH")
        files = {"packets.mem": "".join(f"{v:02x}\n" for v in data.ljust(DEPTH, b"\0")),
                 "lengths.mem": "".join(f"{len(p):04x}\n" for p in packets)}
        for filename, contents in files.items():
            path = OUT / name / filename
            if args.check:
                if not path.is_file() or path.read_text(encoding="ascii") != contents:
                    raise SystemExit(f"Missing or stale ROM: {path}")
            else:
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(contents.encode("ascii"))
        print(f"{name}: {len(packets)} frames, {len(data)}/{DEPTH} bytes")


if __name__ == "__main__":
    main()
