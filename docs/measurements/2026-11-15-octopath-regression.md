# Octopath Traveler II regression with the UMA preset (2026-11-15)

> **Note:** this dated report records the measurement as it was taken; the living summary is [Verification status](./verification-status.md).

**Reader:** whoever interprets the Octopath regression gate (`scripts/remote/baselines/octopath_world.json`).

![Octopath average FPS bars: factory 30.51 (FAIL), UMA preset 42.71 and 43.17 (PASS), baseline 42.81](img/regresion-octopath.png)
> Chart generated with `python3 scripts/charts/measurement_charts.py` from the figures in this report; the tables below do not change.

## What was measured
The baseline scene (autosave, night, character standing still, D3D11), with `vfdev run ab` (3 repetitions of 120 s, 1 warm-up, no load) and `vfdev regress` against the baseline. Three batches, all with the daemon off in the "off" captures:

| Batch | Game's `Engine.ini` | Average FPS (3 "off" captures) | `vfdev regress` verdict |
|---|---|---|---|
| A | factory (no preset) | 30.49 · 30.53 · 30.51 | **FAIL**: 30.51 against 42.81 (-28.74 %); 1 % Low 28.15 against 34.40 (-18.15 %) |
| B | UMA preset applied with the "Aplicar Preset APU" button of the GUI | 42.49 · 42.73 · 42.71 | **PASS**: 42.71 against 42.81 (-0.23 %, limit -1.00 %); 1 % Low 38.68 against 34.40 (+12.45 %) |
| C | UMA preset (copy of the `Engine.ini` the GUI left in batch B), **SCSKiller closed** and its `d3d11.dll` moved out of the folder | 43.17 · 43.22 · 43.16 | **PASS**: 43.17 against 42.81 (+0.84 %, limit -1.00 %); grouped 1 % Low 39.46 against 34.40 (+14.70 %) |

In batch B the captures with the daemon on gave 43.13 · 43.07 · 43.05 FPS (`Hardware: Independent Flip`); the "off" ones came out as `Hardware: Legacy Flip`, as in the baseline. In batch C, 43.63 · 43.79 · 43.68 with the daemon on (Independent Flip) and the "off" ones back on Legacy Flip.

> **Note (2026-11-15, phase G, version 0.2.0):** the "Aplicar Preset APU" button of this measurement no longer exists. On the new GUI's Games screen the buttons are "Aplicar perfil", "Volver al archivo original" and "Me fue mal en este juego". The batches above were made with the previous GUI; this folder has no repetition with the new one. The original text is not changed.

## What it means
- The baseline was taken with the preset on. Without it, the scene is limited by the GPU (the machine's overlay showed GPU at 100 % and 30 FPS; `FrameRateLimit=60` in `GameUserSettings.ini`, so it is not a game cap).
- With the preset applied by the GUI itself, the scene returns to the baseline. That checks that "Aplicar Preset APU" still works on a real game.

## Limits
- Each batch is 3 captures from **a single launch** of the game, not 3 launches.
- **SCSKiller in batches A and B.** The baseline says "no SCSKiller"; in A and B its `d3d11.dll` came back into the game folder at 02:23:20 because the program was still open. Batch C was repeated with the program closed, the file renamed and checked 15 s later: the result is the same (PASS, +0.84 % in average FPS), so SCSKiller does not explain the difference. The 1 % Low stays above the baseline in B and in C (+12 % and +15 %); why was not investigated.
- Batch C applied the preset by copying the `Engine.ini` from batch B, not with the GUI button.
- Windows 10.0.26300; PresentMon 2.6 according to `docs/measurements/2026-11-ab-daemon.md`.
- Nothing was tested on Zenless Zone Zero.
