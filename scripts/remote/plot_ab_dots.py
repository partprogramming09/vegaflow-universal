#!/usr/bin/env python3
"""Dot chart (one dot per capture, line at the median) of two conditions from the bench JSON results.

Use: python3 plot_ab_dots.py OUT.svg "TITLE" LABEL_A 'GLOB_A' LABEL_B 'GLOB_B'
Standard library only. Plots average FPS and 1% Low side by side, each on its own axis (never dual-axis).
"""
import glob
import json
import statistics
import sys

INK, MUTED, GRID, SURFACE = "#1f2328", "#59636e", "#d1d9e0", "#ffffff"
COLORS = ("#0969da", "#bf8700")  # A blue, B amber: distinct in normal and deficient colour vision


def load(pattern, key):
    out = []
    for f in sorted(glob.glob(pattern)):
        with open(f, encoding="utf-8-sig") as fh:
            out.append(float(json.load(fh)[key]))
    return out


def panel(x0, key, title, series, labels, lo, hi):
    w, h, top = 300, 230, 80
    parts = [f'<text x="{x0}" y="{top-22}" font-size="14" font-weight="600" fill="{INK}">{title}</text>']
    for i in range(5):
        v = lo + (hi - lo) * i / 4
        y = top + h - (v - lo) / (hi - lo) * h
        parts.append(f'<line x1="{x0+40}" x2="{x0+w}" y1="{y:.1f}" y2="{y:.1f}" stroke="{GRID}"/>')
        parts.append(f'<text x="{x0+34}" y="{y+4:.1f}" font-size="11" text-anchor="end" fill="{MUTED}">{v:.1f}</text>')
    for j, (vals, lab) in enumerate(zip(series, labels)):
        cx = x0 + 40 + (w - 40) * (0.3 + 0.4 * j)
        med = statistics.median(vals)
        ym = top + h - (med - lo) / (hi - lo) * h
        parts.append(f'<line x1="{cx-45:.1f}" x2="{cx+45:.1f}" y1="{ym:.1f}" y2="{ym:.1f}" stroke="{COLORS[j]}" stroke-width="2"/>')
        parts.append(f'<text x="{cx+50:.1f}" y="{ym+4:.1f}" font-size="11" fill="{INK}">med {med:.2f}</text>')
        for k, v in enumerate(vals):
            y = top + h - (v - lo) / (hi - lo) * h
            parts.append(f'<circle cx="{cx-20+k*20:.1f}" cy="{y:.1f}" r="5" fill="{COLORS[j]}" stroke="{SURFACE}" stroke-width="2"><title>{lab}: {v:.2f}</title></circle>')
        parts.append(f'<text x="{cx:.1f}" y="{top+h+20}" font-size="12" text-anchor="middle" fill="{INK}">{lab.split()[0]} (n={len(vals)})</text>')
    return "\n".join(parts)


def main():
    out, title, la, ga, lb, gb = sys.argv[1:7]
    panels = []
    for n, (key, name) in enumerate((("avg_fps", "FPS medio por captura"), ("fps_1pct_low", "1% Low por captura"))):
        a, b = load(ga, key), load(gb, key)
        vals = a + b
        pad = (max(vals) - min(vals)) * 0.4 + 0.3
        panels.append(panel(20 + n * 340, key, name, (a, b), (la, lb), min(vals) - pad, max(vals) + pad))
    svg = (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 700 360" width="700" height="360" font-family="system-ui,sans-serif">'
           f'<rect width="700" height="360" fill="{SURFACE}"/>'
           f'<text x="20" y="22" font-size="15" font-weight="700" fill="{INK}">{title}</text>'
           + "\n".join(panels) + "</svg>")
    with open(out, "w", encoding="utf-8") as fh:
        fh.write(svg)


if __name__ == "__main__":
    main()
