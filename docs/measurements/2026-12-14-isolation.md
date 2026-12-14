# Background isolation alone, Endfield 1.7.3 and Octopath Traveler II (2026-12-14)

> **Note:** this dated report records the measurement as it was taken; the living summary is [Verification status](./verification-status.md). It follows [the 2026-12-13 Endfield report](./2026-12-13-endfield.md) (whole daemon) and [the feature matrix](./2026-12-11-feature-matrix.md) (each feature alone, 60 s captures).

**Reader:** anyone who wants to know whether background isolation, switched on by itself, is the feature behind VegaFlow's gain in both test games, and whether it does anything without a background load.

![Endfield with Chrome 16.62 to 28.78 average FPS, without load 34.15 and 34.05; Octopath II with Chrome 13.99 to 26.43](img/aislamiento-1214.png)
> Chart generated with `python3 scripts/charts/measurement_charts.py` from `assets/2026-12-14-isolation/`. Bars are the mean of the five captures; the figures below are pooled over all frames (`vfdev frames`).

## What was measured

- **Question:** with only `background_isolation` changing, how much do the two games move, with and without a background load?
- **Method:** the same A/B in the three runs. A = `background_isolation=false`, B = `true`; `memory_purge=false` and `uma_memory_guard=false` in both arms, everything else at factory values. Daemon running in both arms (`ab` job with ConfigA/ConfigB), five interleaved pairs (ABBA), 125 s per capture (120 s effective), one warm-up capture. Scene checked with a screenshot before each run; character standing still. All captures in `Hardware: Legacy Flip`, none with errors.
- **Games:** Arknights: Endfield 1.7.3 (Unity, Vulkan at 900p with FSR 3, ACE anti-cheat), launched with `vfdev game endfield enter`; Octopath Traveler II (Unreal, DirectX 11, Steam), in the open world. Background load: headless Chrome with 6 workers, as in earlier reports.

| Run | Isolation off | Isolation on | Change | Verdict |
|---|---|---|---|---|
| Endfield + Chrome (`ef-t1`) | 16.60 FPS · 1 % Low 13.64 | 28.89 FPS · 1 % Low 21.44 | FPS **+74.0 %** · 1 % Low **+57.2 %** (95 % CI +53.8 % to +61.0 %) | counts, improves |
| Endfield without load (`ef-t1m`) | 33.45 FPS · 1 % Low 26.08 | 33.28 FPS · 1 % Low 26.45 | FPS −0.5 % · 1 % Low +1.4 % (95 % CI −3.2 % to +7.5 %) | does not count, same |
| Octopath II + Chrome (`op-t1`) | 13.97 FPS · 1 % Low 11.59 | 26.44 FPS · 1 % Low 23.64 | FPS **+89.2 %** · 1 % Low **+104 %** (95 % CI +93.6 % to +124.3 %) | counts, improves |

FPS is the median of the five captures; the 1 % Low is pooled over every frame of a condition. Ranges per capture: Endfield with Chrome 16.5 to 16.9 against 27.8 to 29.3 FPS; Octopath 13.9 to 14.1 against 26.4 to 26.5.

## What it means

- **Isolation is the gain.** Alone, it gives the same jump the whole daemon gave on 2026-12-13 (Endfield +74 % average FPS in both). In Octopath the 120 s captures confirm the 60 s result of the feature matrix (+80 % 1 % Low then, +104 % now).
- **Only under load.** Without a background load Endfield runs at about 33 to 35 FPS with or without isolation. The load costs about half of that (16.6 FPS) and isolation wins back about 85 % of what it took (28.9 FPS).

## What does not count

- **`ef-t1n`** (same A/B, 10 captures at exactly 60.00 FPS): after a logout for inactivity the game sat on its title screen. Lesson: after `game enter`, check the scene with a screenshot and reject series at exactly 60.00 FPS.
- The morning runs `ef-t1`, `ef-t1b` and `ef-t1v` of 2026-12-13 (DirectX 11 labels, game version before 1.7.3) were taken while the daemon did not register the session (see [the 2026-12-13 report](./2026-12-13-endfield.md)).
- The first Octopath attempt produced no data: the process is `Octopath_Traveler2-Win64-Shipping.exe`, not the launcher name.

## Is it the shared power budget? No

The CPU and the integrated GPU share one power budget, so one guess was that background work on the CPU takes watts from the GPU and lowers its clock. A repeat of the Octopath A/B with Chrome (`op-pw`, 3 pairs × 90 s, same scene) sampled the GPU once a second through AMD's ADLX performance monitoring while PresentMon measured:

| Condition | FPS | GPU clock | GPU power | GPU usage | CPU usage |
| --- | --- | --- | --- | --- | --- |
| Not isolated | 13.96 to 14.13 | 1500 MHz | 30 W | 97 % | 74 % |
| Isolated | 26.05 to 26.29 | 1500 MHz | 31 W | 98 % | 31 % |

Medians of about 240 samples per condition; per-capture values in [`gpu-clock-op-pw.csv`](./assets/2026-12-14-isolation/gpu-clock-op-pw.csv).

- The GPU runs at its top clock (1500 MHz) with the same power in both conditions, so the background load does not slow it by taking its watts.
- The FPS still halve: PresentMon shows the GPU itself taking about twice as long per frame without isolation (median GPU busy 70 ms against 38 ms in these same captures, as in `op-t1`). At an unchanged clock, that points to the GPU waiting on something it shares with the CPU, most likely memory (the APU has no memory of its own). A 2026-11 run already found that a load that only copies memory hurts as much as a pure CPU load, and confining it brings the FPS back the same way ([daemon A/B report](./2026-11-ab-daemon.md)). This is a likely explanation, not a measured one: the laptop exposes no memory-bandwidth or fabric-clock counters.

## Not measured

- **Why** the GPU takes twice as long per frame at the same clock: memory or fabric contention is the likely cause (see above) but was not measured directly.
- Octopath without load in 120 s captures (the 60 s run of the feature matrix gave ±3 %).
- Combat and loading scenes, exclusive fullscreen, and other background loads than Chrome.
