"""Generate transparent SVG figures for docs/results.md (Python 3.9+)."""

import csv
from math import ceil, hypot
from pathlib import Path
from statistics import mean
from xml.sax.saxutils import escape

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / "tb/obj_perf/perf.csv"
IMAGES = ROOT / "docs/images"
WORKLOADS = {"single": "Single Add", "distinct": "Distinct slots", "slot7": "Shared slot 7"}
BLUE, RUST = "#21628b", "#aa441c"
INK, LIGHT = "#20262b", "#aebac2"
STAGES = (("First to last byte", "#dee8ef"),
          ("Last byte to book acceptance", "#86b4cb"),
          ("Book acceptance to BBO valid", "#245678"))


def read_runs():
    runs = {name: [] for name in WORKLOADS}
    with DATA.open(newline="", encoding="utf-8") as source:
        for row in csv.DictReader(source):
            group = runs[row.pop("scenario")]
            group.append({k: int(v) for k, v in row.items() if v})
    for name, rows in runs.items():
        if len(rows) != (1 if name == "single" else 64):
            raise ValueError(f"Incomplete {name} benchmark")
        for i, row in enumerate(rows):
            if row["first_to_valid"] != row["bbo_valid"] - row["first_byte"]:
                raise ValueError(f"Invalid frame timestamp in {name} at row {i + 1}")
            if row["book_to_valid"] != row["bbo_valid"] - row["book_accept"]:
                raise ValueError(f"Invalid book timestamp in {name} at row {i + 1}")
            if i and row["output_gap"] != row["bbo_fire"] - rows[i - 1]["bbo_fire"]:
                raise ValueError(f"Invalid output interval in {name} at row {i + 1}")
    return runs


class Figure:
    """Text stays selectable. The page or journal supplies the background."""

    def __init__(self, title, description, height):
        self.parts = [
            f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 940 {height}" '
            f'width="940" height="{height}" role="img" aria-labelledby="title desc" '
            'font-family="Times New Roman, Liberation Serif, Times, serif">',
            f'<title id="title">{escape(title)}</title>',
            f'<desc id="desc">{escape(description)}</desc>',
            # Keep labels visible in both GitHub themes without an opaque canvas.
            '<style>@media (prefers-color-scheme:dark){'
            f'[fill="{INK}"]{{fill:#edf1f5}}[stroke="{INK}"]{{stroke:#edf1f5}}'
            f'[fill="{BLUE}"]{{fill:#88c9ee}}[stroke="{BLUE}"]{{stroke:#88c9ee}}'
            f'[fill="{RUST}"]{{fill:#ffad87}}[stroke="{RUST}"]{{stroke:#ffad87}}'
            '}</style>',
        ]

    def text(self, x, y, value, size=20, anchor="start", color=INK, *, bold=False, mono=False):
        font = ' font-family="Consolas, Liberation Mono, monospace"' if mono else ""
        weight = ' font-weight="bold"' if bold else ""
        self.parts.append(f'<text x="{x:.2f}" y="{y:.2f}" font-size="{size}" '
                          f'text-anchor="{anchor}" fill="{color}"{font}{weight}>'
                          f'{escape(str(value))}</text>')

    def line(self, x1, y1, x2, y2, color=INK, width=1.3, dash=""):
        style = f' stroke-dasharray="{dash}"' if dash else ""
        self.parts.append(f'<path d="M{x1:.2f} {y1:.2f}L{x2:.2f} {y2:.2f}" '
                          f'stroke="{color}" stroke-width="{width}"{style}/>')

    def rect(self, x, y, w, h, color):
        self.parts.append(f'<rect x="{x:.2f}" y="{y:.2f}" width="{w:.2f}" height="{h}" '
                          f'fill="{color}" stroke="#364853" stroke-width=".9"/>')

    def dot(self, x, y, color, radius=4):
        self.parts.append(f'<circle cx="{x:.2f}" cy="{y:.2f}" r="{radius}" fill="{color}"/>')

    def arrowhead(self, x, y, dx, dy, color, size=10):
        u, v = dx * size / hypot(dx, dy), dy * size / hypot(dx, dy)
        self.parts.append(f'<path d="M{x:.2f} {y:.2f}l{-u+v*.4:.2f} {-v-u*.4:.2f}'
                          f'l{-v*.8:.2f} {u*.8:.2f}z" fill="{color}"/>')

    def save(self, name):
        (IMAGES / f"perf-{name}.svg").write_bytes(
            "\n".join(self.parts + ["</svg>", ""]).encode("utf-8")
        )


def breakdown(runs):
    c = Figure("End-to-end latency", "Mean cycles per Add, split at the last accepted "
               "byte and book acceptance. Labels on the right give totals.", 280)
    for x, (label, color) in zip((61, 276, 613), STAGES):
        c.rect(x, 10, 21, 14, color)
        c.text(x + 30, 24, label, 19)

    edges = ("first_byte", "last_byte", "book_accept", "bbo_valid")
    maximum = 100 * ceil(max(mean(r["first_to_valid"] for r in v) for v in runs.values()) / 100)
    left, right = 158, 864
    scale = (right - left) / maximum
    c.line(left, 218, right, 218)
    for tick in range(0, maximum + 1, 100):
        x = left + tick * scale
        c.line(x, 218, x, 224)
        c.text(x, 244, tick, 19, "middle")
    c.text((left+right)/2, 273, "Mean latency (cycles)", 21, "middle")
    for i, (name, rows) in enumerate(runs.items()):
        y = 77 + 54*i
        c.text(left - 15, y+7, WORKLOADS[name], 21, "end")
        x = left
        for (a, b), (_, color) in zip(zip(edges, edges[1:]), STAGES):
            value = mean(r[b] - r[a] for r in rows)
            width = value * scale
            c.rect(x, y-17, width, 34, color)
            label = f"{value:.2f}".rstrip("0").rstrip(".")
            if width < 58:
                c.line(x+width/2, y-17, x+width/2, y-24)
                c.text(x+width/2, y-28, label, 18, "middle")
            else:
                ink = "#ffffff" if b == "bbo_valid" else "#101b21"
                c.text(x+width/2, y+6.5, label, 19, "middle", ink)
            x += width
        total = mean(r["first_to_valid"] for r in rows)
        c.text(x+12, y+7, f"{total:.2f}", 20, bold=True)
    c.line(left, 49, left, 218)
    c.save("latency")


def book_latency(runs):
    c = Figure("Order book service time", "Each series contains all 64 Adds. "
               "Markers identify every eighth Add and the initial observation.", 344)
    left, right, bottom = 88, 737, 279

    def x(index):
        return left + (index-1) * (right-left) / 63

    def y(value):
        return bottom - (value-120) * 3.18

    c.line(left, y(200), left, bottom)
    c.line(left, bottom, right, bottom)
    for value in range(120, 201, 20):
        c.line(left-6, y(value), left, y(value))
        c.text(left-14, y(value)+6, value, 19, "end")
    c.parts.append('<g transform="translate(24 152) rotate(-90)">')
    c.text(0, 0, "Book latency (cycles)", 21, "middle")
    c.parts.append("</g>")
    ticks = [1] + list(range(8, 65, 8))
    for index in ticks:
        c.line(x(index), bottom, x(index), bottom+6)
        c.text(x(index), bottom+27, index, 19, "middle")
    c.text((left+right)/2, 336, "Add number in burst", 21, "middle")
    for name, color in (("slot7", RUST), ("distinct", BLUE)):
        values = [r["book_to_valid"] for r in runs[name]]
        if min(values) < 120 or max(values) > 200:
            raise ValueError("Update the book latency axis for this workload")
        points = [(x(i), y(t)) for i, t in enumerate(values, 1)]
        coords = " ".join(f"{a:.2f},{b:.2f}" for a, b in points)
        dash = ' stroke-dasharray="8 4"' if name == "distinct" else ""
        c.parts.append(f'<polyline points="{coords}" fill="none" stroke="{color}" '
                       f'stroke-width="2.6"{dash}/>')
        for idx in ticks:
            a, b = points[idx-1]
            if name == "slot7":
                c.parts.append(f'<path d="M{a:.2f} {b-6:.2f}l6 6 -6 6 -6 -6z" fill="{color}"/>')
            else:
                c.dot(a, b, color, 4.5)
        c.text(right+16, points[-1][1]+6, f"{WORKLOADS[name]} ({values[-1]})", 20, color=color)
    c.save("book")


def throughput(runs):
    c = Figure("BBO transfer times", "Each tick marks one transfer relative to the first "
               "transfer of its burst. Right column gives BBOs per 1,000 cycles.", 240)
    times = {k: [r["bbo_fire"] - runs[k][0]["bbo_fire"] for r in runs[k]]
             for k in ("distinct", "slot7")}
    left, right = 154, 790
    limit = 1000 * ceil(max(t[-1] for t in times.values()) / 1000)

    def x(cycle):
        return left + cycle * (right-left) / limit

    c.line(left, 174, right, 174)
    for n in range(0, limit+1, 2000):
        c.line(x(n), 174, x(n), 180)
        c.text(x(n), 201, f"{n:,}", 19, "middle")
    c.text((left+right)/2, 231, "Cycles since first BBO transfer", 21, "middle")
    c.text(863, 24, "BBOs / 10³ cycles", 18, "middle")
    for name, y, color in (("distinct", 61, BLUE), ("slot7", 137, RUST)):
        series = times[name]
        rate = 1000 * (len(series)-1) / series[-1]
        c.text(left-14, y+7, WORKLOADS[name], 21, "end")
        c.text(863, y+7, f"{rate:.3f}", 22, "middle")
        for cycle in series:
            c.line(x(cycle), y-16, x(cycle), y+16, color, 2)
    start, stop = times["distinct"][-1], times["slot7"][-1]
    if x(stop) - x(start) > 90:
        c.line(x(stop), 45, x(stop), 121, INK, 1, "3 3")
        c.line(x(start), 40, x(stop), 40)
        for n in (start, stop):
            c.line(x(n), 35, x(n), 45)
        c.text(x((start+stop)/2), 26, f"+{stop-start:,} cycles", 18, "middle")
    c.save("throughput")


# Ordered SLICE_X/Y sites from the first max-delay path of the 14 ns run.
# Neighbouring elements can share a slice. Indices below refer to row order.
SITES = (
    ("FDCE", 54, 118),
    ("MUXF7", 76, 112), ("LUT6", 61, 110), ("LUT6", 54, 101),
    ("LUT4", 48, 94), ("CARRY4", 48, 94), ("CARRY4", 48, 95), ("CARRY4", 48, 96),
    ("LUT5", 45, 83), ("LUT6", 45, 82), ("LUT5", 45, 80), ("MUXF7", 45, 80),
    ("LUT6", 44, 83), ("LUT4", 15, 98), ("LUT4", 14, 97),
    ("FDRE", 62, 19),
)


def implementation():
    c = Figure("Order book critical path at 14 ns",
               "Vivado 2023.1. Letters mark the last cell of each group. The site plot "
               "connects consecutive placements, not the physical routing tracks. "
               "The final net to CE contributes 3.032 ns.", 532)
    c.text(228, 26, "(a)  Signal path", 22, "middle")
    c.text(707, 26, "(b)  Slice locations", 22, "middle")
    # Group by the signal names in the routed netlist, without implying
    # additional registers at the intermediate combinational boundaries.
    groups = (
        ("Launch flip-flop (FDCE)", "match_idx_reg[2] / C → Q", 0),
        ("Share selection", "MUXF7 → LUT6 → LUT6", 3),
        ("Comparison", "LUT4 → 3 × CARRY4", 7),
        ("Next-state logic", "LUT5 → LUT6 → LUT5 → MUXF7", 11),
        ("Write-enable logic", "LUT6 → LUT4 → LUT4", 14),
        ("Capture flip-flop (FDRE)", "order_table_reg[37][price][17] / CE", 15),
    )
    for i, (name, cells, _) in enumerate(groups):
        y = 71 + 79*i
        color = RUST if i == 5 else BLUE
        c.text(34, y+7, chr(65+i), 20, "middle", color, bold=True)
        c.text(80, y-3, name, 21)
        c.text(80, y+20, cells, 17, mono=i in (0, 5))
        if i:
            c.line(34, y-63, 34, y-16, color, 1.6)
            c.arrowhead(34, y-14, 0, 1, color)

    def x(n):
        return 537 + (n-10)*5

    def y(n):
        return 463 - (n-10)*3.55

    c.line(x(10), y(125), x(10), y(10))
    c.line(x(10), y(10), x(85), y(10))
    for n in range(20, 81, 20):
        c.line(x(n), y(10), x(n), y(10)+6)
        c.text(x(n), y(10)+26, n, 18, "middle")
    for n in range(20, 121, 20):
        c.line(x(10)-6, y(n), x(10), y(n))
        c.text(x(10)-12, y(n)+6, n, 18, "end")
    c.text(724, 519, "Slice X", 20, "middle")
    c.parts.append('<g transform="translate(478 259) rotate(-90)">')
    c.text(0, 0, "Slice Y", 20, "middle")
    c.parts.append("</g>")
    sites = [(x(sx), y(sy)) for _, sx, sy in SITES]
    for i, ((a, b), (u, v)) in enumerate(zip(sites, sites[1:]), 1):
        color = RUST if i == len(sites)-1 else BLUE
        c.line(a, b, u, v, color, 2.2)
        if hypot(u-a, v-b) > 38:
            c.arrowhead(a+.62*(u-a), b+.62*(v-b), u-a, v-b, color, 11)
    for a, b in sites:
        c.dot(a, b, BLUE, 3.4)
    offsets = ((0, -12), (18, 10), (-19, -4), (18, 12), (1, -15), (17, 8))
    for i, ((_, _, end), (dx, dy)) in enumerate(zip(groups, offsets)):
        a, b = sites[end]
        color = RUST if i == 5 else BLUE
        c.dot(a, b, color, 5)
        c.text(a+dx, b+dy, chr(65+i), 20, "middle", color, bold=True)
    c.text(741, 315, "Final net", 18, color=RUST)
    c.text(741, 337, "3.032 ns", 19, color=RUST)
    c.save("implementation")


if __name__ == "__main__":
    data = read_runs()
    IMAGES.mkdir(exist_ok=True)
    breakdown(data)
    book_latency(data)
    throughput(data)
    implementation()
