"""Check the paired AX7103B Vivado 2023.1 runs. Optionally archive selected report lines."""
import argparse
import hashlib
from pathlib import Path
import re


def first(pattern, report):
    match = re.search(pattern, report, re.MULTILINE)
    if not match:
        raise ValueError(f"Missing report field {pattern}")
    return match[0].strip()


def check(projects, profile):
    base = projects / profile / f"tickflow_{profile}.runs"
    lines = [f"AX7103B / {profile} / Vivado excerpts and full report digests"]

    def report(name):
        if name == "synth":
            path = base / "synth_1/runme.log"
        elif name == "reset_timing":
            path = base.parent / "reset_timing.rpt"
        else:
            path = base / f"impl_1/tickflow_board_top_{name}.rpt"
        data = path.read_bytes()
        lines.extend(["", path.relative_to(base.parent).as_posix(),
                      "SHA256 " + hashlib.sha256(data).hexdigest()])
        return data.decode("utf-8", errors="replace").replace("\r", "")

    synth = report("synth")
    # Vivado can name the ROM after either the data or the address register.
    lines.append(first(r"^\|packet_replay *\| [^|]+\| 1024x8.*Block RAM.*", synth))
    primitives = re.findall(r"^\|\d+ *\|(?:FD\w+|RAMB\w+) *\| *\d+\|", synth, re.MULTILINE)
    lines.extend(primitives)
    lines.append(first(r"^.* 0 Critical Warnings and 0 Errors encountered\.", synth))
    timing = report("timing_summary_routed")
    for field in ("Tool Version", "Date", "Design ", "Device", "Design State"):
        lines.append(first(r"^\| " + field + r"\s*:.*", timing))
    if "Routed" not in lines[-1]:
        raise ValueError("Expected a routed timing report")
    lines.append(first(r"^ *clk_out1_clk_wiz_0 .*20\.000 +50\.000 *$", timing))
    lines.append(first(r"^ *There (?:is|are) \d+ input ports? with no input delay.*", timing))
    lines.append(first(r"^ *WNS\(ns\).*TPWS Total Endpoints.*", timing))
    group = r"-?\d+\.\d+ +-?\d+\.\d+ +\d+ +\d+"
    row = first(r"^ *" + group + r"(?: +" + group + r"){2} *$", timing)
    lines.append(row)
    values = row.split()
    if (len(values) != 12 or any(float(values[i]) < 0 or int(values[i+2]) != 0
                                  or int(values[i+3]) <= 0 for i in (0, 4, 8)) or
            "All user specified timing constraints are met." not in timing):
        raise ValueError("Setup, hold or pulse width failed")
    # The first path group in a board report can be the debug hub's TCK.
    paths = re.split(r"(?=^Slack \()", timing, flags=re.MULTILINE)
    core_setup = next((path for path in paths if
                       re.search(r"^  Path Group: +clk_out1_clk_wiz_0 *$", path, re.MULTILINE)
                       and re.search(r"^  Path Type: +Setup", path, re.MULTILINE)), None)
    if not core_setup:
        raise ValueError("No 50 MHz setup path in timing report")
    lines.append(first(r"^Slack .*", core_setup))
    for field in ("Source", "Destination", "Path Group", "Data Path Delay"):
        lines.append(first(r"^ +" + field + r":.*", core_setup))

    route = report("route_status")
    counts = []
    for field in ("routable nets", "fully routed nets", "nets with routing errors"):
        item = first(r"^ *# of " + field + r"\.+ *: *\d+ *:", route)
        lines.append(item)
        counts.append(int(item.split(":")[1]))
    if counts[0] <= 0 or counts[0] != counts[1] or counts[2]:
        raise ValueError("Incomplete route")

    utilization = report("utilization_placed")
    for field in ("Slice LUTs", "Slice Registers", "Block RAM Tile", "DSPs"):
        lines.append(first(r"^\| " + field + r" *\|.*", utilization))

    for name in ("drc_routed", "methodology_drc_routed"):
        text = report(name)
        summary = first(r"^ *Violations found: *\d+", text)
        lines.append(summary)
        if "REQP-1840" in text:
            raise ValueError(f"RAM async control violation REQP-1840 in {name}")
        issues = re.findall(r"^([\w-]+#\d+) (.+)\n[^\n]*\n([^\n]*)", text, re.MULTILINE)
        if len(issues) != int(summary.split(":")[1]):
            raise ValueError(f"Review unparsed {name} diagnostics")
        for rule, severity, location in issues:
            if (rule.split("#")[0] not in {"LUTAR-1", "PDRC-190", "PDCN-1569", "RTSTAT-10"}
                    or severity.strip() != "Warning" or "dbg_hub/" not in location):
                raise ValueError(f"Review {rule} {severity} in {name}")
            lines.append(f"{rule} {severity.strip()}  {location.split('dbg_hub/')[0]}dbg_hub/...")
    async_regs = [item for item in primitives if "FDCE" in item or "FDPE" in item]
    if len(async_regs) != 1 or not re.search(r"\|FDCE *\| *6\|", async_regs[0]):
        raise ValueError("Expected two three-stage async-clear chains in the top synthesis run")
    detail = report("reset_timing")
    checks = dict(re.findall(r"^\d+\. checking (\w+) \((\d+)\)", detail, re.MULTILINE))
    flagged = {key: count for key, count in checks.items() if count != "0"}
    if (checks.get("unconstrained_internal_endpoints") != "0" or
            flagged != {"no_input_delay": "1"} or
            not re.search(r"no input delay specified\. \(HIGH\)\s+rst_n\s", detail)):
        raise ValueError(f"Review timing checks in {profile}/reset_timing.rpt")
    lines.extend([first(r"^\d+\. checking unconstrained_internal_endpoints.*", detail),
                  first(r"^\d+\. checking no_input_delay.*", detail), first(r"^rst_n$", detail)])
    return "\n".join(lines) + "\n"


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("projects", type=Path, help="output directory of create_replay.tcl")
    cli.add_argument("--archive", type=Path, help="new directory for the two excerpts")
    args = cli.parse_args()
    results = {}
    for profile in ("normal", "gap"):
        results[profile] = check(args.projects, profile)
        print(f"[PASS] {profile} routed timing, replay RAM and reset diagnostics")
    if args.archive:
        args.archive.mkdir(parents=True, exist_ok=False)
        for profile, excerpt in results.items():
            dest = args.archive / profile
            dest.mkdir()
            (dest / "implementation.txt").write_bytes(excerpt.encode("utf-8"))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError) as exc:
        raise SystemExit(f"[FAIL] {exc}")
