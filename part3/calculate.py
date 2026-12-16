#!/usr/bin/env python3
"""Cross-check Part 3 stdout against native ROI JSON and regenerate the three CSVs."""
import csv
import json
import math
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent
LOCAL = ROOT / "local"
WARMUP, ROI = 20_000_000, 100_000_000
TRACES = ["shell_sort", "gemm", "603.bwaves_s-1080B", "654.roms_s-1021B",
          "cache-11-1", "cache-11-2"] + [f"cache-{n}" for n in range(1, 11)]


def counters(stats, log, trace):
    text = log.read_text()
    for marker in (f"Warmup Instructions: {WARMUP}", f"Simulation Instructions: {ROI}",
                   "ChampSim completed all CPUs", "Region of Interest Statistics"):
        if marker not in text:
            raise ValueError(f"{log} missing {marker}")
    text = text.split("Region of Interest Statistics", 1)[1]

    def number(pattern):
        return int(re.search(pattern, text).group(1))

    stdout = (
        number(r"CPU 0 cumulative IPC: .*?instructions:\s+(\d+)"),
        number(r"CPU 0 cumulative IPC: .*?cycles:\s+(\d+)"),
        number(r"cpu0_L1D PREFETCH REQUESTED:.*?ISSUED:\s+(\d+)"),
        number(r"cpu0_L1D PREFETCH REQUESTED:.*?USEFUL:\s+(\d+)"),
        number(r"cpu0_L1D LOAD\s+ACCESS:.*?MISS:\s+(\d+)"),
        number(r"cpu0_L1D RFO\s+ACCESS:.*?MISS:\s+(\d+)"),
    )
    phase, = json.loads(stats.read_text())
    if phase["name"] != "Simulation" or [Path(t).name for t in phase["traces"]] != [trace]:
        raise ValueError(f"Unexpected phase or trace in {stats}")
    core, = phase["roi"]["cores"]
    l1d = phase["roi"]["cpu0_L1D"]
    native = (core["instructions"], core["cycles"], l1d["prefetch issued"],
              l1d["useful prefetch"], sum(l1d["LOAD"]["miss"]), sum(l1d["RFO"]["miss"]))
    if native != stdout or native[0] < ROI or not native[1] or min(native) < 0:
        raise ValueError(f"Check counters in {stats} and {log}")
    return (*native[:4], native[4] + native[5])


def ratio(a, b):
    return f"{a / b:.6f}" if b else "N/A"


def write(name, rows):
    with (ROOT / "csv" / name).open("w", newline="") as stream:
        csv.writer(stream, lineterminator="\n").writerows(rows)


def main():
    raw = [["workload", "prefetcher", "instructions", "cycles", "issued", "useful", "demand_misses"]]
    metrics = [["workload", "prefetcher", "ipc", "accuracy", "coverage", "speedup"]]
    comparison = {}
    for workload, tag in [("shell_sort", "sort"), ("gemm", "gemm")]:
        for pf in ["no", "next_line", "ip_stride", "my_prefetcher"]:
            stem = ROOT / "results" / f"{pf}_{tag}"
            values = counters(stem.with_suffix(".json"), stem.with_suffix(".txt"),
                              workload + ".champsimtrace.xz")
            comparison[workload, pf] = values
            instructions, cycles, issued, useful, misses = values
            ipc = instructions / cycles
            if pf == "no":
                if issued or useful:
                    raise ValueError(f"Unexpected prefetch activity for {stem}")
                reference = ipc
            raw.append([workload, pf, *values])
            metrics.append([workload, pf, f"{ipc:.6f}",
                            ratio(useful, issued) if pf != "no" else "N/A",
                            ratio(useful, useful + misses) if pf != "no" else "N/A",
                            ratio(ipc, reference)])

    detail = json.loads((ROOT / "local-result.json").read_text())
    traces = {name + ".champsimtrace.xz" for name in TRACES}
    if (len(detail["results"]) != 16 or {r["trace"] for r in detail["results"]} != traces
            or detail["warmup_instructions"] != WARMUP or detail["simulation_instructions"] != ROI
            or detail["baseline"] != "next_line" or detail["candidate"] != "my_prefetcher"):
        raise ValueError("Unexpected local scoring suite")
    ratios = [["trace", "next_line_ipc", "my_prefetcher_ipc", "ratio_to_next_line"]]
    logs = []
    for row in detail["results"]:
        trace = row["trace"]
        workload = trace.split(".champsimtrace")[0]
        ipcs = []
        for role, pf in [("baseline", "next_line"), ("candidate", "my_prefetcher")]:
            values = counters(LOCAL / f"{role}-{trace}.stats.json", LOCAL / f"{role}-{trace}.log", trace)
            if values[:2] != (row[role + "_instructions"], row[role + "_cycles"]):
                raise ValueError(f"Wrong {role} counters on {trace}")
            if (workload, pf) in comparison and values != comparison[workload, pf]:
                raise ValueError(f"Independent runs disagree for {pf} on {trace}")
            ipcs.append(values[0] / values[1])
        speedup = ipcs[1] / ipcs[0]
        if not math.isclose(speedup, row["speedup"], rel_tol=1e-12):
            raise ValueError(f"Wrong speedup on {trace}")
        logs.append(math.log(speedup))
        ratios.append([trace, *(f"{x:.9f}" for x in (*ipcs, speedup))])
    gm = math.exp(math.fsum(logs) / len(logs))
    if not math.isclose(gm, detail["geomean_speedup"], rel_tol=1e-12) or round(100*gm, 6) != detail["score"]:
        raise ValueError("Local geometric mean mismatch")
    (ROOT / "csv").mkdir(exist_ok=True)
    write("raw_counters.csv", raw)
    write("metrics.csv", metrics)
    write("next_line_ratios.csv", ratios)
    print(f"Verified 8 comparison runs and 16 trace pairs. G = {gm:.9f}, score = {100*gm:.6f}")


if __name__ == "__main__":
    main()

