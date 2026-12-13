# AMD shader cache forced on (0x3200) versus factory (0x3100) in Octopath (2026-12-13)

> **Note:** this dated report records the measurement as it was taken; the living summary is [Verification status](./verification-status.md).

**Reader:** anyone deciding whether VegaFlow should keep forcing the AMD driver's shader cache (`ShaderCache` = `32 00`, shown in the status as "FORCED ON (0x3200, Stutter Elimination)"), or should describe it as a measured gain.

![Average FPS 30.06 to 30.37 and 1 % Low 25.66 to 26.95 in all six arms; factory and forced overlap, and cold starts sit next to warm ones](img/cache-shaders.png)
> Chart generated with `python3 scripts/charts/measurement_charts.py` from `assets/2026-12-13-shader-cache/`.

## What was measured

- **Question:** does forcing the AMD shader cache on raise the FPS or the 1 % Low of a real game on the Vega 6, and does a start with an emptied DX11 cache (cold) stutter more than the next start (warm)?
- **Input:** Octopath Traveler II (D3D11, factory `Engine.ini`, 1920×1080, `FrameRateLimit=60`), daemon off, laptop plugged in, SCSKiller's `d3d11.dll` proxy on (as in earlier reports except DXVK).
- **No 30 FPS cap:** the game's own limit is 60 and menus run at 60. The ~30 FPS comes from the GPU (GPU-bound scene, see [`2026-12-04-baseline-m.md`](./2026-12-04-baseline-m.md)).
- **Setting:** binary value `ShaderCache` under the display adapter class key `…\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\0000` and its `UMD` subkey. Factory value `31 00`, forced value `32 00`. Both keys were read back after each change.
- **Three runs, control at the end:**
  - **R1** factory `31 00`. Laptop restarted.
  - **R2** forced `32 00`. Laptop restarted.
  - **R3** factory `31 00` again. The driver was restarted with `pnputil /restart-device` instead of a full restart.
- **Cold and warm:** before each run, the files in `%LOCALAPPDATA%\AMD\DxCache` were moved out. Files that a running process held could not be moved. Each run is one `vfdev run octo` job with two launches of the game, each with 2 captures of 120 s. The first launch (`b01`) is "cold" and the second (`b02`) is "warm".
- **Statistics:** pooled 1 % Low with a 95 % CI from `vfdev frames`. Rule: a change counts only if the CI excludes 0 and the effect is over ±3 %.

## Results

| Run | Value | Launch | Average FPS (2 captures) | 1 % Low (2 captures) | Frames > 50 ms | Worst frame |
|---|---|---|---|---|---|---|
| R1 | `31 00` | cold | 30.05 / 30.18 | 25.32 / 27.07 | 1 / 0 | 52 ms |
| R1 | `31 00` | warm | 30.23 / 30.43 | 25.94 / 27.97 | 2 / 0 | 52 ms |
| R2 | `32 00` | cold | 30.32 / 30.42 | 25.64 / 27.39 | 5 / 1 | 67 ms |
| R2 | `32 00` | warm | 30.31 / 30.37 | 25.94 / 27.60 | 2 / 0 | 54 ms |
| R3 | `31 00` | cold | 29.96 / 30.16 | 25.01 / 26.32 | 3 / 0 | 66 ms |
| R3 | `31 00` | warm | 30.15 / 30.28 | 25.78 / 27.67 | 1 / 0 | 59 ms |

All 12 captures presented in `Legacy Flip`, and none had a frame over 100 ms.

The last two columns count the whole capture, including the first 5 s of warm-up (about 150 frames). Average FPS and 1 % Low cover only the measured window after it. In R2 cold, 4 of the 5 frames over 50 ms, the 67 ms one among them, fall between 2.2 s and 2.6 s of the first capture, inside the warm-up. Inside the measured window that launch has 2 frames over 50 ms (worst 51 ms), like the others. Every other spike in the table is 18 s or more into its capture.

`vfdev frames` comparisons, pooled 1 % Low:

| Comparison | Change | 95 % CI | Counts? |
|---|---|---|---|
| Factory (R1 + R3, 8 captures) → forced (R2, 4) | FPS +0.58 %, 1 % Low +0.94 % | −3.0 % to +4.7 % | no |
| R3 factory → R2 forced (back to back) | 1 % Low +1.34 % | −3.3 % to +5.9 % | no |
| Cold → warm, all three runs | FPS +0.41 %, 1 % Low +2.98 % | −0.9 % to +6.6 % | no |
| Cold → warm, R1 / R2 / R3 | +3.06 % / +1.83 % / +3.87 % | −2.2 to +8.3 / −5.4 to +7.0 / −3.2 to +11.6 | no |

The R3 → R2 row turns the measured R2 versus R3 figure (−1.34 %, CI −5.9 to +3.3) around so it reads in the same direction as the others.

## Reading

- **Forced shader cache: no gain measured.** The forced arm is within 1 % of factory and the CI runs from −3.0 % to +4.7 %. A large change of either sign is ruled out. A small one (under about 5 %) cannot be told apart from noise with 4 captures per arm. Verdict: **inconclusive, no effect over ±5 %**.
- **Cold starts do not stutter more here.** Warm launches are about 3 % better in 1 % Low, but the CI includes 0. The first capture of every launch is the worst one, cold or warm, so the gap looks like start-up noise and not the cache.
- **The "Stutter Elimination" label is not backed by a measurement.** The status text in [`how-it-works-optimize.md`](../guides/how-it-works-optimize.md) names the value as AMD does. It is not a measured result.

## Limits

- **The cold start was not fully cold.** The driver wrote only about 2 MB to `DxCache` per run. Nine to twelve index files stayed in place because processes held them. The D3D shader cache (`D3DSCache`), the DXC cache and Unreal's own pipeline cache were not cleared.
- **The scene compiles on the loading screen.** As in the [DXVK report](./2026-12-06-dxvk.md), `octo.ps1` loads a save and waits before capturing. First-seen shader stutter, which is what the cache is meant to remove, falls outside the measured windows. The only hint of it is the burst of four slow frames in the warm-up of R2's cold launch (see the note under the results table). One burst in one capture proves nothing, and the warm-up frames were not analysed further.
- **Small sample and one game.** 4 captures per arm, one GPU-bound scene near 30 FPS, SCSKiller's proxy in front of `d3d11.dll`. Level loads, new areas, Vulkan and D3D12 games were not measured.
- R3 restarted the driver instead of the whole machine. Its numbers sit next to R1, so the two ways look equivalent here, but that was not tested on its own.

## Wrap-up

- `ShaderCache` back to `31 00` in both keys and read back.
- `DxCache` back to 97 files and 145.5 MB, the same as before the test. Three 64 KB files could not go back because files with the same name were in use. They stay in `%LOCALAPPDATA%\AMD\DxCache.vf-orig` on the laptop. The temporary `.vf-r1`, `.vf-r2` and `.vf-r3` folders were deleted.
- `vfdev run state` ended with exit 0.
- Data:
  - `assets/2026-12-13-shader-cache/summary.csv`: one row per capture.
  - `hitches.csv`: frames over 50 and 100 ms.
  - `frametimes.csv`: raw frames of the game process, including the warm-up.
