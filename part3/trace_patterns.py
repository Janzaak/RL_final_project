#!/usr/bin/env python3
"""Measure per-PC virtual line changes in input order, independently of simulation."""
import csv
import lzma
import struct
import sys
from pathlib import Path

# inc/trace_instruction.h, input_instr. Skip branch, register and destination fields.
RECORD = struct.Struct("<Q24x4Q")
START, LENGTH = 20_000_000, 100_000_000


def profile(path):
    last = {}
    previous = {}
    loads = repeats = forward = reverse = other = equal = 0
    with lzma.open(path, "rb") as stream:
        stream.seek(START * RECORD.size)
        remaining = LENGTH
        while remaining:
            n = min(remaining, 65536)
            block = stream.read(n * RECORD.size)
            if len(block) != n * RECORD.size:
                raise ValueError(f"Short trace {path}")
            remaining -= n
            for pc, a, b, c, d in RECORD.iter_unpack(block):
                if not (a or b or c or d):
                    continue
                for address in (a, b, c, d):
                    if not address:
                        continue
                    loads += 1
                    line = address // 64
                    old = last.get(pc)
                    last[pc] = line
                    if old is None:
                        continue
                    delta = line - old
                    if delta == 0:
                        repeats += 1
                        continue
                    if delta == 1:
                        forward += 1
                    elif delta == -1:
                        reverse += 1
                    else:
                        other += 1
                    if previous.get(pc) == delta:
                        equal += 1
                    previous[pc] = delta
    return loads, len(last), repeats, forward, reverse, other, equal


if __name__ == "__main__":
    out = csv.writer(sys.stdout, lineterminator="\n")
    out.writerow(["workload", "loads", "first_per_pc", "same_line", "plus_one", "minus_one",
                  "other_nonzero", "matches_previous_nonzero"])
    for workload in ("shell_sort", "gemm"):
        out.writerow([workload, *profile(Path(sys.argv[1]) / (workload + ".champsimtrace.xz"))])

