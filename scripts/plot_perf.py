"""Regenerate the three Markdown figures from make -C tb perf (Python 3.9+)."""

import csv
from pathlib import Path
from statistics import mean
from xml.sax.saxutils import escape

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / "tb/obj_perf/perf.csv"
IMAGES = ROOT / "docs/images"
INK, MUTED, GRID = "#132c43", "#466078", "#dce5ec"
TEAL, ORANGE = "#00786f", "#bb4a14"
LABELS = {"single": "Single Add", "distinct": "Distinct slots", "slot7": "Same slot"}


def read_runs():
    runs = {name: [] for name in LABELS}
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


class Chart:
    def __init__(self, title, height):
        self.parts = [
            f'<svg xmlns="http://www.w3.org/2000/svg" width="960" height="{height}" '
            f'viewBox="0 0 960 {height}" font-family="Arial, Liberation Sans, sans-serif">',
            f'<title>{escape(title)}</title>',
            '<rect width="100%" height="100%" fill="#f7fafc"/>',
        ]
        self.text(30, 40, title, 23, bold=True)

    def text(self, x, y, value, size=17, color=INK, anchor="start", bold=False):
        self.parts.append(
            f'<text x="{x:.2f}" y="{y}" text-anchor="{anchor}" fill="{color}" '
            f'font-size="{size}" font-weight="{700 if bold else 400}">{escape(value)}</text>'
        )

    def bar(self, x, y, width, height, color):
        self.parts.append(f'<rect x="{x:.2f}" y="{y}" width="{width:.2f}" '
                          f'height="{height}" fill="{color}"/>')

    def save(self, name):
        (IMAGES / f"perf-{name}.svg").write_bytes(
            "\n".join(self.parts + ["</svg>", ""]).encode("utf-8")
        )


def breakdown(runs):
    c = Chart("Mean latency from first byte to BBO valid (cycles)", 283)
    colors = ("#b7d6ec", "#526f92", "#103f5c")
    for x, label, color in zip((30, 248, 600),
                               ("First to last byte", "Last byte to book acceptance", "Book to BBO valid"),
                               colors):
        c.bar(x, 63, 16, 16, color)
        c.text(x + 24, 77, label, color=MUTED)

    scale = 671 / max(mean(r["first_to_valid"] for r in rows) for rows in runs.values())
    for i, (name, rows) in enumerate(runs.items()):
        x, y = 173, 103 + i * 59
        c.text(30, y + 26, LABELS[name], bold=True)
        edges = ("first_byte", "last_byte", "book_accept", "bbo_valid")
        for j, color in enumerate(colors):
            cycles = mean(r[edges[j + 1]] - r[edges[j]] for r in rows)
            width = cycles * scale
            c.bar(x, y, width, 40, color)
            label = f"{cycles:.2f}".rstrip("0").rstrip(".")
            if width < 55:
                c.text(x + width / 2, y - 4, label, 15, MUTED, "middle")
            else:
                c.text(x + width / 2, y + 26, label, 17, INK if j == 0 else "white", "middle")
            x += width
        total = mean(r["first_to_valid"] for r in rows)
        c.text(x + 12, y + 26, f"{total:.2f}", 18, bold=True)
    c.save("latency")


def book_latency(runs):
    c = Chart("Order book latency across 64 Adds (cycles)", 325)
    width = 645
    for tick in (120, 140, 160, 180, 200):
        y = 66 + (200 - tick) * 2.35
        c.bar(82, y, width, 1, GRID)
        c.text(67, y + 6, str(tick), 16, MUTED, "end")
    for tick in (1, 16, 32, 48, 64):
        c.text(82 + (tick - 1) * width / 63, 277, str(tick), 16, MUTED, "middle")
    c.text(82 + width / 2, 307, "Order in burst", 16, MUTED, "middle")
    for name, color in (("slot7", ORANGE), ("distinct", TEAL)):
        values = [row["book_to_valid"] for row in runs[name]]
        if min(values) < 120 or max(values) > 200:
            raise ValueError("Update the book latency axis for this workload")
        points = [(82 + i * width / 63, 66 + (200 - value) * 2.35)
                  for i, value in enumerate(values)]
        coords = " ".join(f"{x:.2f},{y:.2f}" for x, y in points)
        c.parts.append(f'<polyline points="{coords}" fill="none" stroke="{color}" stroke-width="4"/>')
        x, y = points[-1]
        c.parts.append(f'<circle cx="{x}" cy="{y}" r="5" fill="{color}"/>')
        c.text(x + 16, y + 6, f"{LABELS[name]}  {values[-1]}", 17, color, bold=True)
    c.save("book")


def throughput(runs):
    c = Chart("BBO transfers per 1,000 cycles", 232)
    c.text(30, 71, "Each rate spans 63 intervals between 64 consecutive transfers.", 17, MUTED)
    for i, (name, color) in enumerate((("distinct", TEAL), ("slot7", ORANGE))):
        rows = runs[name]
        gap = (rows[-1]["bbo_fire"] - rows[0]["bbo_fire"]) / (len(rows) - 1)
        rate = 1000 / gap
        y = 98 + i * 63
        c.text(30, y + 27, LABELS[name], bold=True)
        width = 550 * rate / 8
        c.bar(173, y, width, 42, color)
        c.text(173 + width - 13, y + 28, f"{rate:.3f}", 19, "white", "end", True)
        c.text(925, y + 27, f"{gap:g} cycles per BBO", 17, MUTED, "end")
    c.save("throughput")


if __name__ == "__main__":
    data = read_runs()
    IMAGES.mkdir(exist_ok=True)
    breakdown(data)
    book_latency(data)
    throughput(data)
