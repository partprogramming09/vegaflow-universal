# VegaFlow measurements

> **Note:** this dated report records the measurement as it was taken; the living summary is [Verification status](./verification-status.md).

**Reader:** people

Baseline measurement of the test laptop (Ryzen 5 4600H, Radeon Vega 6): Octopath Traveler II without the daemon, baseline noise per scene (2026-11-03 and 2026-11-05) and the lever of the `Engine.ini` preset. It is the reference for noise and thresholds.

The other reports: [`2026-11-ab-daemon.md`](./2026-11-ab-daemon.md) (daemon off against on with `drawstress` and the Rust core), [`2026-11-real-games.md`](./2026-11-real-games.md) (Octopath, injected failures, idle and Zenless) and [`2026-11-octopath2-factorial.md`](./2026-11-octopath2-factorial.md). What is measured and what is not: [`verification-status.md`](./verification-status.md).

---

# Part 1. Baseline measurement (no tweaks)

Bench: `scripts/bench.ps1` with PresentMon 2.x, 60 s per run, 5 s of warm-up.

- Hardware: laptop Ryzen 5 4600H, Radeon Vega 6, 16 GB, Windows 11 build 26300.
- Game: Octopath Traveler II (`Octopath_Traveler2-Win64-Shipping.exe`), fixed scene "Pueblo fantasma" (Tierras Radiantes), character standing still, with the hardware monitoring overlay active.
- Presentation mode measured: `Hardware: Legacy Flip` in 100% of the frames.
- Date: 2026-11-03.

## Clean runs (game in the foreground, nothing touched)

| Run | Frames | Average FPS | 1% Low | 0.1% Low | Frametime dev. (ms) |
| --- | --- | --- | --- | --- | --- |
| baseline-1 | 2375 | 43.21 | 37.84 | 35.07 | 0.693 |
| baseline-2 | 2379 | 43.28 | 38.45 | 36.72 | 0.681 |
| baseline-3 | 2370 | 43.13 | 38.30 | 36.52 | 0.662 |

Range between runs: average FPS 0.15 (0.35%), 1% Low 0.61 (1.6%), 0.1% Low 1.65 (4.7%).
A tweak can only be attributed if it exceeds that noise in the metric it claims to improve.

## Contaminated runs (discarded)

With a desktop window in front of the game, or with window changes during the capture:

| Run | Average FPS | 1% Low | 0.1% Low | Dev. (ms) | Mode |
| --- | --- | --- | --- | --- | --- |
| contaminated-2 | 42.23 | 15.88 | 3.42 | 10.03 | `Composed: Flip` |
| contaminated-3 | 42.92 | 29.65 | 11.85 | 3.54 | `Legacy Flip` (partial) |
| contaminatedB-2 | 42.76 | 21.05 | 5.09 | 7.30 | `Legacy Flip` (partial) |
| contaminatedB-3 | 42.98 | 30.95 | 13.42 | 2.96 | `Legacy Flip` (partial) |

The average FPS barely changes, but the lows are destroyed. Any window of our own (GUI, overlay) in front of a game in `Legacy Flip` has to be measured as one more variable.

## NT timer at 0.5 ms (separate process)

Condition: `scripts/hold_timer.ps1` requested 5000 (0.5 ms) in a separate process during the 3 runs. The process itself read `current_after=5000` (minimum 156250, maximum 5000). Same conditions and scene as the baseline.

| Run | Average FPS | 1% Low | 0.1% Low | Dev. (ms) |
| --- | --- | --- | --- | --- |
| timer-1 | 43.18 | 38.54 | 36.97 | 0.671 |
| timer-2 | 43.19 | 38.56 | 35.90 | 0.658 |
| timer-3 | 43.16 | 38.75 | 37.59 | 0.621 |
| timer mean | 43.18 | 38.62 | 36.82 | 0.650 |
| base mean | 43.21 | 38.20 | 36.10 | 0.679 |

Difference (timer minus base): average FPS -0.07%, 1% Low +1.1%, 0.1% Low +2.0%, deviation -4%.
All within the noise between baseline runs (1.6% in 1% Low, 4.7% in 0.1% Low). No demonstrable effect.

Limits of this test:
- A single scene, GPU-limited (99%); a fine timer should only matter in CPU-limited scenes or with many short `Sleep` calls.
- Only 3 runs per condition, and the timer runs were measured after the base ones (uncontrolled thermal drift).
- It was not verified that the game process receives the resolution; only that the requesting process sees it.

## System state during the measurements

All the runs above were measured with tweaks from old daemon executions already applied on the laptop (read with `scripts/tweaks_state.ps1`, 2026-11-03). The baseline is not a factory Windows.

Values that differ from factory:

| Value | Current | Factory |
| --- | --- | --- |
| `OverlayTestMode` (MPO) | 5 | absent |
| `DisablePagingExecutive` | 1 | 0 |
| `SystemResponsiveness` | 10 | 20 |
| `NetworkThrottlingIndex` | 0xFFFFFFFF | 10 |
| Tasks\Games `Priority` | 6 | 2 |
| Tasks\Games `Scheduling Category` | High | Medium |
| Tasks\Games `SFIO Priority` | High | Normal |
| `TcpAckFrequency`, `TCPNoDelay` | 1 | absent |
| `NtfsMemoryUsage` | 2 | absent |
| `KMD_EnableSAM`, `LargePageSupport` | 1 | absent |

No difference from factory (they do nothing): `GPU Priority` 8, `Clock Rate` 10000, `Win32PrioritySeparation` 2, `LargeSystemCache` 0.

Also active (no confirmed factory value, report only): `EnableUlps=0`, `ShaderCache`, `UMD\Tessellation=16` and other `UMD` values, 13 entries in `UserGpuPreferences`, APU power profile.

Several of these tweaks no longer exist in the code, so the current daemon does not revert them.
`scripts/tweaks_state.ps1 -Restore` simulates the restore (12 changes); with `-Apply` it runs it and requires an administrator console. Some values (DWM, kernel paging) are only re-read after restarting the session or restarting Windows.

## Restore to factory values

2026-11-03 00:43: the task `VegaFlow-Restore` (elevated, `C:\ProgramData\VegaFlow`) applied 12 changes with exit code 0. A later read with `scripts/tweaks_state.ps1` showed the 16 controlled values at their factory value.

Pending after the restore: restart Windows so that DWM and kernel paging re-read their values, and measure a baseline of a clean Windows. The earlier measurements on this page were made before the restore.

Mechanism detail: the first run failed with code 1 because `IsInRole('Administrator')` looks the name up in English, and on Spanish Windows the group is "Administradores"; the script took it for a non-administrator and wrote nothing. It was fixed by using `WindowsBuiltInRole::Administrator`.

Still untouched (no confirmed factory value): `EnableUlps`, `ShaderCache`, `UMD\*`, `UserGpuPreferences`, APU power profile, memory compression.

## Clean Windows after restore and restart

2026-11-03 00:51, laptop restarted with the 16 values at factory (read after restart: 0 differences). Same scene and hands-off protocol. The EA app started with the session and was minimised before measuring.

| Run | Average FPS | 1% Low | 0.1% Low | Dev. (ms) |
| --- | --- | --- | --- | --- |
| stock-1 | 43.30 | 28.04 | 17.86 | 1.843 |
| stock-2 | 43.17 | 36.33 | 33.43 | 0.858 |
| stock-3 | 43.42 | 38.74 | 32.31 | 0.661 |

Compared with the earlier baseline (old tweaks applied):

- Average FPS: 43.30 against 43.21. No difference.
- 1% Low: mean 34.4 (range 10.7) against 38.2 (range 0.6). Without `stock-1`: 37.5, within the noise of the earlier baseline.
- 0.1% Low: mean 27.9 (range 15.6) against 36.1 (range 1.7). Without `stock-1`: 32.9.

It cannot be concluded that the old tweaks improve the lows. The spread of the clean runs is about 10 times that of the earlier baseline, and `stock-1` (the first run after start-up) is an outlier. Unverified cause: background activity after start-up (EA, indexing, shader caches) or the restore itself. Before comparing, the measurement has to be repeated with the machine settled and more runs.

## Clean Windows, machine settled (runs 4 to 8)

Five more runs, 00:57 to 01:05, with the laptop untouched. All with 100% of the frames in `Hardware: Legacy Flip`.

| Run | Average FPS | 1% Low | 0.1% Low | Dev. (ms) |
| --- | --- | --- | --- | --- |
| stock-4 | 43.49 | 39.44 | 37.37 | 0.641 |
| stock-5 | 43.55 | 40.03 | 37.23 | 0.564 |
| stock-6 | 43.52 | 39.75 | 36.07 | 0.582 |
| stock-7 | 43.52 | 39.25 | 36.30 | 0.598 |
| stock-8 | 43.56 | 39.83 | 37.05 | 0.566 |
| mean | 43.53 | 39.66 | 36.80 | 0.590 |
| mean with old tweaks | 43.21 | 38.20 | 36.10 | 0.679 |

Difference (clean minus old tweaks): average FPS +0.7%, 1% Low +3.8%, 0.1% Low +1.9%, deviation -13%.

The first three runs after restart (`stock-1` to `stock-3`) were worse and more scattered, and settled from the fourth, about 6 minutes later. A fair measurement needs the first minutes after start-up discarded.

Reading: without the old tweaks, the result is not worse and may be slightly better. The 1% Low exceeds the between-run range of the earlier series (1.6%) and that of these five (2%); the rest is within noise.

Limits:
- The two series were not interleaved: the earlier one was measured with the machine on for hours and this one after a restart. Uncontrolled thermal drift and system state.
- A single scene, GPU-limited, and a single game.
- The difference cannot be attributed to a specific tweak; it is the set of 12 values against none.

## NT timer: does another process inherit it?

Test without administrator and without the game (2026-11-03 09:36 to 09:38). `scripts/sleep_probe.ps1` measures 1000 `Sleep(1)` calls in one process; `scripts/hold_timer.ps1` requests 0.5 ms from another process. Three alternating rounds, without and with the timer. In the three "with" rounds, the external process recorded `set_status=0` and `current_after=5000`.

| Round | Without timer (mean) | With external timer (mean) |
| --- | --- | --- |
| 1 | 15.487 ms | 15.376 ms |
| 2 | 15.501 ms | 15.385 ms |
| 3 | 15.499 ms | 15.389 ms |

p99 of 16.0 to 16.5 ms in both cases.

Result: `Sleep(1)` stays at ~15.4 ms with the resolution requested by another process. The 0.11 ms difference is constant but irrelevant against the ~15.6 ms of the default granularity; it does not approach 1 ms or 0.5 ms. A timer resolution requested by the daemon does not change the scheduling of another process on this machine (Windows 11), so it cannot improve the game. This complements the FPS measurement, which already showed no effect.

Limit: only a process other than the game was tested; the `Sleep` inside the game itself was not measured.

## Observations

- The game presents in `Legacy Flip`, not borderless. The DirectFlip and MPO tweaks point to another presentation mode and cannot be evaluated with this game as configured.
- GPU-limited scene (GPU 99%, ~43 FPS).
- `bench.ps1` marks `clean: true` when at least 99% of the frames share a presentation mode. `baseline-1` predates that mark and is considered clean by protocol.

## Per-scene baseline noise, 2026-11-05 (Phase 1 of the test plan)

Octopath Traveler II, D3D11, `Hardware: Independent Flip` in all captures, factory settings, daemon off, `ryzenadj.exe` ambient noise (it drops every ~20 s) present in all. Each game launch: one warm-up capture that does not count and 5 captures of 120 s of data (`Seconds=125`, 5 s discarded). 3 launches per scene, 30 captures in total, no windows in front of the game.

Class of each scene according to the PresentMon CSV (median in ms):

| Scene | `MsBetweenPresents` | `MsCPUBusy` | `MsGPUBusy` | Reading |
| --- | --- | --- | --- | --- |
| World (autosave, character standing still) | 23.16 | 5.37 | 22.94 | GPU-limited: the GPU occupies almost the whole frame |
| Main menu (Continue highlighted) | 16.67 | 13.98 | 7.01 | capped at 60 FPS; the GPU has headroom and the CPU occupies 84% of the frame |

World, average FPS and 1% Low (median and range of the 5 captures; 1% Low grouped from the frames of the 5):

| Launch | Average FPS | 1% Low | 1% Low grouped |
| --- | --- | --- | --- |
| 1 | 43.10 [43.10-43.12] | 39.14 [38.67-39.35] | 39.08 |
| 2 | 43.20 [43.18-43.22] | 39.05 [39.00-39.56] | 39.22 |
| 3 | 43.15 [43.12-43.15] | 39.43 [38.44-39.71] | 39.24 |

Menu:

| Launch | Average FPS | 1% Low | 1% Low grouped |
| --- | --- | --- | --- |
| 2 | 60.00 [59.99-60.00] | 52.59 [51.44-53.08] | 52.31 |
| 3 | 60.00 [59.99-60.00] | 52.26 [51.31-52.90] | 52.13 |
| 4 | 60.00 [60.00-60.00] | 52.25 [51.30-53.01] | 52.21 |

Noise measured:

- Average FPS of the world: range of 0.05 to 0.09% within a launch and 0.23% between launch medians (43.10, 43.20, 43.15). It is 13 times smaller than the 3% threshold of the plan, so the threshold is lowered to 1%.
- 1% Low of the world: range of 1.4 to 3.3% between 120 s captures of one launch, against 18 to 59% with 30 s captures (the three 30 s series of this same scene). Grouping the frames, the between-launch range drops to 0.41%.
- Null control (launch against launch, nothing changed): the grouped 1% Low differs between +0.04 and +0.41%, and the three 95% confidence intervals from one-second block resampling include 0 (from -1.1 to +1.8%). The grouped 1% Low threshold is lowered from 5% to 3% (twice the half-width of those intervals).
- Frametime deviation: range of 26% between launch medians (0.53 to 0.68 ms) and 19 to 42% between captures of one launch. It is not a useful verdict metric except with much larger differences (with background load it went from 4.6 to 2.3 ms).
- Stutters (frames over 2 times the median): 0 per minute in the world and at most 0.5 per minute in the menu. Late frames (frame time over 1.5 times the median): 0.0025% on average in the world and 0.0056% in the menu, maximum 0.028%.
- The menu runs at 60.00 FPS in all captures: without load it has no room for improvement. It only discriminates under background load, where the percentage of late frames can rise.
- The world light changed from day (launch 1) to night (launches 2 and 3) with no visible effect on the average FPS (43.10 against 43.20 and 43.15).

Engine state, discovered on 2026-11-05 after these measurements: Octopath's `Engine.ini` (`%LOCALAPPDATA%\Octopath_Traveler2\Saved\Config\WindowsNoEditor\`) has carried VegaFlow's UMA preset since 2026-10-29 (`r.Streaming.PoolSize=3000`, `LimitPoolSizeToVRAM=0`, `FullyLoadUsedTextures=1`, `FramesForFullUpdate=1`, `MaxNumTexturesToStreamPerFrame=100`, `AmortizeCPUToGPUCopy=0`, `Boost=1.5` and `r.RDG.AsyncCompute=0`), with its copy `Engine.ini.vegaflow.bak`. `tweaks_state.ps1` only looks at the registry and does not see it. All the Octopath captures in this document, with the daemon off and on, ran with that preset, so the engine baseline is not the factory one; the A/B comparison is not affected because the file is the same in both conditions. The file's modification date (2026-11-05 16:29) coincides with a game start with the daemon off, so the game itself rewrites it.

### Lever: UMA preset of the `Engine.ini` against the original (2026-11-05)

World "Pueblo fantasma", daemon off, one launch with `Engine.ini.vegaflow.bak` (original) and 5 captures of 120 s, against the 15 Phase 1 captures with the preset (3 launches). Plan thresholds, set beforehand.

| Condition | Average FPS | 1% Low grouped |
| --- | --- | --- |
| UMA preset (A) | 43.15 [43.10-43.22] | 39.17 |
| Original (B) | 30.72 [30.69-30.74] | 28.19 (95% CI of the change -29.0% to -27.1%) |

The preset gives +40% average FPS and +39% 1% Low in this scene, and does not change the presentation mode (Independent Flip), with 0 errors and 0 stutters in both. It counts against the thresholds.

Limits: it is not interleaved (the preset comes from earlier launches on the same day and the original is a single launch; the between-launch noise measured is 0.23%, far below the difference), GPU-limited scene, a single game and the UE4 engine. Cause not isolated: Octopath runs on D3D11, which has no asynchronous compute queue, so `r.RDG.AsyncCompute=0` is not the candidate; the candidates are the streaming keys (`PoolSize=3000`, `LimitPoolSizeToVRAM=0`), according to the analysis of the APU memory (the BIOS reports 512 MB and UE4 trims the pool). The `Engine.ini` the game actually used after start-up was not re-read either, and the game rewrites it at launch; the 31 against 43 FPS and the 28% difference against 0.23% noise support the conclusion. The file was restored and verified identical.

Limits: one machine, one game and 2 scenes; the world is a static scene with the character standing still, so it includes no streaming or movement. The new thresholds were set with this data before measuring any lever.

---

