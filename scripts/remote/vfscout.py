#!/usr/bin/env python3
"""Helpers for `vfdev scout`: the A/B table by class and the draft report.

Use: python3 vfscout.py abs CLASS            prints "name<TAB>ConfigA<TAB>ConfigB" for always + CLASS ("-" = always only)
     python3 vfscout.py class DIAG.json      prints the class of a vfdiag --json file ("sin datos" if it is missing or empty)
     python3 vfscout.py report DIR NAME DATE writes DIR/report.md from DIR/diag.json, DIR/ab.tsv and DIR/<ab>.json (a missing one = fallo)
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TABLE = os.path.join(HERE, "scout_ab.json")
CLASSES = ("gpu", "cpu", "tope", "mixto")
NO_DATA = "sin datos"
# Same shape as the manifest's ConfigA/ConfigB parameter: the job is refused otherwise, after the game is open.
CONFIG_RE = re.compile(r"^[a-z0-9_]{1,40}=[A-Za-z0-9_.-]{1,20}(,[a-z0-9_]{1,40}=[A-Za-z0-9_.-]{1,20}){0,7}$")
AB_NAME_RE = re.compile(r"^[a-z0-9]{1,12}$")


def load_table(path=TABLE):
    """Returns the A/B table {class: [{name, ConfigA, ConfigB}]} or exits with a message naming the bad entry."""
    with open(path, encoding="utf-8") as f:
        table = json.load(f)
    if not isinstance(table, dict) or not isinstance(table.get("always"), list):
        sys.exit(f"{path}: falta la lista 'always'")
    for key, items in table.items():
        if key != "always" and key not in CLASSES:
            sys.exit(f"{path}: clase desconocida '{key}'")
        if not isinstance(items, list):
            sys.exit(f"{path}: '{key}' debe ser una lista")
        for it in items:
            if not isinstance(it, dict) or set(it) != {"name", "ConfigA", "ConfigB"}:
                sys.exit(f"{path}: entrada de '{key}' sin name, ConfigA y ConfigB exactos: {it!r}")
            if not all(isinstance(v, str) for v in it.values()):
                sys.exit(f"{path}: valores no texto en {it!r}")
            if not AB_NAME_RE.match(it["name"]):
                sys.exit(f"{path}: name '{it['name']}' debe ser minusculas y digitos, hasta 12")
            for k in ("ConfigA", "ConfigB"):
                if not CONFIG_RE.match(it[k]):
                    sys.exit(f"{path}: {k} '{it[k]}' no pasa el patron del manifiesto")
    return table


def abs_for(table, cls):
    """Returns the A/B list for a class: the always list first, then the class's own, with no repeated name."""
    out, seen = [], set()
    for it in table["always"] + table.get(cls, []):
        if it["name"] not in seen:
            seen.add(it["name"])
            out.append(it)
    return out


def read_class(path):
    """Returns the class in a vfdiag --json file, or 'sin datos' when it is missing, empty or not one of the known."""
    try:
        with open(path, encoding="utf-8") as f:
            cls = json.load(f).get("class")
    except (OSError, ValueError, AttributeError):
        return NO_DATA
    return cls if cls in CLASSES else NO_DATA


def _num(v, fmt):
    return fmt % v if isinstance(v, (int, float)) else "NA"


def build_report(name, date, diag, rows):
    """Returns the Markdown draft. rows: [(ab name, ConfigA, ConfigB, verdict dict or None)]; None is a failed A/B."""
    cls = diag.get("class") if isinstance(diag, dict) and diag.get("class") in CLASSES else NO_DATA
    lines = [f"# Scout {name} {date}", "", "Borrador automatico: pasa a docs/measurements/ solo a mano.", "",
             "## Diagnostico", "", f"- Clase: **{cls}**"]
    if cls != NO_DATA:
        lines += [
            f"- FPS medio: {_num(diag.get('fps'), '%.1f')}, 1% Low: {_num(diag.get('low1'), '%.1f')}",
            f"- Cuadro mediano: {_num(diag.get('frame_ms'), '%.2f')} ms; GPU ocupada {_num(diag.get('gpu_busy_ms'), '%.2f')} ms, "
            f"CPU ocupada {_num(diag.get('cpu_busy_ms'), '%.2f')} ms",
            f"- Cuadros: {diag.get('n_frames', 'NA')} en {diag.get('n_captures', 'NA')} captura(s); "
            f"modo de presentacion: {diag.get('present_mode') or 'NA'}",
        ]
        if diag.get("flags"):
            lines.append("- Banderas: " + ", ".join(diag["flags"]))
        if diag.get("hint"):
            lines.append(f"- Pista: {diag['hint']}")
    lines += ["", "## A/B", "", "| A/B | A | B | Veredicto | Δ 1% Low | IC95 |", "|---|---|---|---|---|---|"]
    ok = 0
    for ab, cfg_a, cfg_b, v in rows:
        if v is None:
            lines.append(f"| {ab} | `{cfg_a}` | `{cfg_b}` | fallo | NA | NA |")
            continue
        ok += 1
        lines.append(f"| {ab} | `{cfg_a}` | `{cfg_b}` | {v.get('verdict', 'NA')} | {_num(v.get('change_pct'), '%+.1f')} % | "
                     f"[{_num(v.get('ci_lo'), '%+.1f')} %, {_num(v.get('ci_hi'), '%+.1f')} %] |")
    lines += ["", f"A/B con veredicto: {ok} de {len(rows)}.", ""]
    return "\n".join(lines)


def write_report(dirpath, name, date):
    """Reads diag.json and the per-A/B files in dirpath (ab.tsv lists them) and writes report.md; returns its path."""
    try:
        with open(os.path.join(dirpath, "diag.json"), encoding="utf-8") as f:
            diag = json.load(f)
    except (OSError, ValueError):
        diag = {}
    rows = []
    with open(os.path.join(dirpath, "ab.tsv"), encoding="utf-8") as f:
        for line in f:
            parts = line.rstrip("\n").split("\t")
            if len(parts) != 3:
                continue
            ab, cfg_a, cfg_b = parts
            try:
                with open(os.path.join(dirpath, ab + ".json"), encoding="utf-8") as vf:
                    verdict = json.load(vf)
            except (OSError, ValueError):
                verdict = None
            rows.append((ab, cfg_a, cfg_b, verdict if isinstance(verdict, dict) else None))
    out = os.path.join(dirpath, "report.md")
    with open(out, "w", encoding="utf-8") as f:
        f.write(build_report(name, date, diag, rows))
    return out


def main(argv):
    if len(argv) == 2 and argv[0] == "abs":
        for it in abs_for(load_table(), argv[1]):
            print(f"{it['name']}\t{it['ConfigA']}\t{it['ConfigB']}")
    elif len(argv) == 2 and argv[0] == "class":
        print(read_class(argv[1]))
    elif len(argv) == 4 and argv[0] == "report":
        print(write_report(argv[1], argv[2], argv[3]))
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main(sys.argv[1:])
