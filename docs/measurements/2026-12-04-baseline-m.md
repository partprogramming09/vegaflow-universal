# New Octopath Traveler II baseline: noise and GPU ms (2026-12-04)

> **Note:** this dated report records the measurement as it was taken; the living summary is [Verification status](./verification-status.md).

**Reader:** anyone who uses the baseline `scripts/remote/baselines/octopath_world_m.json` or measures I1 (internal resolution).

![Bars of average FPS and 1 % Low per launch: launch 1 (cold start) runs 0.6 FPS lower](img/base-m.png)
> Chart generated with `python3 scripts/charts/measurement_charts.py` from the figures in this report; the tables below do not change.

## What was measured

Scene of the autosave in the world, with D3D11 and the `full` preset (29 lines in `[SystemSettings]` of `Engine.ini`). The daemon was off and SCSKiller was active (its `d3d11.dll` is in the game folder).

- Command: `scripts/remote/vfdev octo`, with 5 blocks (5 game launches) and 2 captures of 125 s per launch. 5 s of warm-up are discarded. Measured with PresentMon.
- All 5 blocks wrote and kept the 29 lines (`lineas_escritas=29`, `lineas_tras_arranque=29`).
- Presentation mode `Hardware: Legacy Flip` in all 10 captures.
- `octo.ps1` returned the original `Engine.ini`: same SHA-256 before and after.
- Windows 10.0.26300. Captures between 12:50 and 13:29.
- Between one launch and the next about 6.5 min pass (close, open and load). There is no separate cool-down pause.

## Results

By capture:

| Capture | Average FPS | 1 % Low | 0.1 % Low | Frametime std. dev. (ms) |
|---|---|---|---|---|
| b01c1 | 42.42 | 38.18 | 34.05 | 0.718 |
| b01c2 | 42.39 | 38.46 | 37.06 | 0.687 |
| b02c1 | 43.01 | 38.92 | 34.25 | 0.733 |
| b02c2 | 43.03 | 39.51 | 38.48 | 0.680 |
| b03c1 | 43.11 | 39.34 | 35.62 | 0.682 |
| b03c2 | 43.08 | 39.88 | 38.99 | 0.635 |
| b04c1 | 43.05 | 39.35 | 35.82 | 0.672 |
| b04c2 | 43.04 | 39.75 | 38.76 | 0.635 |
| b05c1 | 43.11 | 38.81 | 33.30 | 0.729 |
| b05c2 | 43.12 | 39.66 | 38.55 | 0.652 |

No capture had hitches (`hitches_2x_median` = 0).

Comparison with `vfregress.py --make`. Noise is how much the result changes from one launch to another:

| Set | Average FPS | 1 % Low | FPS noise | 1 % Low noise | FPS limit | 1 % Low limit |
|---|---|---|---|---|---|---|
| 5 launches (saved baseline) | 43.04 | 39.23 | 1.66 % | 3.38 % | −6.63 % | −13.53 % |
| Without launch 1 (for comparison only, not saved) | 43.07 | 39.39 | 0.21 % | 1.01 % | −1 % | −4.02 % |

The limit is max(1 %, 4 × noise) for FPS and max(3 %, 4 × noise) for 1 % Low (`scripts/remote/vfregress.py`). Check: launch 5 against the baseline gives PASS (+0.16 %).

Milliseconds per frame (median of the 10 captures, after warm-up):

| PresentMon column | Median | Range |
|---|---|---|
| `MsBetweenPresents` | 23.20 ms | 23.16–23.54 ms |
| `MsGPUBusy` | 22.91 ms | 22.88–23.26 ms |
| `MsGPUTime` | 23.19 ms | 23.18–23.57 ms |

The GPU is busy for 98.8 % of each frame (22.91 / 23.20). So the scene is GPU-bound (Vega 6). `MsCPUBusy` comes out equal to the frame interval (23.20 ms), so it does not show the CPU headroom in this scene.

## What it means

- The noise of the 5-launch baseline (1.66 %) exceeds the 1.5 % target set. **This baseline does not detect a 6 % drop**: its FPS limit is −6.63 %.
- Almost all of the noise comes from launch 1, the cold one: it comes out 0.6 FPS below the rest in both captures. Without it, noise drops to 0.21 % and the FPS limit to 1 %. The bar was not lowered: the saved baseline includes launch 1. Proposal for future measurements with `octo`: one warm-up launch that does not count.
- With the GPU busy for almost the whole frame, lowering GPU work (for example, the internal resolution of I1) is what can raise FPS in this scene.

## Limits

- One machine (Ryzen 5 4600H + Vega 6), one scene, character standing still.
- Cooling: `vfdev octo` has no configurable pause. The only wait is closing and reopening the game (about 6.5 min between launches). The `-CooldownSeconds` pause exists only in `scripts/ab_loop.ps1` and was not used here. Temperature was not measured.
- SCSKiller was active, unlike the 2026-11-09 baseline (`octopath_world.json`): they are not compared with each other.
