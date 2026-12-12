# FSE in Octopath Traveler II (2026-11-20)

**Reader:** whoever decides what the `fse_compat` option in Settings does. Label for everything below: **measured**, except where it says otherwise.

![Average FPS and 1 % Low bars with FSE values 2,1,1,0 against deleted: 30.20 against 30.25 FPS, no significant difference](img/fse-octopath.png)
> Chart generated with `python3 scripts/charts/measurement_charts.py` from the figures in this report; the tables below do not change.

## Question
Do the presentation mode and the FPS change if the four FSE values of `HKCU\System\GameConfigStore` are deleted (Windows decides) instead of leaving them at `2,1,1,0` ("classic full screen", which is what `fse_compat` writes)?

## How
- Test laptop (Ryzen 5 4600H + Vega 6, Windows 11 build 26300), session 1 on the desktop, daemon off.
- Octopath in exclusive full screen (`FullscreenMode=0`, 1920×1080, limit 60), night autosave ("Pueblo fantasma"), character standing still. `Engine.ini` **without** the UMA preset (it had been like that since 2026-11-18), the same in both conditions: that is why ~30 FPS and not the ~42 of the baseline.
- ABBA: A1, B1, B2, A2; the game is closed and reopened in each block, because FSE is applied at start-up. Each block: `vfdev run pack … Captures=2 Seconds=125` (warm-up + 2 captures of 120 s).
- A = `GameDVR_FSEBehaviorMode=2`, `HonorUserFSEBehaviorMode=1`, `DXGIHonorFSEWindowsCompatible=1`, `EFSEFeatureFlags=0` (what the laptop already had, no copy in `RegBackup`). B = the four values deleted.
- At the end: the values of A put back (the laptop's originals), `Engine.ini` restored from the copy (SHA-256 `3EC1CB3B…`, the same as the copy).

## Result

| Condition | Captures | Presentation mode (PresentMon) | Average FPS | Grouped 1% Low (`vfdev frames`) |
|---|---|---|---|---|
| A: 2,1,1,0 | 4 | Hardware: Legacy Flip in 100 % of the frames | 30.20 [29.83–30.31] | 25.34 |
| B: deleted | 4 | Hardware: Independent Flip in 100 % of the frames | 30.25 [30.23–30.33] | 26.46 |

![Average FPS and 1% Low per capture, A against B](assets/2026-11-20-fse/fse-octopath.svg)

Per-capture data: `assets/2026-11-20-fse/summary.csv`; chart: `assets/2026-11-20-fse/make_chart.py` (reads the captures or the summary).

Verdict of `vfdev frames`:
- Average FPS +0.17 %: **does not count** (it needs 1 %, non-overlapping ranges and 5 captures per condition).
- 1% Low +4.4 %, IC95 [−2.3 %, +10.5 %]: **does not count** (the interval includes 0).

## What it means
- The only firm finding: the values `2,1,1,0` force classic full screen (Legacy Flip); without them, Windows uses Independent Flip. That is, `fse_compat` does change the presentation path.
- No difference in FPS was seen in this scene, which is limited by the GPU at ~30 FPS. A latency or 1% Low advantage is not shown with 4 captures per condition.
- Not measured: input latency, Alt+Tab, overlays, and the scene with the UMA preset (~42 FPS).
