# Unreal visual cuts by group in Octopath Traveler II (2026-12-05)

> **Note:** this dated report records the measurement as it was taken; the living summary is [Verification status](./verification-status.md).

**Reader:** anyone deciding which visual cuts of the Unreal preset to keep, remove or offer separately.

![Bars of average FPS and 1 % Low: factory 29.94; shadows only 30.88; light only 35.11; post-process only 33.86; all 18 together 42.35](img/recortes-niveles.png)
> Chart generated with `python3 scripts/charts/measurement_charts.py` from the figures in this report (average of the 4 captures; the `vfdev frames` figures group the frames and come out a few hundredths different).

## What was measured

- **Input:** Octopath on the desktop (session 1), daemon off, SCSKiller active, same saved scene. Each condition writes only its group of cuts into the factory `Engine.ini`; `octo.ps1` saves the original and returns it at the end.
- **The 18 visual cuts of the preset** (`src/optimize/steam/engine_presets.cpp`, lines 172-189), split into three groups:
  - `vshadow` (6): the `r.Shadow.*` lines.
  - `vlight` (5): translucency light volume, volumetric fog, SSR and the 2 ambient occlusion ones.
  - `vpost` (7): colour fringe, grain, motion blur, depth of field, bloom, antialiasing and anisotropy.
  - `visual`: all 18 together; `factory`: no block.
- **ABBA order:** `factory,vshadow,vlight,vpost,visual,visual,vpost,vlight,vshadow,factory`, with one warm-up launch that does not count; 2 captures of 120 s per launch, so 4 captures per condition.
- Command: `vfdev octo Conditions=<the above> Prefix=tier Captures=2 Seconds=120 Warmup=0 WarmLaunch=1` (job `j20261205T092721-5b57a5`). All captures in Legacy Flip and with the written lines read back after startup (6, 5, 7 and 18).

## Results

`vfdev frames` against `factory` (29.91 average FPS and 26.59 1 % Low, with the frames grouped):

| Group | Average FPS | Change | 1 % Low | Change (IC95) | 1 % Low verdict |
|---|---|---|---|---|---|
| Shadows only (6) | 30.88 | +3.24 % | 26.92 | +1.27 % (−3.2 to +5.8) | does not count |
| Light only (5) | 35.11 | +17.38 % | 31.08 | +16.90 % (+12.1 to +21.5) | counts |
| Post-process only (7) | 33.92 | +13.41 % | 29.84 | +12.22 % (+8.3 to +16.2) | counts |
| All 18 together | 42.35 | +41.57 % | 36.80 | +38.42 % (+33.0 to +43.5) | counts |

- On average FPS the ranges of each group do not overlap with those of factory, but the tool marks it "does not count" because it asks for 5 captures per condition and there are only 4 here.

## Reading

- **Before:** it was known that all 18 together give a lot (F2, I1), without knowing which ones.
- **Now:** light (5 lines) and post-process (7) give almost all the gain; shadows give +3 % average FPS and nothing measurable on 1 % Low.
- The groups reinforce each other: separately they multiply to +37 % (1.032 × 1.174 × 1.134), and together they give +41.6 %.
- **Label: measured.** If they are ever offered separately, shadows are the first candidates to stay at factory quality, because they are the ones that gain least.
- Image quality was not measured, which is what each group costs.

## Limits

- One scene, one game and one job; 4 captures per condition, no temperature.
- The full preset also includes streaming and async (I1 and F2); here each group runs alone, without them.

## Wrap-up

- `octo` closed the game and returned the `Engine.ini` (SHA-256 `678E18A4…F817B`, same as the original).
- Files on the Mac: `build/tier/tier-*.csv` (outside git).
