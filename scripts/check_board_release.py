"""Validate the December 28 board session and reproduce the measured timeline."""
import argparse
import csv
from hashlib import sha256
from io import StringIO

from build_replay import frames
from check_replay import ROOT, samples, verify
from plot_perf import BLUE, INK, LIGHT, RUST, Figure, IMAGES

ARCHIVE = ROOT / "docs/data/ax7103b/2026-12-28-reset"
CAPTURES = ARCHIVE / "captures"
NAMES = ("normal", "gap", "gap-restart")


def require(test, reason):
    if not test:
        raise ValueError(reason)


def read_capture(name, writer):
    path = CAPTURES / (name + ".ila")
    profile = "normal" if name == "normal" else "gap"
    verify(profile, path)
    rows = list(samples(path))
    expected = frames(profile)
    events = []
    quotes = []
    losses = []
    data = bytearray()
    stalled = 0
    for i, r in enumerate(rows):
        require(r["Sample in Window"] == r["Sample in Buffer"] == i, f"{name} index {i}")
        require(r["core_rst_n"] and r["stable"] and not r["decode_error"]
                and not r["framing_error"], f"{name} unexpected fault at {i}")
        if i < 128:
            require(r["book_valid"] and not any(r[k] for k in
                    ("rx_valid", "rx_last", "bbo_valid", "bid_valid", "ask_valid", "sent", "pkg_lost")),
                    f"{name} pre-trigger state at {i}")
        if r["rx_valid"]:
            if not r["rx_ready"]:
                stalled += 1
            else:
                if not data:
                    first = i
                data.append(r["rx_data"])
                if r["rx_last"]:
                    require(len(events) < len(expected) and data == expected[len(events)],
                            f"{name} wrong frame ending at {i}")
                    # Fixed headers and one ITCH message per datagram in this fixture.
                    seq = int.from_bytes(data[52:60], "big")
                    events.append([name, len(events)+1, seq, chr(data[64]), first, i, len(data), stalled])
                    data.clear()
                    stalled = 0
        if r["pkg_lost"]:
            losses.append(i)
        require(bool(r["book_valid"]) == (not losses), f"{name} invalid trust at {i}")
        if r["bbo_valid"]:
            require(r["book_valid"], f"{name} untrusted BBO at {i}")
            quotes.append(i)
    require(len(events) == 9 and not data and not stalled, f"{name} incomplete input")
    require(losses == ([] if profile == "normal" else [953, 1054]), f"{name} loss samples")
    require(len(quotes) == (9 if profile == "normal" else 5), f"{name} BBO count")
    # Each trusted quote here corresponds to a consecutive prefix of the nine orders.
    for j, event in enumerate(events):
        values = [""] * 5
        if j < len(quotes):
            t = quotes[j]
            r = rows[t]
            values = [t, r["bid_share"], r["bid_price"], r["ask_share"] if r["ask_valid"] else "",
                      r["ask_price"] if r["ask_valid"] else ""]
        writer.writerow(event + values)
    print(f"{name}: 9 frames, {sum(e[6] for e in events)} bytes, "
          f"{sum(e[7] for e in events)} stalls, {len(quotes)} quotes, losses {losses}")
    return rows, quotes, losses


def timeline(runs):
    fig = Figure("BBO transfers and book validity across three ILA captures",
                 "Two separate gap runs have identical samples. The book loses validity "
                 "at 953 in each run. The axis skips part of the idle tail.", 292)
    x = lambda i: 142 + (i - 128) * 0.478
    fig.dot(146, 19, BLUE, 5)
    fig.text(160, 25, "BBO transfer", 18)
    fig.line(312, 19, 345, 19, INK, 1.8)
    fig.text(354, 25, "Valid book", 18)
    fig.line(498, 19, 532, 19, RUST, 2, "6 4")
    fig.text(541, 25, "Invalid book", 18)
    fig.text(741, 25, "Sequence mismatch", 18)

    def cross(a, b):
        for sign in (-1, 1):
            fig.line(a-5, b+5*sign, a+5, b-5*sign, RUST, 2.5)
    cross(725, 19)

    quotes = runs[0][1]
    for i in (quotes[0], quotes[4], quotes[-1]):
        fig.text(x(i), 59, i, 17, "middle", BLUE, bold=True)
        fig.line(x(i), 65, x(i), 75, BLUE, 1)
    for t in (128, 400, 700, 1000, 1300, 1500):
        fig.line(x(t), 75, x(t), 227, LIGHT, .85, "3 5")
        fig.text(x(t), 253, f"{t:,}", 17, "middle")
    for j, (_, bbo, losses) in enumerate(runs):
        y = 83 + j * 59
        fig.text(124, y+6, ("Normal", "Gap", "Gap restart")[j], 19, "end")
        end = x(losses[0]) if losses else 825
        fig.line(x(128), y, end, y, INK, 1.7)
        if losses:
            fig.line(end, y, 825, y, RUST, 2, "6 4")
        fig.line(847, y, 910, y, RUST if losses else INK, 1.8, "6 4" if losses else "")
        for a in (830, 838):
            fig.line(a-3, y+6, a+3, y-6, INK, 1.25)
        for i in bbo:
            fig.dot(x(i), y, BLUE, 5.5)
        for i in losses:
            cross(x(i), y)
            if j == 1:
                fig.text(x(i), y-14, i, 17, "middle", RUST, bold=True)
    fig.line(142, 227, 825, 227)
    fig.line(847, 227, 910, 227)
    for a in (830, 838):
        fig.line(a-3, 233, a+3, 221)
    fig.text(910, 253, "4,095", 17, "middle")
    fig.text(526, 285, "ILA sample index", 19, "middle")
    return "\n".join(fig.parts + ["</svg>", ""]).encode()


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("--write", action="store_true", help="regenerate only the CSV and SVG")
    args = cli.parse_args()
    for entry in (CAPTURES / "SHA256SUMS").read_text().splitlines():
        digest, filename = entry.split()
        require(sha256((CAPTURES / filename).read_bytes()).hexdigest() == digest, filename)
    table = StringIO()
    writer = csv.writer(table, lineterminator="\n")
    writer.writerow("capture,frame,sequence,itch,first_accepted,last_accepted,bytes,stalls,"
                    "bbo_sample,bid_shares,bid_price,ask_shares,ask_price".split(","))
    runs = [read_capture(name, writer) for name in NAMES]
    require(runs[1][0] == runs[2][0], "Gap and restart probe values differ")
    for path, data in [(ARCHIVE / "events.csv", table.getvalue().encode("ascii")),
                       (IMAGES / "reset-replay.svg", timeline(runs))]:
        if args.write:
            path.write_bytes(data)
        else:
            require(path.read_text(encoding="utf-8") == data.decode("utf-8"), f"Stale output {path}")
    print("[PASS] All 4,096 samples agree between gap and restart, including pre-trigger data")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, KeyError) as exc:
        raise SystemExit(f"[FAIL] {exc}")
