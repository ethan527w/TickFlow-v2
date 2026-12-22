"""Check the archived AX7103B capture and draw the two report figures (Python 3.9+)."""
import csv
import hashlib
import re
from pathlib import Path
from zipfile import ZipFile

from plot_perf import Figure, IMAGES, INK, ROOT

RUN = ROOT / "docs/data/ax7103b/2026-12-21-single-add"
# Seaborn colorblind6. Each signal and delay component also has a position label.
BLUE, GREEN, RED = "#0173B2", "#029E73", "#D55E00"
GRAY = "#9EAEB9"


def check(condition, message):
    if not condition:
        raise ValueError(message)


def capture():
    for line in (RUN / "SHA256SUMS").read_text().splitlines():
        digest, name = line.split()
        check(hashlib.sha256((RUN / name).read_bytes()).hexdigest() == digest, name)
    with ZipFile(RUN / "single-add.ila") as archive:
        for ext in ("csv", "vcd"):
            check(archive.read("waveform." + ext) == (RUN / ("single-add." + ext)).read_bytes(),
                  "Export differs from ILA archive: " + ext)
    with (RUN / "single-add.csv").open(newline="") as f:
        reader = csv.DictReader(f)
        radix = next(reader)
        rows = [{k.split("[")[0]: int(v, 16 if radix[k] == "HEX" else 10)
                 for k, v in row.items()} for row in reader]
    check([r["Sample in Buffer"] for r in rows] == list(range(1024)), "Sample sequence")
    highs = lambda k: [i for i, r in enumerate(rows) if r[k]]
    for key in ("rx_ready", "book_valid", "core_rst_n", "stable"):
        check(len(highs(key)) == len(rows), key)
    for key in ("decode_error", "framing_error", "pkg_lost", "ask_valid"):
        check(not highs(key), key)
    rx = [i for i, r in enumerate(rows) if r["rx_ready"] and r["rx_valid"]]
    check(rx == list(range(128, 228)), "Unexpected frame boundaries or stalls")
    check(highs("TRIGGER") == highs("first_fire") == [rx[0]], "Trigger")
    check(highs("rx_last") == [rx[-1]] and highs("sent") == list(range(228, 1024)), "TLAST")
    # Independently specified bytes, in wire order, for the single Add fixture.
    expected = bytes.fromhex(
        "01005e010101 020000000001 0800 4500 0056 0001 4000 4011 8892 c0000201 ef010101"
        " d431 3039 0042 0000 54455354303030303031 0000000000000001 0001 0024"
        " 41 0001 0000 000000000001 0000000000000007 42 00000064 5445535420202020 00002710")
    check(bytes(rows[i]["rx_data"] for i in rx) == expected, "Frame bytes")
    check(highs("bid_valid") == list(range(243, 1024)), "Bid indication")
    check(highs("bbo_valid") == [363], "Expected exactly one BBO at sample 363")
    for i, r in enumerate(rows):
        check((r["bid_price"], r["bid_share"]) == ((10000, 100) if i >= 243 else (0, 0)),
              f"Unexpected bid at sample {i}")
    with (RUN / "simulation.csv").open(newline="") as f:
        sim, = csv.DictReader(f)
    hw = (rx[-1] - rx[0], 363 - rx[0])
    rtl = tuple(int(sim[k]) - int(sim["first_byte"]) for k in ("last_byte", "bbo_fire"))
    check(sim["scenario"] == "single" and hw == rtl, "Simulation and ILA disagree")
    print(f"Verified {len(rows)} samples, {len(rx)} bytes, one BBO, RTL/ILA +{hw[1]} cycles")
    return rows


def save(fig, name):
    colors = ((BLUE, "#69C9FD"), (GREEN, "#6CD9AF"), (RED, "#FFAA77"))
    dark = "".join(f'[stroke="{a}"]{{stroke:{b}}}[fill="{a}"]{{fill:{b}}}' for a, b in colors)
    fig.parts.append("<style>@media (prefers-color-scheme:dark){" + dark + "}</style>")
    (IMAGES / f"hardware-{name}.svg").write_bytes(
        "\n".join(fig.parts + ["</svg>", ""]).encode())


def waveform(rows):
    f = Figure("First byte to BBO transfer", "Selected ILA samples 100 to 390. "
               "The bid appears at 243. The only output handshake occurs at 363.", 391)
    x = lambda i: 148 + (i - 100) * 2.65
    for i in (128, 227, 243, 363):
        f.line(x(i), 34 if i in (128, 363) else (61 if i == 227 else 169),
               x(i), 337, GRAY, 1, "4 4")
    left, right = x(128), x(363)
    mid = (left + right) / 2
    for start, stop in ((left, mid - 102), (right, mid + 102)):
        f.line(start, 19, stop, 19)
        f.line(start, 12, start, 27)
    f.text(mid, 25, "235 cycles  /  4.70 µs", 21, "middle", bold=True)
    for a, b, label in [(128, 227, "99 cycles"), (227, 363, "136 cycles")]:
        f.line(x(a), 58, x(b), 58, GRAY)
        f.line(x(a), 53, x(a), 63)
        f.line(x(b), 53, x(b), 63)
        f.text((x(a)+x(b))/2, 51, label, 17, "middle")
    for j, (key, color) in enumerate([("first_fire", BLUE), ("rx_valid", BLUE),
                                      ("rx_last", BLUE), ("bid_valid", GREEN),
                                      ("bid_price", GREEN), ("bid_share", GREEN),
                                      ("bbo_valid", RED)]):
        y = 92 + 37*j
        f.text(126, y + 6, key, 17, "end", mono=True)
        first = 100
        for i in range(101, 391):
            if i < 390 and rows[i][key] == rows[first][key]:
                continue
            a, b, value = x(first), x(i), rows[first][key]
            if key in ("bid_price", "bid_share"):
                for sign in (-1, 1):
                    f.line(a + 5, y + sign*11, b - 5, y + sign*11, color, 1.65)
                    f.line(a, y, a + 5, y + sign*11, color, 1.65)
                    f.line(b - 5, y + sign*11, b, y, color, 1.65)
                f.text((a+b)/2, y+5.5, f"{value:,}", 16, "middle", mono=True)
            else:
                offset = -10 if value else 10
                f.line(a, y + offset, b, y + offset, color, 2.4)
                if first > 100:
                    f.line(a, y - 10, a, y + 10, color, 2.4)
            first = i
    f.text((x(243)+right)/2, 208, "120 cycles before transfer", 17, "middle")
    f.line(x(100), 337, x(390), 337)
    for i in (100, 128, 180, 227, 243, 300, 363, 390):
        f.line(x(i), 337, x(i), 343)
        f.text(x(i), 361, i, 17, "middle", bold=i in (128, 227, 243, 363))
    f.text(x(245), 385, "ILA sample index", 19, "middle")
    save(f, "waveform")


def delay_path():
    report = (RUN / "implementation.txt").read_text()
    start = report.rindex("match_idx_reg[0]_rep__5/C")
    path = report[start:report.index("order_table_reg[9][price][13]/CE", start)]
    cells = [float(v) for v in re.findall(r"\(Prop_[^)]+\)\s+([\d.]+)", path)]
    nets = [float(v) for v in re.findall(r"net \(fo=\d+, routed\)\s+([\d.]+)", path)]
    sites = [(int(x), int(y)) for x, y in re.findall(r"SLICE_X(\d+)Y(\d+)", path)]
    check(len(cells) == len(nets) == 19 and len(sites) == 20, "Critical path length")
    check(abs(sum(cells+nets) - 17.397) < .005 and nets[-1] == 3.410, "Path delay")
    f = Figure("Worst setup path at 50 MHz", "Cell and net delays by stage. "
               "The last connection runs from X15Y152 to X81Y83 and takes 3.410 ns.", 353)
    f.text(12, 22, "(a)   Delay per stage", 21, bold=True)
    f.text(550, 22, "(b)   Slice locations", 21, bold=True)
    for x0, label, color in [(64, "Cell", BLUE), (163, "Net", GREEN), (251, "Final net", RED)]:
        f.line(x0, 52, x0+20, 52, color, 10)
        f.text(x0+29, 58, label, 18)
    y = lambda d: 295 - 55*d
    for tick in range(5):
        f.line(57, y(tick), 509, y(tick), GRAY if tick else INK, .8)
        f.text(45, y(tick)+6, tick, 17, "end")
    f.text(12, 57, "ns", 18)
    for i, (cell, net) in enumerate(zip(cells, nets)):
        xx = 72 + i*23.4
        f.line(xx, y(0), xx, y(cell), BLUE, 15)
        if net:
            f.line(xx, y(cell), xx, y(cell+net), RED if i == 18 else GREEN, 15)
        if i % 2 == 0:
            f.text(xx, 316, i, 17, "middle")
    f.text(473, 172, "3.410 ns", 18, "end", bold=True)
    f.text(279, 344, "Stage index (0 = launch register)", 18, "middle")
    xy = lambda x, y: (598 + 3.45*x, 295 - 1.93*(y-75))
    for v in (0, 20, 40, 60, 80):
        xx, yy = xy(v, 75)
        f.line(xx, 295, xx, 300)
        f.text(xx, 316, v, 17, "middle")
    for v in (80, 120, 160, 200):
        xx, yy = xy(0, v)
        f.text(585, yy+5, v, 17, "end")
        f.line(xx, yy, 910, yy, GRAY, .8, "3 5")
    f.line(598, 45, 598, 295)
    f.line(598, 295, 910, 295)
    f.text(565, 41, "Y", 17)
    f.text(754, 344, "Slice X", 18, "middle")
    points = [xy(*p) for p in sites]
    for i, (a, b) in enumerate(zip(points, points[1:])):
        f.line(*a, *b, RED if i == 18 else BLUE, 2.4)
    for pt in points[:-2]:
        f.dot(*pt, BLUE, 3.6)
    for pt in points[-2:]:
        f.dot(*pt, RED, 4.6)
    f.text(658, 89, "Launch", 17, "end")
    f.text(645, 121, "18", 17, "end", bold=True)
    f.text(903, 239, "Price CE", 18, "end")
    f.line(877, 244, 877, 271, GRAY)
    save(f, "path")


if __name__ == "__main__":
    waveform(capture())
    delay_path()
