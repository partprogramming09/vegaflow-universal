# Standby list purge with the game open (2026-12-06)

> **Note:** this dated report records the measurement as it was taken; the living summary is [Verification status](./verification-status.md).

**Reader:** anyone deciding whether the daemon should keep purging the standby list during a match, and under which rule.

![Without purge 29.66 average FPS and 25.42 1 % Low; with purge 29.60 and 25.03. Free memory rises from ~3 MB to ~3.3 GB at each level 2 purge and returns to 0 within a minute and a half](img/purga-standby.png)
> Chart generated with `python3 scripts/charts/measurement_charts.py` from `assets/2026-12-06-purga-standby/`.

## What was measured

- **Question:** when free memory runs short, does purging the standby list (the cache of already-read files that Windows keeps in RAM) improve the game's FPS or stutter?
- **Input:** Octopath Traveler II (D3D11, factory `Engine.ini`, ~29.7 FPS, Legacy Flip), a single launch, daemon off. With the game already loaded, a PowerShell script in session 0 creates the same pressure in both arms:
  - reserves private RAM with random bytes (memory compression does not reduce it) up to 80 % in use;
  - reads ~50 MB/s from 4 GB of files unrelated to the game, which keep the standby list full (~3.3 to 3.9 GB) and free memory at ~3 MB.
- **"With purge" arm:** the same script applies the daemon's rule (`rust/vegaflow-core/src/policy/memory_purge.rs`): free < 1200 MB, standby ≥ 1500 MB and 90 s since the last purge → level 1 (low-priority list); if the pressure continues, level 2 (whole list). The trigger when the game reads from disk at more than 15 MB/s and the trimming of background processes were not replicated.
- **Order:** ABBA of 8 captures of 150 s (with, without, without, with, with, without, without, with), 20 s of wait after each mode change and the first 30 s of each capture discarded.

## Results

| What | Without purge (4) | With purge (4) |
|---|---|---|
| Average FPS (average of captures) | 29.66 (29.64 to 29.70) | 29.60 (29.56 to 29.63) |
| Grouped 1 % Low (`vfdev frames`) | 25.44 | 25.08 (−1.42 %, IC95 −3.2 % to +0.3 %) |
| Frame time deviation | 1.24 to 1.33 ms | 1.35 to 1.53 ms |
| Longest frame | 40 to 45 ms | 42 to 63 ms |
| Frames over 50 ms | 0 | 2 (one in b04 and one in b08) |
| Free memory in the measured window (median) | 2 to 3 MB | 298 to 724 MB |

- Each "with purge" capture had exactly one level 2 purge within the measured window (68 to 76 s after starting); the "without purge" ones had none, with the standby high across the whole window (`assets/.../memlog.csv`).
- The two frames over 50 ms (62.5 and 62.8 ms) fall in the same second as the level 2 purge. In the other two "with purge" captures, the longest frame around the purge was ~42 ms, like the normal maximum.
- Level 1 does almost nothing here: the standby went from 3351 to 3344 MB. What frees memory is level 2 (3366 → 103 MB of standby; free from 2 to 3278 MB).
- `vfdev frames`: no change counts (FPS −0.16 %; 1 % Low −1.42 % with an interval that includes 0).

## Reading

- **No measured gain:** with the game already loaded and strong pressure, purging does not raise the FPS or the 1 % Low. The game had its memory resident and barely read from disk, so the free memory the purge gives is not used by anyone: background reading fills it again in ~90 s.
- **Probable cost:** level 2 coincided with a ~62 ms frame in 2 of 4 purges. With 4 purges that is not enough to assert it, but it points against, not for.
- **What the daemon does with this:** nothing is changed in this report. The purge stays after memory pressure, and its effect on FPS stays "measured with no gain" in this scenario.

## Limits

- One game, one scene with a cap near 30 FPS, one launch. The pressure is artificial (constant reading of files unrelated to the game); a game that loads levels or streams textures could behave differently, and that case was not measured.
- On an APU, the daemon's UMA guard already flags pressure with less than 1536 MB free (`FREE_RAM_CRITICAL_MB`), before the script's 1200 MB. Here nothing changes: free memory was at ~3 MB.
- The script replicates the rule, not the whole daemon: the game's disk-read trigger and the working-set trimming of background processes that accompanies each purge are missing.
- `memlog.csv` starts 256 s before the first capture: that stretch includes a failed batch (the process name did not include `.exe`) that put the "with purge" mode in place without measuring anything. The chart and the table start at the first valid capture.

## Wrap-up

- The load script freed the memory and deleted its files (`purgeab` empty, control file deleted). `vfdev run octo-close`: game closed and `Engine.ini` with the same SHA-256 as the previous copy (`678E18A4…`). `vfdev run restore` and `vfdev run state`: no differences (0 `DIFERENTE`).
