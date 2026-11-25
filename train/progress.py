#!/usr/bin/env python3
"""Show training progress / remaining time of every training log (stdlib only, read-only).

    python3 progress.py [--all] [log ...]

Default logs: logs_variants/*.log and train_gpu*.log (finished ones are hidden unless --all).
"""

import glob
import os
import re
import sys
import time
import unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
IT_RE = re.compile(rb"Learning iteration (\d+)/(\d+)")
ETA_RE = re.compile(rb"ETA:\s*(?:(\d+) days?, )?(\d+):(\d+):(\d+)")
ERR_RE = re.compile(rb"^(Traceback|.*(?:OutOfMemoryError|CUDA error|ChildFailedError|PhysX error))", re.M)
STALE_S = 180  # no log output for this long -> not running normally
BAR = 24
TTY = sys.stdout.isatty() or os.environ.get("FORCE_COLOR") == "1"


def color(code, s):
    return f"\033[{code}m{s}\033[0m" if TTY else s


def width(s):
    return sum(2 if unicodedata.east_asian_width(c) in "WF" else 1 for c in s)


def pad(s, n, right=False):
    gap = " " * max(0, n - width(s))
    return gap + s if right else s + gap


def read_chunk(path, size, end):
    with open(path, "rb") as f:
        if end:
            f.seek(max(0, os.path.getsize(path) - size))
        return f.read(size)


def hms(sec):
    sec = max(0, int(sec))
    h, m = sec // 3600, sec % 3600 // 60
    return f"{h}h{m:02d}m" if h else f"{m}m{sec % 60:02d}s"


def metric(tail, name):
    found = re.findall(rb"(?:^|[ /])" + name + rb":\s*(-?[\d.]+)", tail, re.M)
    return float(found[-1]) if found else None


def parse(path):
    tail = read_chunk(path, 128 * 1024, end=True)
    age = time.time() - os.path.getmtime(path)
    r = {"name": os.path.basename(path)[:-4], "age": age, "frac": 0.0, "it": "-", "eta": None}
    its = list(IT_RE.finditer(tail))
    fresh = age < STALE_S
    r["error"] = bool(ERR_RE.search(tail))
    if not its:
        r["state"] = "启动中" if fresh and not r["error"] else "已停止"
        return r
    it, total = map(int, its[-1].groups())
    # Resumed runs count from the checkpoint's iteration, so measure from the first logged one.
    first = IT_RE.search(read_chunk(path, 4 * 1024 * 1024, end=False))
    start = int(first.group(1)) if first else 0
    r["it"] = f"{it}/{total}"
    r["frac"] = min(1.0, (it + 1 - start) / max(1, total - start))
    etas = list(ETA_RE.finditer(tail))
    if it + 1 >= total:
        r["state"], r["frac"] = "已完成", 1.0
    elif not fresh:
        r["state"] = "已停止"
    else:
        r["state"] = "运行中"
        if etas:
            d, h, m, s = (int(x or 0) for x in etas[-1].groups())
            r["eta"] = max(0, d * 86400 + h * 3600 + m * 60 + s - age)
    r["sec"] = metric(tail, rb"Iteration time")
    r["fallen"] = metric(tail, rb"Episode_Termination/robot_fallen")
    r["serve"] = metric(tail, rb"Metrics/Rally/serve_rate")
    return r


def fmt(v, spec):
    return "-" if v is None else format(v, spec)


def main():
    args = [a for a in sys.argv[1:] if a != "--all"]
    show_all = "--all" in sys.argv[1:]
    paths = args or sorted(glob.glob(f"{HERE}/logs_variants/*.log")) + sorted(glob.glob(f"{HERE}/train_gpu*.log"))
    rows = [parse(p) for p in paths]
    shown = [r for r in rows if show_all or args or r["state"] != "已完成"]
    hidden = len(rows) - len(shown)

    print("北京时间 " + time.strftime("%m-%d %H:%M:%S", time.gmtime(time.time() + 8 * 3600)))
    cols = [("名称", 15, 0), ("状态", 7, 0), ("进度", BAR + 7, 0), ("轮数", 13, 1), ("秒/轮", 7, 1),
            ("剩余", 9, 1), ("完成(北京)", 13, 1), ("摔倒", 7, 1), ("发球触球", 9, 1)]
    print(color("1", " ".join(pad(n, w, r) for n, w, r in cols)))
    code = {"运行中": "32", "已完成": "36", "启动中": "33", "已停止": "31"}
    for r in sorted(shown, key=lambda r: (r["eta"] is None, r["eta"] or 0)):
        n = int(r["frac"] * BAR)
        bar = "█" * n + "░" * (BAR - n) + f" {100 * r['frac']:5.1f}%"
        eta = r["eta"]
        end = "-" if eta is None else time.strftime("%m-%d %H:%M", time.gmtime(time.time() + 8 * 3600 + eta))
        cells = [r["name"], r["state"], bar, r["it"], fmt(r.get("sec"), ".1f"), "-" if eta is None else hms(eta), end,
                 fmt(r.get("fallen"), ".1%"), fmt(r.get("serve"), ".1%")]
        line = [pad(c, w, rt) for c, (_, w, rt) in zip(cells, cols)]
        line[1] = color(code[r["state"]], line[1])
        line[2] = color(code[r["state"]], line[2])
        note = ""
        if r["state"] == "已停止":
            note = f"  <- 日志已 {hms(r['age'])} 没有更新"
        if r["error"]:
            note += color("31", "  <- 日志末尾有报错")
        print(" ".join(line) + note)
    if not shown:
        print("没有未完成的训练。")
    if hidden:
        print(f"（已隐藏 {hidden} 个跑完的训练，加 --all 显示）")
    running = [r["eta"] for r in shown if r["eta"] is not None]
    if running:
        print(f"全部跑完还需 {hms(max(running))}。摔倒/发球触球为最近一轮的值，会波动。")


if __name__ == "__main__":
    main()
