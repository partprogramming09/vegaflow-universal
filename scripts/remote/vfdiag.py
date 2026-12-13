#!/usr/bin/env python3
"""Diagnoses what bottlenecks a game from PresentMon frame CSVs.

Use: python3 vfdiag.py GLOB [--warmup 5] [--json]
"""
import argparse
from collections import Counter
import csv
import glob
import json
import os
import statistics
import sys

# python3 -I strips the script directory from sys.path.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vfframes  # noqa: E402

GPU_BOUND_RATIO = 0.90
CPU_BOUND_RATIO = 0.80
CAP_BUSY_RATIO = 0.80
CAP_WAIT_RATIO = 0.20
STUTTER_LOW_RATIO = 0.60

HINTS = {
    "gpu": "bajar resolucion/escala o liberar memoria compartida",
    "cpu": "aislar fondo / prioridad / CPU Sets",
    "tope": "quitar el tope o V-Sync antes de medir",
    "mixto": "medir A/B de aislamiento primero",
    "sin datos": "faltan columnas MsGPUBusy/MsCPUBusy en el CSV",
}


def classify(frame, gpu_busy, cpu_busy, cpu_wait):
    """Classifies the bottleneck into gpu, cpu, tope, mixto, or sin datos."""
    if gpu_busy is None or cpu_busy is None:
        return "sin datos"
    if gpu_busy >= GPU_BOUND_RATIO * frame:
        return "gpu"
    if cpu_busy >= CPU_BOUND_RATIO * frame:
        return "cpu"
    if (
        gpu_busy < CAP_BUSY_RATIO * frame
        and cpu_busy < CAP_BUSY_RATIO * frame
        and cpu_wait is not None
        and cpu_wait >= CAP_WAIT_RATIO * frame
    ):
        return "tope"
    return "mixto"


def _opt_float(row, key):
    v = row.get(key)
    if v in (None, "NA", ""):
        return None
    return float(v)


def _median_or_none(vals):
    return round(statistics.median(vals), 3) if vals else None


def analyze(pattern, warmup=5.0):
    """Reads all CSVs matching pattern after warmup and returns diagnosis metrics."""
    paths = sorted(glob.glob(pattern))
    if not paths:
        print(f"sin CSVs para: {pattern}", file=sys.stderr)
        sys.exit(2)

    frames, gpu_busy, cpu_busy, gpu_wait, cpu_wait = [], [], [], [], []
    modes = Counter()
    for path in paths:
        with open(path, newline="", encoding="utf-8-sig") as f:
            for r in csv.DictReader(f):
                t = float(r["TimeInMs"]) / 1000.0 if r.get("TimeInMs") else float(r["TimeInSeconds"])
                if t < warmup:
                    continue
                ms = _opt_float(r, "MsBetweenPresents")
                if ms is None or ms <= 0:
                    continue
                frames.append(ms)
                for col, acc in (
                    ("MsGPUBusy", gpu_busy),
                    ("MsCPUBusy", cpu_busy),
                    ("MsGPUWait", gpu_wait),
                    ("MsCPUWait", cpu_wait),
                ):
                    val = _opt_float(r, col)
                    if val is not None:
                        acc.append(val)
                mode = r.get("PresentMode")
                if mode not in (None, "NA", ""):
                    modes[mode] += 1

    if not frames:
        print(f"sin cuadros validos tras warmup={warmup}s para: {pattern}", file=sys.stderr)
        sys.exit(2)

    frame_med = _median_or_none(frames)
    fps_med = round(1000.0 / frame_med, 2)
    low1 = round(vfframes.lows(frames, 0.99), 2)
    gb_med = _median_or_none(gpu_busy)
    cb_med = _median_or_none(cpu_busy)
    gw_med = _median_or_none(gpu_wait)
    cw_med = _median_or_none(cpu_wait)
    top_mode = modes.most_common(1)[0][0] if modes else None

    cls = classify(frame_med, gb_med, cb_med, cw_med)
    flags = []
    if top_mode and "Composed" in top_mode:
        flags.append("composed")
    if fps_med > 0 and (low1 / fps_med) < STUTTER_LOW_RATIO:
        flags.append("tirones")

    return {
        "class": cls,
        "frame_ms": round(frame_med, 2),
        "fps": fps_med,
        "gpu_busy_ms": round(gb_med, 2) if gb_med is not None else None,
        "cpu_busy_ms": round(cb_med, 2) if cb_med is not None else None,
        "gpu_wait_ms": round(gw_med, 2) if gw_med is not None else None,
        "cpu_wait_ms": round(cw_med, 2) if cw_med is not None else None,
        "low1": low1,
        "present_mode": top_mode,
        "flags": flags,
        "hint": HINTS[cls],
        "n_captures": len(paths),
        "n_frames": len(frames),
    }


def _fmt(val):
    return f"{val:.1f}" if val is not None else "NA"


def main():
    p = argparse.ArgumentParser(description="Diagnostica cuello de botella desde CSVs de PresentMon.")
    p.add_argument("glob")
    p.add_argument("--warmup", type=float, default=5.0)
    p.add_argument("--json", action="store_true")
    args = p.parse_args()

    res = analyze(args.glob, args.warmup)
    if args.json:
        print(json.dumps(res, ensure_ascii=False))
    else:
        flags_str = ", ".join(res["flags"]) if res["flags"] else "-"
        mode_str = res["present_mode"] or "NA"
        print(
            "%s  frame %.1f ms (%.1f FPS)  GPU %s  CPU %s  GPUwait %s  CPUwait %s  1%% Low %.1f  modo '%s'  banderas: %s"
            % (
                res["class"],
                res["frame_ms"],
                res["fps"],
                _fmt(res["gpu_busy_ms"]),
                _fmt(res["cpu_busy_ms"]),
                _fmt(res["gpu_wait_ms"]),
                _fmt(res["cpu_wait_ms"]),
                res["low1"],
                mode_str,
                flags_str,
            )
        )
        print(res["hint"])


if __name__ == "__main__":
    main()
