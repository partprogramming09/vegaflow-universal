#!/usr/bin/env python3
"""Compares two conditions from the PresentMon frame CSVs saved by scripts/bench.ps1.

Use: python3 vfframes.py GLOB_A GLOB_B [--warmup 5] [--min-fps 1] [--min-low 3]
     python3 vfframes.py --self-test

Frames of every capture of a condition are pooled, and the 1% Low difference gets a 95%
confidence interval from resampling one-second blocks (frames next to each other are not
independent). The verdict applies the thresholds of the test plan, set from the measured noise
of the Octopath scenes (3 launches of 5 captures of 120 s): mean FPS needs >= --min-fps percent
between medians, non-overlapping ranges and >= 5 captures per condition; 1% Low needs captures
>= 120 s, a difference over --min-low percent and an interval that excludes 0. A noisier scene
raises both thresholds to 4 times its own between-launch range.
The 0.1% Low is never used here: it needs captures of 5 minutes or more.
"""
import csv
import glob
import math
import os
import random
import statistics
import sys
import tempfile


def lows(frametimes, fraction):
    """Returns the FPS of the mean of the slowest frames past `fraction` (same definition as bench.ps1)."""
    s = sorted(frametimes)
    tail = s[min(int(math.floor(fraction * len(s))), len(s) - 1):]
    mean = sum(tail) / len(tail)
    return 1000.0 / mean if mean > 0 else 0.0


def open_presentmon(f, path):
    """Returns a DictReader over f, or exits saying the file is not a PresentMon CSV (checked on the header, so a file with no rows is caught too)."""
    reader = csv.DictReader(f)
    cols = reader.fieldnames or []
    if "MsBetweenPresents" not in cols or not ({"TimeInMs", "TimeInSeconds"} & set(cols)):
        sys.exit(f"{path}: no es un CSV de PresentMon (faltan las columnas TimeInMs/TimeInSeconds y MsBetweenPresents)")
    return reader


def frame_time_s(row):
    """Returns the frame's start time in seconds."""
    return float(row["TimeInMs"]) / 1000.0 if row.get("TimeInMs") else float(row["TimeInSeconds"])


def read_capture(path, warmup):
    """Returns {second: [frametime ms]} for the frames of one CSV after the warmup."""
    blocks = {}
    with open(path, newline="", encoding="utf-8-sig") as f:
        for r in open_presentmon(f, path):
            t = frame_time_s(r)
            ms = r.get("MsBetweenPresents", "NA")
            if t < warmup or ms in ("NA", ""):
                continue
            if float(ms) > 0:
                blocks.setdefault(int(t), []).append(float(ms))
    return blocks


def busy_medians(path, warmup):
    """Returns (gpu_ms, cpu_ms): median of MsGPUBusy and MsCPUBusy after the warmup, or None.

    PresentMon 2.x writes 'NA' when a frame has no value. Fewer than 100 valid frames keeps
    the field None and the median takes the upper middle value of the sorted column, the same
    rules as bench.ps1.
    """
    cols = ([], [])
    with open(path, newline="", encoding="utf-8-sig") as f:
        for r in open_presentmon(f, path):
            t = frame_time_s(r)
            if t < warmup:
                continue
            for acc, name in zip(cols, ("MsGPUBusy", "MsCPUBusy")):
                v = r.get(name, "NA")
                if v not in (None, "NA", ""):
                    acc.append(float(v))
    out = []
    for acc in cols:
        out.append(round(sorted(acc)[len(acc) // 2], 3) if len(acc) >= 100 else None)
    return out[0], out[1]


def load(pattern, warmup):
    """Returns (per-capture rows (path, seconds, frames, avg fps, 1% low), all one-second blocks)."""
    per, blocks = [], []
    for p in sorted(glob.glob(pattern)):
        by = read_capture(p, warmup)
        ft = [x for b in by.values() for x in b]
        per.append((p, len(by), len(ft), 1000.0 * len(ft) / sum(ft), lows(ft, 0.99)))
        blocks.extend(by.values())
    return per, blocks


def pooled(blocks):
    """Returns the 1% Low of all frames in the blocks."""
    return lows([x for b in blocks for x in b], 0.99)


def bootstrap(a, b, n=2000, seed=1):
    """Returns the 95% interval of the 1% Low change from a to b in percent, resampling one-second blocks."""
    rng, d = random.Random(seed), []
    for _ in range(n):
        la, lb = pooled(rng.choices(a, k=len(a))), pooled(rng.choices(b, k=len(b)))
        d.append(100.0 * (lb - la) / la)
    d.sort()
    return d[int(0.025 * n)], d[int(0.975 * n) - 1]


def compare(pa, ba, pb, bb, min_fps=1.0, min_low=3.0):
    """Prints the per-capture rows, the pooled numbers and the verdict for both thresholds."""
    for name, per in (("A", pa), ("B", pb)):
        for p, sec, frames, avg, low1 in per:
            print("%s %s  %ds %d cuadros  avg=%.2f  1%%low=%.2f" % (name, p, sec, frames, avg, low1))
    fa, fb = [r[3] for r in pa], [r[3] for r in pb]
    ma, mb = statistics.median(fa), statistics.median(fb)
    d = 100.0 * (mb - ma) / ma
    overlap = not (min(fb) > max(fa) or max(fb) < min(fa))
    ok = abs(d) >= min_fps and not overlap and len(fa) >= 5 and len(fb) >= 5
    print("FPS medio: A %.2f [%.2f-%.2f]  B %.2f [%.2f-%.2f]  cambio %+.2f%%  -> %s" % (
        ma, min(fa), max(fa), mb, min(fb), max(fb), d,
        "cuenta" if ok else "no cuenta (necesita %g%%, rangos sin solape y 5 capturas por condicion; n=%d y %d)" % (min_fps, len(fa), len(fb))))
    la, lb = pooled(ba), pooled(bb)
    lo, hi = bootstrap(ba, bb)
    long_enough = all(r[1] >= 120 for r in pa + pb)
    ok = long_enough and abs(100.0 * (lb - la) / la) >= min_low and not (lo <= 0 <= hi)
    print("1%% Low agrupado: A %.2f  B %.2f  cambio %+.2f%%  IC95 [%+.1f%%, %+.1f%%]  -> %s" % (
        la, lb, 100.0 * (lb - la) / la, lo, hi,
        "cuenta" if ok else "no cuenta (necesita capturas de 120 s o mas, cambio sobre %g%% y un intervalo que excluya 0)" % min_low))


def self_test():
    """Checks the low definition, the interval on equal data (contains 0) and on shifted data (excludes 0)."""
    assert abs(lows([10.0] * 99 + [100.0], 0.99) - 10.0) < 1e-9
    rng = random.Random(7)
    a = [[rng.gauss(23.0, 1.0) if rng.random() > 0.02 else 40.0 for _ in range(43)] for _ in range(300)]
    same = [[rng.gauss(23.0, 1.0) if rng.random() > 0.02 else 40.0 for _ in range(43)] for _ in range(300)]
    slower = [[x * 1.2 for x in b] for b in same]
    lo, hi = bootstrap(a, same, n=300)
    assert lo <= 0 <= hi, (lo, hi)
    lo, hi = bootstrap(a, slower, n=300)
    assert hi < 0, (lo, hi)
    # Busy medians: columns present (with warmup frames and NA rows ignored) and columns absent.
    with tempfile.TemporaryDirectory() as tmp:
        full = os.path.join(tmp, "with-busy.csv")
        with open(full, "w", newline="", encoding="utf-8") as f:
            w = csv.writer(f)
            w.writerow(["TimeInMs", "MsBetweenPresents", "MsGPUBusy", "MsCPUBusy"])
            for i in range(125):
                w.writerow([i, 16.0, 999.0, 999.0])  # warmup frames (i ms < 5 s): values ignored
            for i in range(5, 125):
                w.writerow([i * 1000, 16.0, i, 7.0])
            w.writerow([125000, 16.0, "NA", ""])
        gpu, cpu = busy_medians(full, 5.0)
        assert gpu == 65.0, gpu  # 120 values 5..124, upper middle
        assert cpu == 7.0, cpu
        bare = os.path.join(tmp, "no-busy.csv")
        with open(bare, "w", newline="", encoding="utf-8") as f:
            w = csv.writer(f)
            w.writerow(["TimeInMs", "MsBetweenPresents"])
            for i in range(120):
                w.writerow([i * 1000, 16.0])
        assert busy_medians(bare, 5.0) == (None, None)
    print("ok")


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        self_test()
        sys.exit(0)
    opts = {}
    for name, default in (("--warmup", 5.0), ("--min-fps", 1.0), ("--min-low", 3.0)):
        opts[name] = default
        if name in sys.argv:
            i = sys.argv.index(name)
            opts[name] = float(sys.argv[i + 1])
            del sys.argv[i:i + 2]
    args = sys.argv[1:]
    if len(args) != 2:
        sys.exit(__doc__)
    pa, ba = load(args[0], opts["--warmup"])
    pb, bb = load(args[1], opts["--warmup"])
    if not pa or not pb:
        sys.exit("ningun CSV coincide con alguno de los dos patrones")
    compare(pa, ba, pb, bb, opts["--min-fps"], opts["--min-low"])
