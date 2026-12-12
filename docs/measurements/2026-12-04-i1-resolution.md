# Internal resolution in Octopath Traveler II: 100, 85 and 75 % (2026-12-04)

> **Note:** this dated report records the measurement as it was taken; the living summary is [Verification status](./verification-status.md).

**Reader:** anyone deciding whether VegaFlow should offer an internal resolution option for Unreal games (idea I1 of the plan).

![Bars of average FPS and 1 % Low per condition: 100 % 42.86; 85 % TAAU 46.28; 75 % TAAU 52.48; 85 % FXAA 53.05](img/i1-resolucion.png)
> Chart generated with `python3 scripts/charts/measurement_charts.py` from the figures in this report; the tables below do not change.

## What was measured

Same scene as the [M baseline](./2026-12-04-baseline-m.md): autosave in the world, D3D11, 1920×1080, daemon off and SCSKiller active. Four conditions, all on the `full` preset (29 lines in `[SystemSettings]` of `Engine.ini`):

| Condition | Lines it adds to `full` |
|---|---|
| `full` (100 %) | none (`r.DefaultFeature.AntiAliasing=1`, FXAA) |
| `fullres85` | `r.ScreenPercentage=85` and `r.TemporalAA.Upsampling=1`; antialiasing changes to `=2` (TAA) |
| `fullres75` | same, with `75` |
| `fullres85fxaa` | only `r.ScreenPercentage=85` (stays on FXAA) |

- Command: `scripts/remote/vfdev octo Conditions=full,fullres85,fullres75,fullres85fxaa,fullres85fxaa,fullres75,fullres85,full Prefix=i1 Captures=2 Seconds=120 Warmup=0 WarmLaunch=1`.
- Order ABCDDCBA: 8 launches that count and, before them, one warm-up launch (`full`) that is not measured, because in the M baseline the first cold launch raised noise from 0.2 % to 1.7 %.
- 2 captures of 125 s per launch (5 s discarded). PresentMon. `Hardware: Legacy Flip` mode in all 16 captures.
- The scene check gave between 42.1 and 52.5 FPS: no condition touched the 60 FPS cap.
- `octo.ps1` returned the original `Engine.ini`: same SHA-256 before and after.
- Captures between 13:45 and 14:35. Job `j20261204T183650-c3ada7`, exit 0.

## Results

By capture (c1 is the first after loading, c2 the second):

| Capture | Average FPS | 1 % Low | 0.1 % Low | Frametime std. dev. (ms) | Hitches |
|---|---|---|---|---|---|
| full b02c1 | 43.05 | 36.61 | 25.45 | 0.889 | 0 |
| full b02c2 | 43.10 | 39.13 | 35.51 | 0.680 | 0 |
| full b09c1 | 42.50 | 36.20 | 25.66 | 0.900 | 0 |
| full b09c2 | 42.78 | 39.06 | 35.53 | 0.690 | 0 |
| fullres85 b03c1 | 46.24 | 39.41 | 28.01 | 0.870 | 1 |
| fullres85 b03c2 | 46.49 | 42.03 | 36.73 | 0.703 | 0 |
| fullres85 b08c1 | 46.20 | 39.32 | 31.22 | 0.817 | 1 |
| fullres85 b08c2 | 46.18 | 41.89 | 38.20 | 0.701 | 0 |
| fullres75 b04c1 | 52.60 | 44.53 | 35.63 | 0.728 | 0 |
| fullres75 b04c2 | 52.76 | 47.30 | 41.04 | 0.662 | 1 |
| fullres75 b07c1 | 52.18 | 44.37 | 30.99 | 0.819 | 2 |
| fullres75 b07c2 | 52.39 | 47.12 | 43.06 | 0.671 | 0 |
| fullres85fxaa b05c1 | 53.13 | 42.89 | 24.24 | 1.051 | 5 |
| fullres85fxaa b05c2 | 53.32 | 47.81 | 42.45 | 0.694 | 0 |
| fullres85fxaa b06c1 | 52.75 | 45.25 | 35.88 | 0.787 | 1 |
| fullres85fxaa b06c2 | 53.00 | 47.73 | 43.34 | 0.698 | 0 |

Hitches = `hitches_2x_median` (frames that last more than twice the median).

Comparison with `vfregress.py`. The baseline was made with `--make` from the 4 `full` captures of this same run (2 launches): 42.86 FPS, noise 1.01 % (FPS) and 0.73 % (1 % Low), FPS limit −4.04 %. `vfregress` warns that 2 launches is too few to estimate the noise.

| Condition | Average FPS | FPS change | 1 % Low change | Verdict |
|---|---|---|---|---|
| `fullres85` (85 % TAAU) | 46.22 | +7.85 % | +7.60 % | PASS |
| `fullres75` (75 % TAAU) | 52.50 | +22.49 % | +21.35 % | PASS |
| `fullres85fxaa` (85 % FXAA) | 53.07 | +23.82 % | +21.46 % | PASS |

All three rise more than the limit (4.04 %), which is the threshold set in the plan for adding the option. Against the saved M baseline (5 launches, limit −6.63 %) they also pass: +7.38 %, +21.96 % and +23.29 %; `full` from this run gives −0.31 %.

Milliseconds per frame (median of the captures of each condition):

| Condition | `MsBetweenPresents` | `MsGPUBusy` |
|---|---|---|
| `full` | 23.29 ms | 23.05 ms (99.0 %) |
| `fullres85` | 21.55 ms | 21.32 ms |
| `fullres75` | 19.02 ms | 18.71 ms |
| `fullres85fxaa` | 18.82 ms | 18.52 ms (98.4 %) |

All four are still GPU-bound: when the pixels go down, the GPU time per frame drops by almost the same amount.

## What it means

- Lowering the internal resolution raises FPS in this scene, as the M baseline predicted (GPU busy 99 % of the frame).
- **Temporal upscaling (TAAU) costs.** At 85 %, TAAU gives +8 % and FXAA gives +24 %: the TAA pass and the reconstruction eat almost all the gain. TAAU at 75 % performs the same as FXAA at 85 %.
- **Sharpness** (seen in captures from the same spot, cropped to the centre): at 85 % TAAU the image looks softer; at 75 % TAAU, blurrier; at 85 % FXAA it looks sharp but with uneven pixel edges, which show in a pixel-art style game. Choosing between the two fast variants is a matter of taste; the captures are not uploaded to the repository because they are images of the game.
- The first capture after loading (c1) has the lowest 0.1 % Low and some hitches in every condition; the second does not. The same happens in `full`, so resolution does not cause it.

## Limits

- One machine (Ryzen 5 4600H + Vega 6), one scene, character standing still, 2 launches per condition.
- Temperature was not measured and there is no separate cool-down pause (about 6.5 min between launches).
- The `lineas_tras_arranque` count in the log came out 0 in all launches because of a bug in `octo.ps1` itself (the variable that stored the lines written was overwritten by its own number); it was fixed after this run. It does not say whether the game kept the lines, but the FPS of each condition changes clearly, so the results were kept. In the M baseline, with the same preset, the game kept all 29.
- Sharpness was judged by eye with fixed captures; motion (where TAA and FXAA differ most) was not evaluated.

## The daemon option (`i1d`, same night)

After this manual measurement, the `fullres85fxaa` variant was added as a daemon option (`unreal_internal_resolution` set to 85 inside the automatic Unreal preset). This second run checks that the daemon gives the same gain as the hand-written `Engine.ini`.

![Bars of average FPS and 1 % Low with the daemon: full preset 42.84 FPS; with the 85 % FXAA option 53.30 FPS (average of the captures)](img/i1d-daemon.png)

- Conditions: `daemon0` (daemon with the automatic preset and no internal resolution) and `daemon85fxaa` (the same daemon with the option at 85 %). In both, the daemon writes the block into `Engine.ini` and the game is measured with the daemon on.
- Order: one warm-up launch (`daemon0`, not counted), then `daemon0`, `daemon85fxaa`, `daemon85fxaa`, `daemon0`, `daemon0` and `daemon85fxaa`. 2 captures of 120 s per launch. `Hardware: Legacy Flip` mode in all 12.
- The `octo.ps1` log counted the lines in each launch's block (30 in `daemon0`, 31 in `daemon85fxaa`) and, after the game started, found double (60 and 62): Unreal rewrites the file with the same values in its own `[SystemSettings]` section and the daemon adds its block again (see "Block watch" below). At the end, `config.json` and `Engine.ini` came back with their original SHA-256.
- Job `j20261205T034758-fdea89`, exit 0.

| Capture | Average FPS | 1 % Low | 0.1 % Low | Frametime std. dev. (ms) | Hitches |
|---|---|---|---|---|---|
| daemon0 b02c1 | 42.85 | 35.53 | 28.70 | 0.885 | 0 |
| daemon0 b02c2 | 42.94 | 38.95 | 35.78 | 0.692 | 0 |
| daemon0 b05c1 | 42.88 | 36.89 | 26.99 | 0.860 | 0 |
| daemon0 b05c2 | 43.02 | 38.95 | 34.99 | 0.703 | 0 |
| daemon0 b06c1 | 42.69 | 37.44 | 29.60 | 0.811 | 0 |
| daemon0 b06c2 | 42.67 | 37.12 | 33.87 | 0.857 | 0 |
| daemon85fxaa b03c1 | 53.35 | 44.99 | 31.52 | 0.811 | 1 |
| daemon85fxaa b03c2 | 53.56 | 47.98 | 42.51 | 0.665 | 0 |
| daemon85fxaa b04c1 | 53.41 | 45.85 | 38.65 | 0.732 | 0 |
| daemon85fxaa b04c2 | 53.26 | 44.76 | 39.18 | 0.798 | 0 |
| daemon85fxaa b07c1 | 53.01 | 45.09 | 31.88 | 0.816 | 2 |
| daemon85fxaa b07c2 | 53.24 | 47.78 | 42.48 | 0.668 | 0 |

`vfregress.py`, with the baseline made by `--make` from the 6 `daemon0` captures (3 launches): 42.90 FPS, noise 0.64 % (FPS) and 2.07 % (1 % Low). It warns that 3 launches is few and that the 1 % Low noise is high.

| Condition | Average FPS | FPS change | 1 % Low change | Verdict |
|---|---|---|---|---|
| `daemon85fxaa` | 53.31 | +24.27 % (limit −2.56 %) | +23.36 % (limit −8.29 %) | PASS |

Median of `MsGPUBusy`: 22.99 ms in `daemon0` and 18.38 ms in `daemon85fxaa` (for comparison: 1000 / average FPS gives 23.31 and 18.76 ms; that is arithmetic, not a measurement).

**What it means:** the daemon option gives the same result as the manual edit (+24.27 % against +23.82 %). The difference is within the noise.

**Block watch (`i1w`):** Unreal rewrites `Engine.ini` on startup. To check this, the game was launched twice with the daemon on, watching the file every second for 75 s:

- On the first start, the game touched the file at second 2 and the daemon wrote the block at second 3.
- On the second start, the game rewrote the file at second 3 and the block stayed in until the end.

The daemon now also checks the block every 3 cycles for 40 cycles, and restores it at most 2 times if it disappears.

**Live restore (`i1x` and `i1x2`, `daemon85fxaa`):** in `i1x` (job `j20261205T043909-218cc3`), on the second start the game rewrote the file at second 2 without the block (no marker, 0 lines, 2362 bytes) and the daemon wrote it again 0.45 s later (marker present, 31 lines, 3257 bytes), and so on until second 61. Before the fix, according to the old code, the daemon saw the `.vegaflow.bak` copy and considered the block in place (the old binary was not run in this case). `i1x2` (job `j20261205T044258-1b0045`) saved the final file: Unreal's rewrite keeps the 30 values without the block's comments, and the daemon adds its own below. There are now two `[SystemSettings]` sections with identical values (checked with `diff`), which is why the count is doubled. The restore does not overwrite the `.vegaflow.bak` copy (`EnsureBackupBeforeModify` leaves it if it already exists): at the end of `i1x2` its SHA-256 was still that of the original, and the daemon restores by copying it whole (`RestoreFromBackupVerified`). It was not measured what a third start does with two `[SystemSettings]` sections (whether Unreal merges them or the file grows). The log does not say which daemon path restored the block (new session or periodic check).

**Limits of this run:** the same as above. In addition, there are 3 launches per condition and the image was not judged again: it is the same FXAA variant at 85 %.
