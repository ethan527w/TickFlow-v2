"""Reconstruct transfers from the December 22 ILA archives and plot the measured data."""
import csv
import hashlib
from itertools import groupby
from zipfile import ZipFile

from check_replay import ROOT, samples
from plot_perf import Figure, IMAGES, INK

RUN = ROOT / "docs/data/ax7103b/2026-12-22-replay"
BLUE, TEAL, RUST, GUIDE = "#006BA4", "#00846B", "#C44915", "#A2B2BD"
NAMES = {"A": "Add", "E": "Execute", "X": "Cancel", "U": "Replace", "D": "Delete"}


def read(profile):
    folder = RUN / profile
    for entry in (folder / "SHA256SUMS").read_text().splitlines():
        digest, name = entry.split()
        if hashlib.sha256((folder / name).read_bytes()).hexdigest() != digest:
            raise ValueError(f"Checksum mismatch in {name}")
    with ZipFile(folder / f"{profile}.ila") as z:
        for ext in ("csv", "vcd"):
            if z.read(f"waveform.{ext}") != (folder / f"{profile}.{ext}").read_bytes():
                raise ValueError(f"Archive mismatch in {profile}.{ext}")
    rows = list(samples(folder / f"{profile}.csv"))
    if len(rows) != 4096 or any(i != r["Sample in Window"] for i, r in enumerate(rows)):
        raise ValueError("Expected one complete ILA window")
    if [i for i, r in enumerate(rows) if r["first_fire"]] != [128]:
        raise ValueError("Unexpected trigger alignment")
    frames, bbo, busy = [], [], []
    payload = bytearray()
    for i, r in enumerate(rows):
        if r["rx_valid"]:
            busy.append(i)
            if r["rx_ready"]:
                payload.append(r["rx_data"])
                if r["rx_last"]:
                    # These fixtures use one message, no VLAN and a 20-byte IPv4 header.
                    if payload[60:62] != b"\x00\x01" or len(payload) != 64 + int.from_bytes(payload[62:64], "big"):
                        raise ValueError("Unexpected MoldUDP64 layout")
                    frames.append((int.from_bytes(payload[52:60], "big"), chr(payload[64]), busy))
                    busy, payload = [], bytearray()
        if r["bbo_valid"]:
            if not r["book_valid"]:
                raise ValueError("Untrusted transfer")
            bbo.append(i)
    if busy or len(frames) != 9 or len(bbo) != (9 if profile == "normal" else 5):
        raise ValueError("Unexpected frame or BBO count")
    return rows, frames, bbo


def save(fig, name):
    palette = [(BLUE, "#83CFFF"), (TEAL, "#60D9B9"), (RUST, "#FFA879")]
    style = "".join(f'[fill="{a}"]{{fill:{b}}}[stroke="{a}"]{{stroke:{b}}}' for a, b in palette)
    fig.parts.append("<style>@media (prefers-color-scheme:dark){" + style + "}</style>")
    (IMAGES / f"replay-{name}.svg").write_bytes(
        "\n".join(fig.parts + ["</svg>", ""]).encode("utf-8"))


def timeline(normal):
    rows, frames, bbo = normal
    f = Figure("Nine frames and their quotes", "Each row shows input transfer, "
               "backpressure and the corresponding BBO sample. The last three frames stall.", 404)
    x = lambda t: 150 + (t - 100) * .405
    for pos, name, color, width in [(16, "Accepted bytes", BLUE, 10),
                                    (204, "Input stall", RUST, 10),
                                    (360, "Last byte to BBO", TEAL, 2)]:
        f.line(pos, 17, pos + 24, 17, color, width)
        if color == TEAL:
            f.dot(pos+24, 17, TEAL, 5)
        f.text(pos+35, 23, name, 18)
    f.text(926, 23, "Best bid  (qty @ raw price)", 18, "end", bold=True)
    f.line(12, 37, 928, 37, GUIDE, .8)
    for t in [128, 400, 600, 800, 1000, 1200, 1421]:
        f.line(x(t), 44, x(t), 350, GUIDE, .8, "3 5")
        f.text(x(t), 370, t, 17, "middle")
    for n, ((seq, kind, busy), quote) in enumerate(zip(frames, bbo)):
        y = 57 + 34*n
        r = rows[quote]
        f.text(14, y+6, seq, 18, bold=True)
        label = NAMES[kind] if kind != "A" else ("Add buy" if n != 1 else "Add sell")
        f.text(44, y+6, label, 18)
        for ok, indices in groupby(busy, key=lambda i: rows[i]["rx_ready"]):
            span = list(indices)
            f.line(x(span[0]), y, x(span[-1]+1), y, BLUE if ok else RUST, 12)
        f.line(x(busy[-1]+1), y, x(quote), y, TEAL, 2)
        f.dot(x(quote), y, TEAL, 5.2)
        f.text(x(quote)+11, y+6, quote, 17, bold=True)
        f.text(925, y+6, f"{r['bid_share']:3} @ {r['bid_price']:,}", 17, "end", mono=True)
    f.line(x(100), 350, x(1480), 350)
    f.text(x(790), 396, "ILA sample index", 19, "middle")
    save(f, "timeline")


def gap_detail(normal, gap):
    rows, _, bbo = gap
    loss = [i for i, r in enumerate(rows) if r["pkg_lost"]]
    if loss != [953, 1054] or any(r["book_valid"] for r in rows[953:]):
        raise ValueError("Recheck gap annotations")
    stop, missed = loss[0], normal[2][len(bbo)]
    f = Figure("Output stops on the first sequence mismatch",
               "The gap trace loses validity at 953. The normal run transfers "
               "the replacement at 1025. The gap run retains raw bid fields but transfers nothing.", 348)
    x = lambda t: 201 + (t - 865)*3.13
    for t, label in [(bbo[-1], "Cancel"), (stop, "Seq. 9"), (missed, "Replace"), (loss[1], "Seq. 10")]:
        f.text(x(t), 20, label, 17, "middle", RUST if t in loss else INK, bold=True)
        f.line(x(t), 30, x(t), 251, GUIDE, 1, "4 4")
    for i, (src, key, name, color) in enumerate([
            (normal[0], "bbo_valid", "Normal BBO", BLUE),
            (rows, "bbo_valid", "Gap BBO", TEAL),
            (rows, "pkg_lost", "pkg_lost", RUST),
            (rows, "book_valid", "book_valid", TEAL),
            (rows, "bid_valid", "bid_valid", BLUE)]):
        y = 54 + i*45
        f.text(180, y+6, name, 18, "end", mono=i > 1, bold=i < 2)
        a = 865
        for t in range(866, 1091):
            if t == 1090 or src[t][key] != src[a][key]:
                yy = y - 11 if src[a][key] else y + 11
                f.line(x(a), yy, x(t), yy, color, 2.6)
                if t < 1090:
                    f.line(x(t), y-11, x(t), y+11, color, 2.6)
                a = t
    f.line(x(865), 120, x(1090), 120, GUIDE, .7)
    mid = (x(stop)+x(missed))/2
    for a, b in [(x(stop), mid-52), (x(missed), mid+52)]:
        f.line(a, 87, b, 87, INK, 1)
        f.line(a, 82, a, 92, INK)
    f.text(mid, 93, f"{missed-stop} cycles", 17, "middle", bold=True)
    f.text(180, 275, "Raw bid", 18, "end")
    v = rows[stop]
    start = next(i for i, r in enumerate(rows) if r["bid_price"] == v["bid_price"]
                 and r["bid_share"] == v["bid_share"])
    f.line(x(start), 269, x(1090), 269, BLUE, 1.3)
    f.dot(x(start), 269, BLUE, 3.5)
    f.text(x(start)+9, 264, f"{v['bid_share']} @ {v['bid_price']:,} from sample {start}", 16)
    f.line(x(865), 289, x(1090), 289)
    for t in [865, 891, 953, 1025, 1054, 1090]:
        f.line(x(t), 289, x(t), 295)
        f.text(x(t), 313, t, 17, "middle", bold=t in loss)
    f.text(x(977), 341, "ILA sample index", 19, "middle")
    save(f, "gap")


def export(profile, capture):
    rows, frames, bbo = capture
    with (RUN / profile / "events.csv").open("w", encoding="ascii", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow("frame,sequence,itch,first_accepted,last_accepted,bytes,stall_cycles,"
                   "bbo_sample,first_to_bbo_cycles,bid_qty,bid_price,ask_qty,ask_price".split(","))
        for i, (seq, kind, busy) in enumerate(frames):
            accepted = [t for t in busy if rows[t]["rx_ready"]]
            line = [i+1, seq, kind, accepted[0], accepted[-1], len(accepted), len(busy)-len(accepted)]
            if i < len(bbo):
                t = bbo[i]
                r = rows[t]
                line += [t, t-accepted[0], r["bid_share"], r["bid_price"]]
                line += [r["ask_share"], r["ask_price"]] if r["ask_valid"] else ["", ""]
            else:
                line += [""]*6
            w.writerow(line)


if __name__ == "__main__":
    normal, gap = read("normal"), read("gap")
    timeline(normal)
    gap_detail(normal, gap)
    export("normal", normal)
    export("gap", gap)
