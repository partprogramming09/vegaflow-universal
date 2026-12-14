#!/usr/bin/env python3
"""Regenera los PNG de docs/measurements/img/ (gráficas de los informes fechados).

Uso:  python3 scripts/charts/measurement_charts.py      (requiere matplotlib)

No mide nada: cada cifra se copia de las tablas de los informes fechados o se
lee de docs/measurements/assets/*/summary.csv. Estilo único: barras
horizontales, fondo blanco, fábrica/sin = gris, VegaFlow/con = azul, mismo eje
de FPS (0-50) en todos los gráficos, valor escrito en cada barra, rango
mínimo-máximo de las capturas como bigote cuando existe, y al pie fecha y fuente.
"""
import csv
import statistics
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
MEAS = ROOT / "docs" / "measurements"
OUT = MEAS / "img"

GRAY, BLUE, INK, MUTED = "#8a9099", "#1f6feb", "#1b1f24", "#57606a"
FPS_MAX = 60
DPI = 100  # 1000 px de ancho con figsize 10


def row(label, value, lo=None, hi=None, color=GRAY, text=None):
    return {"label": label, "value": value, "lo": lo, "hi": hi, "color": color, "text": text}


def panel(ax, rows, title, unit="FPS", xmax=FPS_MAX):
    """Barras horizontales; una fila None deja un hueco entre grupos."""
    ys, y = [], 0
    for r in rows:
        if r is None:
            y += 0.5
            continue
        ys.append((y, r))
        y += 1
    for y, r in ys:
        ax.barh(y, r["value"], color=r["color"], height=0.62, zorder=2)
        if r["lo"] is not None:
            ax.plot([r["lo"], r["hi"]], [y, y], color=INK, lw=1.6, zorder=3)
            for e in (r["lo"], r["hi"]):
                ax.plot([e, e], [y - 0.14, y + 0.14], color=INK, lw=1.6, zorder=3)
        end = r["hi"] if r["hi"] is not None else r["value"]
        txt = r["text"] or f"{r['value']:.2f}"
        ax.text(end + xmax * 0.012, y, txt, va="center", ha="left", fontsize=11,
                color=INK, fontweight="bold", zorder=4)
    ax.set_yticks([y for y, _ in ys])
    ax.set_yticklabels([r["label"] for _, r in ys], fontsize=11, color=INK)
    ax.invert_yaxis()
    ax.set_xlim(0, xmax)
    ax.set_xlabel(unit, fontsize=11, color=MUTED)
    ax.tick_params(axis="x", labelsize=10, colors=MUTED)
    ax.tick_params(axis="y", length=0)
    ax.grid(axis="x", color="#e6e8eb", zorder=0)
    for s in ("top", "right", "left"):
        ax.spines[s].set_visible(False)
    ax.spines["bottom"].set_color("#c9cdd2")
    ax.set_title(title, fontsize=12, color=INK, loc="left", pad=8)


def make_fig(headline, rows_per_row, ncols=1, ratios=None, left=0.25):
    """Figura de 1000 px de ancho con márgenes calculados en píxeles (título, ejes y pie no se pisan)."""
    import textwrap
    lines = textwrap.wrap(headline, 62)
    head_px, foot_px = 36 * len(lines) + 46, 100
    h_px = head_px + foot_px + int(46 * rows_per_row)
    fig = plt.figure(figsize=(10, h_px / DPI), facecolor="white")
    gs = fig.add_gridspec(len(ratios or [1]), ncols, height_ratios=ratios or [1], left=left, right=0.975,
                          top=1 - head_px / h_px, bottom=foot_px / h_px,
                          wspace=0.08 if ncols > 1 else 0, hspace=0.45)
    axes = [[fig.add_subplot(gs[r, c]) for c in range(ncols)] for r in range(len(ratios or [1]))]
    fig._vf = ("\n".join(lines), h_px)
    return fig, axes


def finish(fig, name, footer):
    import textwrap
    OUT.mkdir(parents=True, exist_ok=True)
    headline, h_px = fig._vf
    fig.text(0.02, 1 - 14 / h_px, headline, ha="left", va="top", fontsize=14, fontweight="bold", color=INK)
    fig.text(0.02, 12 / h_px, "\n".join(textwrap.wrap(footer, 125)), ha="left", va="bottom", fontsize=9, color=MUTED)
    fig.savefig(OUT / name, dpi=DPI, facecolor="white")
    plt.close(fig)
    print("ok", OUT.relative_to(ROOT) / name)


def hide_ylabels(ax):
    ax.set_yticklabels([""] * len(ax.get_yticks()))


# --- 2026-11-15: regresión con el preset UMA --------------------------------
def chart_regresion():
    rows = [
        row("A · fábrica\n(sin preset)", 30.51, 30.49, 30.53, GRAY, "30.51  FAIL"),
        row("B · preset UMA\n(botón de la GUI)", 42.71, 42.49, 42.73, BLUE, "42.71  PASS"),
        row("C · preset UMA\n(SCSKiller cerrado)", 43.17, 43.16, 43.22, BLUE, "43.17  PASS"),
    ]
    fig, ((ax,),) = make_fig("Sin preset la escena cae a 30.5 FPS (−28.7 %); con el preset UMA vuelve a la línea base", 3)
    panel(ax, rows, "FPS medio: mediana de 3 capturas de 120 s (bigote: mínimo–máximo)")
    ax.axvline(42.81, color=INK, ls="--", lw=1.2, zorder=1)
    ax.text(42.81, -0.6, "línea base 42.81", fontsize=9, color=INK, ha="center", va="bottom")
    finish(fig, "regresion-octopath.png",
           "2026-11-15 · Octopath Traveler II, D3D11, daemon apagado · fuente: 2026-11-15-octopath-regression.md "
           "(tabla de tandas); límite de la puerta −1 %.")


# --- 2026-11-20: FSE ----------------------------------------------------------
def chart_fse():
    rows_csv = list(csv.DictReader(open(MEAS / "assets/2026-11-20-fse/summary.csv")))

    def rng(cond):
        v = [float(r["avg_fps"]) for r in rows_csv if r["condition"] == cond]
        return min(v), max(v)
    (alo, ahi), (blo, bhi) = rng("A"), rng("B")
    fig, ((a1, a2),) = make_fig("Borrar los valores FSE cambia el modo de presentación, no los FPS (diferencia no significativa)",
                                2, ncols=2)
    panel(a1, [row("A · valores 2,1,1,0\n(Legacy Flip)", 30.20, alo, ahi, GRAY),
               row("B · valores borrados\n(Independent Flip)", 30.25, blo, bhi, BLUE)],
          "FPS medio (4 capturas; bigote: rango)")
    panel(a2, [row("A", 25.34, color=GRAY), row("B", 26.46, color=BLUE, text="26.46  (+4.4 %, ruido)")],
          "1 % Low agrupado")
    hide_ylabels(a2)
    finish(fig, "fse-octopath.png",
           "2026-11-20 · Octopath Traveler II sin preset UMA, ABBA · fuente: 2026-11-20-octopath-fse.md y "
           "assets/2026-11-20-fse/summary.csv (vfdev frames: «no cuenta»; IC95 del 1 % Low −2.3…+10.5 %).")


# --- 2026-11-22: F2.4 ---------------------------------------------------------
def chart_f2_4():
    data = list(csv.DictReader(open(MEAS / "assets/2026-11-22-octopath-f2-4/summary.csv")))

    def st(g):
        v = [float(r["avg_fps"]) for r in data if r["row"] == g]
        return statistics.median(v), min(v), max(v)
    groups = [("fábrica", "factory", GRAY, 27.84), ("streaming (9 líneas)", "streaming", BLUE, 27.70),
              ("recortes visuales\n(18 líneas)", "visual", BLUE, 38.59), ("AsyncCompute (2 líneas)", "async", BLUE, 27.72),
              ("preset completo\n(29 líneas)", "full", BLUE, 38.68)]
    fps_rows = [row(lb, *st(g), c) for lb, g, c, _ in groups]
    fps_rows += [None, row("completo, daemon\napagado", *st("reg-off"), GRAY), row("completo, daemon\nencendido", *st("reg-on"), BLUE)]
    low_rows = [row(lb, v, color=c) for lb, _, c, v in groups]
    low_rows += [None, row("", 38.40, color=GRAY), row("", 39.08, color=BLUE, text="39.08  (ruido)")]
    fig, ((a1, a2),) = make_fig("Todo el salto (30 → 43 FPS) viene de los 18 recortes visuales; el daemon sin carga no cambia nada medible",
                                7.5, ncols=2)
    panel(a1, fps_rows, "FPS medio (mediana; bigote: rango)")
    panel(a2, low_rows, "1 % Low agrupado")
    hide_ylabels(a2)
    finish(fig, "octopath-f2-4.png",
           "2026-11-22 · Octopath Traveler II, ABBA, 3 capturas de 120 s por condición · fuente: "
           "assets/2026-11-22-octopath-f2-4/summary.csv y tablas de 2026-11-22-octopath-f2-4.md.")


# --- 2026-11 factorial ------------------------------------------------------
def chart_factorial():
    clean = [("fábrica", 30.29, 26.18, GRAY), ("solo preset", 38.37, 23.05, BLUE), ("preset + daemon", 42.45, 32.96, BLUE)]
    load = [("base (sin protección)", 16.01, 11.06, GRAY), ("eco (EcoQoS)", 17.29, 12.34, BLUE),
            ("io (prioridad E/S)", 18.02, 14.30, BLUE), ("aff (afinidad CPU)", 33.72, 21.23, BLUE),
            ("all (todo junto)", 34.78, 26.19, BLUE)]
    fig, axes = make_fig("La afinidad de CPU duplica los FPS bajo carga, pero cada barra es UNA captura sin repetir",
                         9, ncols=2, ratios=[3, 5])
    for r, (rows, name) in enumerate(((clean, "Escena limpia"), (load, "Con 6 workers de Chromium"))):
        panel(axes[r][0], [row(lb, f, color=c) for lb, f, _, c in rows], f"{name}: FPS medio")
        panel(axes[r][1], [row(lb, lo, color=c) for lb, _, lo, c in rows], f"{name}: 1 % Low")
        hide_ylabels(axes[r][1])
    finish(fig, "octopath2-factorial.png",
           "2026-11 · Octopath Traveler II · fuente: tablas 2.1 y 2.2 de 2026-11-octopath2-factorial.md "
           "(1 captura de 20 s por condición, orden fijo, sin estadística; ver sus límites).")


# --- 2026-11-29: F5.1 ---------------------------------------------------------
def chart_f5():
    fig, ((a1, a2),) = make_fig("F5.1 no empeora los FPS con Chrome de fondo (−0.16 FPS, ruido): prueba de no regresión, no de ganancia",
                                2, ncols=2)
    panel(a1, [row("A · sin F5.1", 25.46, 25.18, 25.49, GRAY), row("B · con F5.1", 25.30, 25.03, 25.31, BLUE)],
          "FPS medio (mediana de 3; bigote: rango)")
    panel(a2, [row("A", 19.91, color=GRAY), row("B", 19.73, color=BLUE, text="19.73  (−0.9 %, ruido)")],
          "1 % Low agrupado")
    hide_ylabels(a2)
    finish(fig, "f5-reales.png",
           "2026-11-29 · Octopath Traveler II + Chrome (6 workers), ABBA, 3 capturas de 120 s · fuente: §1.2 de "
           "2026-11-29-f5-real-games.md (vfdev frames: «no cuenta»; IC95 del 1 % Low −6.2…+5.5 %).")


# --- resumen para verification-status.md (inglés) ------------------------------
def chart_summary():
    rows = [
        row("Unreal preset\nfactory → preset", 30.29, color=GRAY), row("", 42.89, color=BLUE, text="42.89  (+41.6 %)"),
        None,
        row("FSE registry values\n2,1,1,0 → deleted", 30.20, color=GRAY), row("", 30.25, color=BLUE, text="30.25  (+0.2 %, noise)"),
        None,
        row("Daemon, no load\noff → on", 42.55, color=GRAY), row("", 43.06, color=BLUE, text="43.06  (+1.2 %, noise)"),
        None,
        row("F5.1, Chrome load\nbefore → after", 25.46, color=GRAY), row("", 25.30, color=BLUE, text="25.30  (−0.6 %, noise)"),
        None,
        row("6 Chrome workers*\nbase → all", 16.01, color=GRAY), row("", 34.78, color=BLUE, text="34.78  (+117 %)*"),
    ]
    fig, ((ax,),) = make_fig("Octopath Traveler II: one proven gain (the Unreal preset); the rest is noise or not repeated", 14)
    panel(ax, rows, "Average FPS: grey = before / factory, blue = VegaFlow / after")
    finish(fig, "octopath-summary.png",
           "2026-11-15 to 2026-11-29 · sources: dated reports in docs/measurements/ (F2.4, FSE, F5.1, factorial). "
           "* one 20 s capture per condition, never repeated. Same FPS axis in every chart.")


# --- 2026-12-04: base M -------------------------------------------------------
def chart_base_m():
    # (FPS medio c1, c2), (1 % Low c1, c2) por lanzamiento; copiado de 2026-12-04-baseline-m.md
    caps = [((42.42, 42.39), (38.18, 38.46)), ((43.01, 43.03), (38.92, 39.51)), ((43.11, 43.08), (39.34, 39.88)),
            ((43.05, 43.04), (39.35, 39.75)), ((43.11, 43.12), (38.81, 39.66))]

    def rows(i):
        out = []
        for n, c in enumerate(caps, 1):
            v = c[i]
            out.append(row(f"Lanzamiento {n}" + (" (frío)" if n == 1 else ""), statistics.mean(v), min(v), max(v),
                           GRAY if n == 1 else BLUE))
        return out
    fig, ((a1, a2),) = make_fig("El primer lanzamiento en frío va 0.6 FPS más bajo y sube el ruido de 0.2 % a 1.7 %", 5,
                                ncols=2)
    panel(a1, rows(0), "FPS medio (2 × 125 s; bigote: rango)")
    panel(a2, rows(1), "1 % Low")
    hide_ylabels(a2)
    finish(fig, "base-m.png",
           "2026-12-04 · Octopath Traveler II, preset full, D3D11, daemon apagado · fuente: 2026-12-04-baseline-m.md; "
           "vfregress --make: ruido FPS 1.66 % con los 5 lanzamientos, 0.21 % sin el primero.")


# --- 2026-12-04: I1 resolución interna ----------------------------------------
def chart_i1():
    # (FPS medio, 1 % Low) de las 4 capturas por condición; copiado de 2026-12-04-i1-resolution.md
    caps = [("100 % (preset full)", GRAY, [(43.05, 36.61), (43.10, 39.13), (42.50, 36.20), (42.78, 39.06)]),
            ("85 % + TAAU", BLUE, [(46.24, 39.41), (46.49, 42.03), (46.20, 39.32), (46.18, 41.89)]),
            ("75 % + TAAU", BLUE, [(52.60, 44.53), (52.76, 47.30), (52.18, 44.37), (52.39, 47.12)]),
            ("85 % + FXAA", BLUE, [(53.13, 42.89), (53.32, 47.81), (52.75, 45.25), (53.00, 47.73)])]

    def rows(i):
        return [row(lb, statistics.mean(v), min(v), max(v), c)
                for lb, c, cs in caps for v in [[x[i] for x in cs]]]
    fig, ((a1, a2),) = make_fig("Bajar la resolución interna sube los FPS: +8 % al 85 % con TAAU y +22 a +24 % "
                                "al 75 % con TAAU o al 85 % con FXAA", 4.5, ncols=2)
    panel(a1, rows(0), "FPS medio (4 × 125 s; bigote: rango)")
    panel(a2, rows(1), "1 % Low")
    hide_ylabels(a2)
    finish(fig, "i1-resolucion.png",
           "2026-12-04 · Octopath Traveler II, preset full, D3D11, daemon apagado, ABCDDCBA con un lanzamiento de "
           "calentamiento que no cuenta · fuente: 2026-12-04-i1-resolution.md. Menos resolución = imagen menos nítida.")


def chart_i1d():
    # (FPS medio, 1 % Low) de las 6 capturas por condición; copiado de 2026-12-04-i1-resolution.md (i1d)
    caps = [("Daemon, preset full", GRAY, [(42.85, 35.53), (42.94, 38.95), (42.88, 36.89), (43.02, 38.95),
                                          (42.69, 37.44), (42.67, 37.12)]),
            ("Daemon + opción 85 % FXAA", BLUE, [(53.35, 44.99), (53.56, 47.98), (53.41, 45.85), (53.26, 44.76),
                                                (53.01, 45.09), (53.24, 47.78)])]

    def rows(i):
        return [row(lb, statistics.mean(v), min(v), max(v), c)
                for lb, c, cs in caps for v in [[x[i] for x in cs]]]
    fig, ((a1, a2),) = make_fig("La opción del daemon da lo mismo que la edición a mano: +24 % de FPS medio "
                                "y +23 % de 1 % Low", 2.5, ncols=2)
    panel(a1, rows(0), "FPS medio (6 × 120 s; bigote: rango)")
    panel(a2, rows(1), "1 % Low")
    hide_ylabels(a2)
    finish(fig, "i1d-daemon.png",
           "2026-12-04 · Octopath Traveler II, D3D11, daemon encendido, 3 lanzamientos por condición intercalados "
           "tras uno de calentamiento · fuente: 2026-12-04-i1-resolution.md (i1d). vfregress: PASS.")


# --- 2026-12-04: A3a prototipo WebView2 frente a la ventana Win32 -------------
def chart_webview2():
    # MB copiados de 2026-12-04-webview2-prototype.md (trabajo gui-mem y webproto, laptop, ventana abierta).
    win32_ws, win32_pv = 26.39, 6.54
    web_ws, web_pv = 309.38, 67.78
    fig, ((a1, a2),) = make_fig("La ventana WebView2 ocupa unas 12 veces la memoria de la ventana Win32 actual "
                                "(working set) y unas 10 veces la privada", 2.5, ncols=2)
    rows_ws = [row("Win32/GDI\n(--gui, 1 proceso)", win32_ws, color=GRAY, text=f"{win32_ws:.1f} MB"),
               row("WebView2\n(exe + 6 msedgewebview2)", web_ws, color=BLUE, text=f"{web_ws:.1f} MB")]
    rows_pv = [row("Win32/GDI", win32_pv, color=GRAY, text=f"{win32_pv:.1f} MB"),
               row("WebView2", web_pv, color=BLUE, text=f"{web_pv:.1f} MB")]
    panel(a1, rows_ws, "Working set total", unit="MB", xmax=380)
    panel(a2, rows_pv, "Privado (working set privado)", unit="MB", xmax=85)
    hide_ylabels(a2)
    finish(fig, "webview2-prototipo.png",
           "2026-12-04 · laptop de pruebas, WebView2 Runtime 158.0.4370.61, daemon de prueba con --observe · "
           "fuente: 2026-12-04-webview2-prototype.md. Una lectura por ventana tras asentarse; escalas distintas por panel.")

# --- 2026-12-05: I2 lector de disco de fondo, sin y con prioridad de E/S muy baja --
def chart_i2_disco():
    # (FPS medio, 1 % Low) de las 3 capturas por condición; copiado de 2026-12-05-i2-background-disk.md
    caps = [("Sin lector de fondo", GRAY, [(29.85, 27.35), (29.76, 25.90), (29.80, 27.29)]),
            ("Lector, E/S normal", BLUE, [(28.87, 26.35), (28.85, 26.24), (28.89, 26.21)]),
            ("Lector, E/S muy baja", BLUE, [(28.86, 26.03), (28.86, 26.27), (28.88, 26.36)])]

    def rows(i):
        return [row(lb, statistics.mean(v), min(v), max(v), c)
                for lb, c, cs in caps for v in [[x[i] for x in cs]]]
    fig, ((a1, a2),) = make_fig("El lector de fondo quita ~1 FPS; bajarle la prioridad de disco no lo devuelve "
                                "(diferencia 0,03 %, dentro del ruido)", 3, ncols=2)
    panel(a1, rows(0), "FPS medio (3 × 60 s; bigote: rango)", xmax=40)
    panel(a2, rows(1), "1 % Low", xmax=40)
    hide_ylabels(a2)
    finish(fig, "i2-disco-fondo.png",
           "2026-12-05 · Octopath Traveler II, D3D11, Engine.ini de fábrica (escena cerca de 30 FPS), daemon apagado, "
           "lector de 1,4 GB/s sin caché, condiciones rotadas · fuente: 2026-12-05-i2-background-disk.md.")


def chart_recortes_niveles():
    # (FPS medio, 1 % Low) de las 4 capturas por condición; copiado de 2026-12-05-cut-levels.md
    caps = [("Fábrica", GRAY, [(29.81, 26.33), (29.87, 27.07), (29.95, 25.76), (30.12, 27.39)]),
            ("Solo sombras (6)", BLUE, [(30.90, 25.82), (31.05, 27.80), (30.70, 26.52), (30.86, 27.82)]),
            ("Solo luz (5)", BLUE, [(34.92, 29.65), (34.97, 31.17), (35.25, 31.80), (35.28, 31.89)]),
            ("Solo posproceso (7)", BLUE, [(34.06, 30.33), (34.08, 30.75), (33.50, 28.31), (33.78, 30.52)]),
            ("Los 18 juntos", BLUE, [(41.93, 34.60), (42.02, 37.27), (42.67, 38.04), (42.79, 38.01)])]

    def rows(i):
        return [row(lb, statistics.mean(v), min(v), max(v), c)
                for lb, c, cs in caps for v in [[x[i] for x in cs]]]
    fig, ((a1, a2),) = make_fig("Luz (+17 %) y posproceso (+13 %) dan casi toda la ganancia; las sombras, +3 %", 5, ncols=2)
    panel(a1, rows(0), "FPS medio (4 × 120 s; bigote: rango)", xmax=50)
    panel(a2, rows(1), "1 % Low", xmax=50)
    hide_ylabels(a2)
    finish(fig, "recortes-niveles.png",
           "2026-12-05 · Octopath Traveler II, D3D11, cada grupo de recortes solo sobre el Engine.ini de fábrica, "
           "daemon apagado, ABBA de 2 lanzamientos por condición · fuente: 2026-12-05-cut-levels.md.")


def chart_tope_fps():
    # (FPS medio, 1 % Low) de las 6 capturas por condición; copiado de 2026-12-05-fps-cap.md
    caps = [("Preset completo", GRAY, [(42.18, 34.12), (42.26, 36.59), (42.02, 35.31), (42.14, 37.38),
                                       (42.16, 36.98), (42.19, 36.69)]),
            ("Con t.MaxFPS=39", BLUE, [(42.00, 36.81), (42.01, 37.23), (42.24, 35.43), (42.53, 37.85),
                                       (41.88, 33.86), (42.00, 34.71)])]

    def rows(i):
        return [row(lb, statistics.mean(v), min(v), max(v), c)
                for lb, c, cs in caps for v in [[x[i] for x in cs]]]
    fig, ((a1, a2),) = make_fig("t.MaxFPS=39 en Engine.ini no limita: sigue en 42 FPS", 3, ncols=2)
    panel(a1, rows(0), "FPS medio (6 × 120 s; bigote: rango)", xmax=50)
    panel(a2, rows(1), "1 % Low", xmax=50)
    hide_ylabels(a2)
    finish(fig, "tope-fps.png",
           "2026-12-05 · Octopath Traveler II, D3D11, preset completo con y sin t.MaxFPS=39, daemon apagado, "
           "ABBA de 3 lanzamientos por condición · fuente: 2026-12-05-fps-cap.md.")


def chart_calor():
    # Series temporal (no barras): la pregunta es si el límite baja de 100 en algún momento de la sesión.
    data = list(csv.DictReader(open(MEAS / "assets/2026-12-05-calor-octopath/heatlog.csv")))
    t = [float(r["t_s"]) / 60 for r in data]
    fig, ((a1,), (a2,)) = make_fig("15 min de Octopath a 73–83 °C: ninguna muestra con límite térmico ni de rendimiento",
                                   7, ratios=[1, 1])
    a1.plot(t, [float(r["temp_k"]) - 273.15 for r in data], color=BLUE, lw=1.6)
    a1.set_ylim(60, 100)
    a1.set_title("Temperatura de la zona térmica (°C)", fontsize=12, color=INK, loc="left", pad=8)
    for key, label, color in (("passive_limit", "% Passive Limit", BLUE), ("perf_limit", "% Performance Limit", GRAY)):
        a2.plot(t, [float(r[key]) for r in data], color=color, lw=1.6, label=label)
    a2.set_ylim(0, 110)
    a2.legend(loc="lower right", fontsize=10, frameon=False)
    a2.set_title("Límites (100 = sin límite; el aviso cuenta las muestras < 100)", fontsize=12, color=INK, loc="left", pad=8)
    for ax in (a1, a2):
        ax.set_xlim(0, 15)
        ax.tick_params(labelsize=10, colors=MUTED)
        ax.grid(color="#e6e8eb", zorder=0)
        for s in ("top", "right"):
            ax.spines[s].set_visible(False)
    a2.set_xlabel("minutos", fontsize=11, color=MUTED)
    finish(fig, "calor-octopath.png",
           "2026-12-05 · Octopath Traveler II, D3D11, daemon apagado, 450 muestras PDH cada 2 s · "
           "fuente: assets/2026-12-05-calor-octopath/heatlog.csv.")


def chart_calor_cpu():
    # Same question as chart_calor, under the worst CPU load: does any limit counter drop below 100?
    data = list(csv.DictReader(open(MEAS / "assets/2026-12-06-calor-cpu/heatlog.csv")))
    t = [float(r["t_s"]) / 60 for r in data]
    fig, ((a1,), (a2,), (a3,)) = make_fig("10 min de CPU al 100 % a 77–84 °C: ninguna muestra con límite; "
                                          "la frecuencia baja sola del 132 % al 106 %", 10.5, ratios=[1, 1, 1])
    a1.plot(t, [float(r["temp_k"]) - 273.15 for r in data], color=BLUE, lw=1.6)
    a1.set_ylim(60, 100)
    a1.set_title("Temperatura de la zona térmica (°C)", fontsize=12, color=INK, loc="left", pad=8)
    a2.plot(t, [float(r["proc_perf"]) for r in data], color=BLUE, lw=1.6)
    a2.set_ylim(80, 140)
    a2.set_title("% Processor Performance (100 = frecuencia base)", fontsize=12, color=INK, loc="left", pad=8)
    for key, label, color in (("passive_limit", "% Passive Limit", BLUE), ("perf_limit", "% Performance Limit", GRAY)):
        a3.plot(t, [float(r[key]) for r in data], color=color, lw=1.6, label=label)
    a3.set_ylim(0, 110)
    a3.legend(loc="lower center", ncol=3, fontsize=10, frameon=False)
    a3.set_title("Límites (100 = sin límite; el aviso cuenta las muestras < 100)", fontsize=12, color=INK, loc="left", pad=8)
    for ax in (a1, a2, a3):
        ax.set_xlim(0, 10)
        ax.tick_params(labelsize=10, colors=MUTED)
        ax.grid(color="#e6e8eb", zorder=0)
        for s in ("top", "right"):
            ax.spines[s].set_visible(False)
    a3.set_xlabel("minutos", fontsize=11, color=MUTED)
    finish(fig, "calor-cpu.png",
           "2026-12-06 · 12 bucles de PowerShell (uno por CPU lógica), sin juego, enchufado, 245 muestras CIM cada ~2,4 s · "
           "fuente: assets/2026-12-06-calor-cpu/heatlog.csv.")


def chart_purga_standby():
    # Bars per arm from summary.csv, plus the memory log so the reader sees both arms really differed in free RAM.
    src = MEAS / "assets/2026-12-06-purga-standby"
    runs = list(csv.DictReader(open(src / "summary.csv")))

    def rows(key):
        out = []
        for mode, label, color in (("off", "Sin purga", GRAY), ("on", "Con purga", BLUE)):
            v = [float(r[key]) for r in runs if r["mode"] == mode]
            out.append(row(label, statistics.mean(v), min(v), max(v), color))
        return out
    mem = [r for r in csv.DictReader(open(src / "memlog.csv")) if int(r["t_s"]) >= 256]  # 256 s = start of b01
    t = [(int(r["t_s"]) - 256) / 60 for r in mem]
    fig, ((a1, a2), (a3, _)) = make_fig("La purga de standby libera memoria pero no sube los FPS: "
                                        "29,60 frente a 29,66, y un cuadro de ~62 ms en 2 de 4 purgas",
                                        8, ncols=2, ratios=[1, 1.4])
    panel(a1, rows("avg_fps"), "FPS medio (4 × 150 s; bigote: rango)", xmax=40)
    panel(a2, rows("fps_1pct_low"), "1 % Low", xmax=40)
    hide_ylabels(a2)
    _.remove()
    a3.set_position([0.07, a3.get_position().y0, 0.905, a3.get_position().height])
    a3.plot(t, [int(r["free_mb"]) for r in mem], color=BLUE, lw=1.4, label="Libre (MB)")
    a3.plot(t, [int(r["standby_mb"]) for r in mem], color=GRAY, lw=1.4, label="Standby (MB)")
    for i, r in enumerate(mem):
        if r["mode"] == "on" and (i == 0 or mem[i - 1]["mode"] != "on"):
            j = next((k for k in range(i, len(mem)) if mem[k]["mode"] != "on"), len(mem) - 1)
            a3.axvspan(t[i], t[j], color=BLUE, alpha=0.07, lw=0)
    a3.set_xlim(0, t[-1])
    a3.set_ylim(0, 4500)
    a3.set_title("Memoria en las 8 capturas, MB (línea azul: libre; gris: standby; franjas: con purga)", fontsize=12, color=INK, loc="left", pad=8)
    a3.set_xlabel("minutos", fontsize=11, color=MUTED)
    a3.tick_params(labelsize=10, colors=MUTED)
    a3.grid(color="#e6e8eb", zorder=0)
    for s in ("top", "right"):
        a3.spines[s].set_visible(False)
    finish(fig, "purga-standby.png",
           "2026-12-06 · Octopath Traveler II, D3D11, un lanzamiento, carga de memoria al 80 % en uso, ABBA de 8 capturas, "
           "regla de purga del daemon replicada en PowerShell · fuente: assets/2026-12-06-purga-standby/.")


def chart_reinicio():
    # One launch per boot: stock, MPO off, stock again. The memory panel shows why the RAM settings were never exercised.
    src = MEAS / "assets/2026-12-06-reinicio"
    runs = list(csv.DictReader(open(src / "summary.csv")))
    arms = (("rb1", "Stock (arranque 1)", GRAY), ("rb2", "MPO apagado (arranque 2)", BLUE), ("rb3", "Stock (arranque 3)", GRAY))

    def rows(key):
        out = []
        for boot, label, color in arms:
            v = [float(r[key]) for r in runs if r["boot"] == boot]
            out.append(row(label, statistics.mean(v), min(v), max(v), color))
        return out
    fig, ((a1, a2), (a3, _)) = make_fig("Apagar MPO no sube los FPS: 29,96 frente a 30,14 de los dos arranques stock; "
                                        "el juego presenta en Legacy Flip, donde MPO no actúa", 8.5, ncols=2, ratios=[1, 1.4])
    panel(a1, rows("avg_fps"), "FPS medio (3 × 120 s; bigote: rango)", xmax=40)
    panel(a2, rows("fps_1pct_low"), "1 % Low", xmax=40)
    hide_ylabels(a2)
    _.remove()
    a3.set_position([0.07, a3.get_position().y0, 0.905, a3.get_position().height])
    for (boot, label, color), ls in zip(arms, ("-", "-", "--")):
        mem = list(csv.DictReader(open(src / f"memlog-{boot}.csv")))
        a3.plot([int(r["t_s"]) / 60 for r in mem], [int(r["commit_pct"]) for r in mem], color=color, lw=1.4, ls=ls, label=label)
    a3.axhline(92, color=INK, lw=1, ls=":")
    a3.text(0.2, 93, "92 %: tope de carga sin rozar el límite de commit", fontsize=10, color=INK)
    a3.set_ylim(40, 100)
    a3.legend(loc="lower center", ncol=3, fontsize=10, frameon=False)
    a3.set_title("Commit en uso, % del límite (16 813 MB): el juego solo ya lo lleva al 75–84 %", fontsize=12, color=INK, loc="left", pad=8)
    a3.set_xlabel("minutos desde el inicio del registro", fontsize=11, color=MUTED)
    a3.tick_params(labelsize=10, colors=MUTED)
    a3.grid(color="#e6e8eb", zorder=0)
    for s in ("top", "right"):
        a3.spines[s].set_visible(False)
    finish(fig, "reinicio-mpo.png",
           "2026-12-06 · Octopath Traveler II, D3D11, un lanzamiento por arranque, OverlayTestMode=5 solo en el arranque 2, "
           "registro de memoria PDH cada ~2 s · fuente: assets/2026-12-06-reinicio/.")


def chart_dxvk():
    # ABBA across four launches: native D3D11, DXVK-GPLAsync twice, native again (both arms without the SCSKiller proxy).
    runs = list(csv.DictReader(open(MEAS / "assets/2026-12-06-dxvk/summary.csv")))
    arms = (("dx1", "D3D11 nativo (1.º)", GRAY), ("dx2", "DXVK-GPLAsync (2.º)", BLUE),
            ("dx3", "DXVK-GPLAsync (3.º)", BLUE), ("dx4", "D3D11 nativo (4.º)", GRAY))

    def rows(key):
        out = []
        for job, label, color in arms:
            v = [float(r[key]) for r in runs if r["job"] == job]
            out.append(row(label, statistics.mean(v), min(v), max(v), color))
        return out
    fig, ((a1, a2),) = make_fig("DXVK-GPLAsync baja los FPS un 16 % (25,31 frente a 30,21) y el 1 % Low un 19 %; "
                             "el juego pasa de Legacy Flip a una copia compuesta", 4.6, ncols=2)
    panel(a1, rows("avg_fps"), "FPS medio (3 × 120 s; bigote: rango)", xmax=40)
    panel(a2, rows("fps_1pct_low"), "1 % Low", xmax=40)
    hide_ylabels(a2)
    finish(fig, "dxvk-gplasync.png",
           "2026-12-06 · Octopath Traveler II, Engine.ini de fábrica, daemon apagado, sin el proxy de SCSKiller en ambos brazos, "
           "DXVK-GPLAsync 2.5.3-1 con enableAsync y gplAsyncCache · fuente: assets/2026-12-06-dxvk/.")


def chart_endfield():
    # Two interleaved ABBA jobs with the game already open: no load (3 x 90 s) and Chrome load (5 x 120 s).
    runs = list(csv.DictReader(open(MEAS / "assets/2026-12-11-endfield/summary.csv")))

    def rows(key):
        out = []
        for load, load_label in (("none", "Sin carga"), ("chrome", "Con Chrome")):
            for cond, label, color in (("off", "sin VegaFlow", GRAY), ("on", "con VegaFlow", BLUE)):
                v = [float(r[key]) for r in runs if r["load"] == load and r["condition"] == cond]
                out.append(row(f"{load_label}, {label}", statistics.mean(v), min(v), max(v), color))
        return out
    fig, ((a1, a2),) = make_fig("Arknights: Endfield: sin carga VegaFlow no cambia nada; con Chrome de fondo "
                             "sube los FPS de 15,1 a 26,6 (+75 %)", 3.4, ncols=2)
    panel(a1, rows("avg_fps"), "FPS medio (bigote: rango)", xmax=40)
    panel(a2, rows("fps_1pct_low"), "1 % Low", xmax=40)
    hide_ylabels(a2)
    finish(fig, "endfield-ab.png",
           "2026-12-11 · Arknights: Endfield (Unity, DirectX 11, anti-cheat ACE), personaje quieto, Legacy Flip, "
           "daemon 0.5.0; sin carga 3 × 90 s, con Chrome (6 workers) 5 × 120 s · fuente: assets/2026-12-11-endfield/.")


def chart_endfield_1213():
    # Five interleaved off/on pairs (120 s each) with the daemon seeing the game session; Vulkan, borderless.
    runs = list(csv.DictReader(open(MEAS / "assets/2026-12-13-endfield/summary.csv")))

    def rows(key):
        out = []
        for cond, label, color in (("off", "sin VegaFlow", GRAY), ("on", "con VegaFlow", BLUE)):
            v = [float(r[key]) for r in runs if r["condition"] == cond]
            out.append(row(label, statistics.mean(v), min(v), max(v), color))
        return out
    fig, ((a1, a2),) = make_fig("Arknights: Endfield con la detección corregida: VegaFlow sube los FPS medios de 17,0 a 29,9 "
                             "(+76 %) y el 1 % Low de 14,8 a 22,4 (+51 %)", 2.6, ncols=2)
    panel(a1, rows("avg_fps"), "FPS medio (bigote: rango)", xmax=40)
    panel(a2, rows("fps_1pct_low"), "1 % Low", xmax=40)
    hide_ylabels(a2)
    finish(fig, "endfield-1213.png",
           "2026-12-13 · Arknights: Endfield (Unity, Vulkan, anti-cheat ACE), personaje quieto, Legacy Flip, Chrome de fondo, "
           "5 pares × 120 s intercalados · fuente: assets/2026-12-13-endfield/.")


def chart_matriz():
    # Every effect is copied from its dated report (column fuente); metrics and scenes differ, so each bar says both.
    rows = [r for r in csv.DictReader(open(MEAS / "assets/2026-12-11-matriz-funciones/matriz.csv")) if r["efecto_pct"]]
    color = {"mejora": BLUE, "empeora": "#cf222e", "igual": GRAY, "no concluyente": "#bf8700"}
    lim = 70
    fig, ((ax,),) = make_fig("Qué función mueve los FPS: el aislamiento con carga (+80 % medido solo), los recortes de "
                             "Unreal y la resolución interna suben; confinar el juego y DXVK bajan; el resto da igual "
                             "o no es concluyente",
                             len(rows) * 0.75, left=0.32)
    for y, r in enumerate(rows):
        v = float(r["efecto_pct"])
        ax.barh(y, max(-lim, min(lim, v)), color=color[r["veredicto"]], height=0.62, zorder=2)
        # Text always to the right of the bar's positive end, so negative values never cover the row labels.
        txt = f"{v:+.1f} % {r['metrica']}".replace(".", ",") + (" (cortada)" if abs(v) > lim else "")
        ax.text(max(0, min(lim, v)) + 1.5, y, txt, va="center", ha="left", fontsize=9.5, color=INK, zorder=4)
    ax.set_yticks(range(len(rows)))
    ax.set_yticklabels([f"{r['funcion']}\n{r['escenario']}" for r in rows], fontsize=8.5, color=INK, linespacing=1.1)
    ax.invert_yaxis()
    ax.set_xlim(-30, lim + 45)
    ax.axvline(0, color=INK, lw=1)
    ax.axvspan(-3, 3, color="#eef1f4", zorder=0)
    ax.set_xlabel("efecto frente a sin la función (%) · franja gris: ±3 %", fontsize=10, color=MUTED, labelpad=2)
    ax.tick_params(axis="y", length=0)
    for sp in ("top", "right", "left"):
        ax.spines[sp].set_visible(False)
    finish(fig, "matriz-funciones.png",
           "2026-12-11 · Azul mejora, rojo empeora, gris igual, ocre no concluyente. Cada barra cita su informe en "
           "assets/2026-12-11-matriz-funciones/matriz.csv; drawstress es sintético, Octopath y Endfield son juegos reales. "
           "F1c: cada función sola en Octopath con Chrome, ABBA 6 + 6 × 60 s. Endfield: solo el daemon entero.")


def chart_shader_cache():
    # One condition per driver start (Windows reboot for r1 and r2, GPU driver restart for r3); b01 is the first launch
    # after moving DxCache aside (cold), b02 the next one (warm).
    runs = list(csv.DictReader(open(MEAS / "assets/2026-12-13-shader-cache/summary.csv")))
    arms = (("r1", "cold", "0x3100 fábrica, frío", GRAY), ("r1", "warm", "0x3100 fábrica, caliente", GRAY),
            ("r2", "cold", "0x3200 forzada, frío", BLUE), ("r2", "warm", "0x3200 forzada, caliente", BLUE),
            ("r3", "cold", "0x3100 control, frío", GRAY), ("r3", "warm", "0x3100 control, caliente", GRAY))

    def rows(key):
        out = []
        for i, (run, state, label, color) in enumerate(arms):
            if i and i % 2 == 0:
                out.append(None)
            v = [float(r[key]) for r in runs if r["run"] == run and r["state"] == state]
            out.append(row(label, statistics.mean(v), min(v), max(v), color))
        return out
    fig, ((a1, a2),) = make_fig("Forzar la caché de shaders de AMD (0x3200) no cambia los FPS ni el 1 % Low, "
                                "y el arranque en frío tampoco se separa del caliente", 7.2, ncols=2, left=0.27)
    panel(a1, rows("avg_fps"), "FPS medio (2 × 120 s; bigote: rango)", xmax=40)
    panel(a2, rows("fps_1pct_low"), "1 % Low", xmax=40)
    hide_ylabels(a2)
    finish(fig, "cache-shaders.png",
           "2026-12-13 · Octopath Traveler II, Engine.ini de fábrica, daemon apagado, SCSKiller activo, escena limitada por "
           "la GPU (~30 FPS) · 31 frente a 32: 1 % Low +0,9 % (IC95 −3,0 a +4,7) · fuente: assets/2026-12-13-shader-cache/.")


def chart_aislamiento_1214():
    # Same A/B in both games: background_isolation false (A) against true (B), purge and UMA guard off in both,
    # five interleaved pairs of 120 s; Endfield also without background load.
    runs = list(csv.DictReader(open(MEAS / "assets/2026-12-14-isolation/summary.csv")))
    groups = (("endfield", "chrome", "Endfield + Chrome"), ("endfield", "none", "Endfield sin carga"),
              ("octopath", "chrome", "Octopath II + Chrome"))

    def rows(key):
        out = []
        for i, (game, load, name) in enumerate(groups):
            if i:
                out.append(None)
            for cond, label, color in (("off", "sin aislar", GRAY), ("on", "aislado", BLUE)):
                v = [float(r[key]) for r in runs if r["game"] == game and r["load"] == load and r["condition"] == cond]
                out.append(row(f"{name}, {label}", statistics.mean(v), min(v), max(v), color))
        return out
    fig, ((a1, a2),) = make_fig("Con Chrome de fondo, aislar los procesos casi duplica los FPS en los dos juegos "
                                "(Endfield +74 %, Octopath II +89 %); sin carga no cambia nada", 5.6, ncols=2, left=0.3)
    panel(a1, rows("avg_fps"), "FPS medio (bigote: rango)", xmax=40)
    panel(a2, rows("fps_1pct_low"), "1 % Low", xmax=40)
    hide_ylabels(a2)
    finish(fig, "aislamiento-1214.png",
           "2026-12-13/14 · Endfield 1.7.3 (Unity, Vulkan, ACE) y Octopath Traveler II (Unreal, DX11), Legacy Flip, "
           "5 pares × 120 s ABBA; A/B solo de background_isolation · fuente: assets/2026-12-14-isolation/.")


if __name__ == "__main__":
    for f in (chart_regresion, chart_fse, chart_f2_4, chart_factorial, chart_f5, chart_summary, chart_base_m,
              chart_i1, chart_i1d, chart_webview2, chart_i2_disco, chart_recortes_niveles, chart_tope_fps, chart_calor,
              chart_calor_cpu, chart_purga_standby, chart_reinicio, chart_dxvk, chart_endfield, chart_endfield_1213, chart_matriz,
              chart_shader_cache, chart_aislamiento_1214):
        f()
