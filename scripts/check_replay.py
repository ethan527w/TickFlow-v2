"""Compare a native Vivado ILA archive or its CSV export with make -C tb replay."""
import argparse
import csv
from io import StringIO
from pathlib import Path
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]


def samples(path):
    if path.suffix.lower() == ".ila":
        with ZipFile(path) as archive:
            data = archive.read("waveform.csv")
    else:
        data = path.read_bytes()
    reader = csv.reader(StringIO(data.decode("utf-8-sig")))
    names = [name.strip().split("/")[-1].split("[")[0] for name in next(reader)]
    radix = next(reader)
    if len(set(names)) != len(names) or len(radix) != len(names):
        raise ValueError("Ambiguous CSV headers. Export the original ILA capture.")
    bases = {"UNSIGNED": 10, "DECIMAL": 10, "HEX": 16, "BINARY": 2, "BIN": 2}
    fmt = [bases[r.split()[-1].upper()] for r in radix]
    for i, row in enumerate(reader):
        if not row:
            continue
        if len(row) != len(names):
            raise ValueError(f"Malformed sample {i}")
        yield {name: int(value, base) for name, value, base in zip(names, row, fmt)}


def verify(profile, capture):
    ref = ROOT / "tb" / "obj_replay" / (profile + ".csv")
    if not ref.exists():
        raise ValueError("Run make -C tb replay first")
    with ref.open(newline="") as source:
        expected = list(csv.DictReader(source))
    actual = list(samples(capture))
    if len(actual) != 4096 or len(expected) != 3968:
        raise ValueError("Expected one 4096-sample window and 3968 reference samples")
    for key in ("TRIGGER", "first_fire"):
        if [i for i, r in enumerate(actual) if r[key]] != [128]:
            raise ValueError(f"Expected {key} at sample 128 only")
    for i, (row, sample) in enumerate(zip(expected, actual[128:]), start=128):
        if sample["Sample in Window"] != i or int(row["offset"]) != i - 128:
            raise ValueError(f"Sample sequence at {i}")
        for key, value in row.items():
            if key == "offset" or (key == "rx_data" and not sample["rx_valid"]):
                continue
            if key.startswith(("bid_", "ask_")):
                if not sample["bbo_valid"]:
                    continue
                if not key.endswith("valid") and not sample[key[:3] + "_valid"]:
                    continue
            if sample[key] != int(value):
                raise ValueError(f"Sample {i} (+{i-128}) {key}: expected {value}, got {sample[key]}")
    print(f"[PASS] {profile}: samples 128..4095 agree with simulation on control and valid data")


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("profile", choices=("normal", "gap"))
    cli.add_argument("capture", type=Path)
    args = cli.parse_args()
    try:
        verify(args.profile, args.capture)
    except (ValueError, KeyError, OSError, StopIteration) as exc:
        raise SystemExit(f"[FAIL] {exc}")
