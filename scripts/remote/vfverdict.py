#!/usr/bin/env python3
"""One-word verdict comparing 1% Low FPS between two PresentMon CSV globs.

Use: python3 vfverdict.py GLOB_A GLOB_B [--warmup 5] [--threshold 3] [--json]
"""
import argparse
import json
import os
import sys

# python3 -I strips the script directory from sys.path.
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import vfframes  # noqa: E402


def classify(d, lo, hi, threshold=3.0):
    """Classifies a percentage change and 95% CI into mejora, empeora, igual, or no concluyente."""
    if lo > 0 and d > threshold:
        return "mejora"
    if hi < 0 and d < -threshold:
        return "empeora"
    if -threshold <= lo and hi <= threshold:
        return "igual"
    return "no concluyente"


def analyze(glob_a, glob_b, warmup=5.0, threshold=3.0):
    """Loads both conditions, computes pooled 1% Low and bootstrap CI, and returns a result dict."""
    pa, ba = vfframes.load(glob_a, warmup)
    pb, bb = vfframes.load(glob_b, warmup)
    if not pa or not ba:
        print(f"sin CSVs o sin cuadros validos para A: {glob_a}", file=sys.stderr)
        sys.exit(2)
    if not pb or not bb:
        print(f"sin CSVs o sin cuadros validos para B: {glob_b}", file=sys.stderr)
        sys.exit(2)
    la = vfframes.pooled(ba)
    lb = vfframes.pooled(bb)
    d = 100.0 * (lb - la) / la
    lo, hi = vfframes.bootstrap(ba, bb)
    return {
        "verdict": classify(d, lo, hi, threshold),
        "low_a": round(la, 2),
        "low_b": round(lb, 2),
        "change_pct": round(d, 2),
        "ci_lo": round(lo, 2),
        "ci_hi": round(hi, 2),
        "n_a": len(pa),
        "n_b": len(pb),
    }


def main():
    p = argparse.ArgumentParser(description="Veredicto 1% Low entre dos globs de PresentMon.")
    p.add_argument("glob_a")
    p.add_argument("glob_b")
    p.add_argument("--warmup", type=float, default=5.0)
    p.add_argument("--threshold", type=float, default=3.0)
    p.add_argument("--json", action="store_true")
    args = p.parse_args()

    res = analyze(args.glob_a, args.glob_b, args.warmup, args.threshold)
    if args.json:
        print(json.dumps(res, ensure_ascii=False))
    else:
        print(
            "%s  1%% Low A %.2f -> B %.2f  %+.1f%% IC95 [%+.1f%%, %+.1f%%]  (A n=%d, B n=%d)"
            % (
                res["verdict"],
                res["low_a"],
                res["low_b"],
                res["change_pct"],
                res["ci_lo"],
                res["ci_hi"],
                res["n_a"],
                res["n_b"],
            )
        )


if __name__ == "__main__":
    main()
