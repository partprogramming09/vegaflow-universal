# What each VegaFlow function does to FPS (2026-12-11)

> **Note:** this dated report records the measurement as it was taken; the living summary is [Verification status](./verification-status.md).

**Reader:** anyone who wants to know, function by function, which ones improve FPS on the test laptop (Ryzen 5 4600H + Vega 6), which ones worsen them, which make no difference and which have never been measured.

**In one line:** with background load, what raises FPS is isolating the background processes: measured alone, without the rest of the daemon, it raises Octopath's 1 % Low with Chrome by 80 % (F1c); with the whole daemon, +60 % in Endfield. Without load, the daemon changes nothing measurable. In Octopath, Unreal's visual cuts and the internal resolution at 85 % raise FPS. Confining the game to fewer threads and DXVK lower it. The memory purge, the flip model and the game's priority, measured alone, make no difference; the APU plan and the UMA guard move the 1 % Low by less than ±5 %. Among the restart settings, priority separation raises the 1 % Low with Chrome by 5 %, and MPO off and `DisablePagingExecutive` give no improvement.

![Effect of each measured function: isolation under load (+30 %, +80 % alone and +114 %), Unreal cuts (+38 %), resolution at 85 % (+24 %) and the daemon with Chrome in Endfield (+60 %) raise FPS; CPMINCORES (−21 %), confining the game (−19 %) and DXVK (−19 %) lower it; the rest makes no difference or is inconclusive](img/matriz-funciones.png)
> Chart generated with `python3 scripts/charts/measurement_charts.py` from [`assets/2026-12-11-matriz-funciones/matriz.csv`](./assets/2026-12-11-matriz-funciones/matriz.csv).

## What this report is

- **It gathers what is already measured and adds a new measurement.** Almost all rows copy figures from the dated reports in this folder, and each one cites its own. The rows marked "F1c" come from the per-function measurement in this report (section [F1c measurement](#medicion-f1c-cada-funcion-sola-en-octopath-con-chrome)).
- **The figures are not compared across rows.** Each measurement used its own scene, its own metric (average FPS or 1 % Low) and its own load. drawstress is a synthetic program; Octopath Traveler II (Unreal, DX11) and Arknights: Endfield (Unity, DX11, anti-cheat ACE) are real games.
- **Verdict rule:**
  - **improves** or **worsens**: an effect of more than ±3 %, with the 95 % confidence interval (CI95) entirely on one side of zero when the report gives it;
  - **no effect**: within ±3 %;
  - **inconclusive**: the CI95 crosses 3 %, or the effect is small but with isolated very slow frames;
  - **not measured**: never measured on its own.
- **Factory default:**
  - **yes**: the daemon applies it without touching anything;
  - **no**: it has to be enabled with its key in the configuration file;
  - **manual**: it is a Windows or game setting that VegaFlow does not apply;
  - **removed**: it was taken out of the code after being measured.

## The matrix

| Function | Factory default (key) | Octopath | Endfield | Verdict | Source |
|---|---|---|---|---|---|
| Background process isolation | yes (`background_isolation`¹) | F1c, alone: 1 % Low **+79.9 %** with Chrome (CI 72.8..86.2); 1 % Low **+30 %** with 4 Chrome workers; +1.8 % without load (CI −0.1..3.5) | whole daemon: 1 % Low **+60.3 %** with Chrome (CI 58.2..62.4); without load, FPS +0.2 % and 1 % Low +2.2 % (CI 0.2..4.4); repeated on 2026-12-13 with the detection fixed: 1 % Low **+51 %** (CI 48..54), average FPS +74 % ([report](./2026-12-13-endfield.md)); isolation alone on 2026-12-14: 1 % Low **+57 %** with Chrome (CI 54..61), +1.4 % without load (CI −3.2..7.5), and in Octopath with Chrome **+104 %** (CI 94..124) ([report](./2026-12-14-isolation.md)) | **improves under load**, no effect without it | [diagnosis](./2026-11-09-laptop-diagnosis.md), [f2-4](./2026-11-22-octopath-f2-4.md), [Endfield](./2026-12-11-endfield.md) |
| Same in drawstress (synthetic) | yes | FPS **+114 %** with 6 workers | — | improves | [ab-daemon](./2026-11-ab-daemon.md) |
| Very low I/O for the background | yes (`background_isolation`¹) | 0 % with a background disk reader | — | no effect | [i2-disk](./2026-12-05-i2-background-disk.md) |
| Game high priority | yes (`game_priority_boost`¹) | 0 % without load; F1c, with Chrome: FPS +0.1 %, 1 % Low −5.8 % (CI −11.2..0.3) | included in the whole daemon, not measured separately | no effect without load; inconclusive with load | [diagnosis](./2026-11-09-laptop-diagnosis.md) |
| Standby purge and trim | yes (`memory_purge`¹) | F1c: 1 % Low +0.1 % (CI −1.7..2.0); before, −0.16 %, with 2 frames of 62 ms | — | no effect | [purge](./2026-12-06-standby-purge.md), F1c |
| Flip model (SwapEffectUpgrade) | yes (`flip_model_upgrade`¹) | F1c: 1 % Low −0.2 % (CI −2.1..1.6) | — | no effect | F1c |
| UMA memory guard | depends on device (`uma_memory_guard`¹) | F1c: FPS +0.0 %, 1 % Low −3.9 % (CI −11.8..1.5); one frame of 185 ms with the guard on | — | inconclusive (unstable candidate) | F1c |
| Win32PrioritySeparation | no (`auto_priority_separation`) | drawstress: +1 %; with Chrome at 120 s: 1 % Low **+5.0 %** (CI 1.9..8.0) | — | no effect on drawstress; improves on Octopath | [ab-daemon](./2026-11-ab-daemon.md), [restart batch](#restart-batch-priority-separation-mpo-and-disablepagingexecutive-2026-12-12) |
| APU power plan | no (`auto_power_profile`) | drawstress: +1 %; F1c on Octopath: FPS +0.1 %, 1 % Low +5.6 % (CI −1.3..16.3) | — | no effect on drawstress; inconclusive on Octopath | [ab-daemon](./2026-11-ab-daemon.md), F1c |
| `CPMINCORES=100` | removed | drawstress: **−21 %** | — | worsens | [ab-daemon](./2026-11-ab-daemon.md) |
| Confining the game to 8 of 12 threads | no (`restrict_game_cpu_sets`) | drawstress: **−18.9 %** | — | worsens | [ab-daemon](./2026-11-ab-daemon.md) |
| GameDVR off | no (`auto_game_dvr_off`) | +0.2 % | — | no effect | [real games](./2026-11-real-games.md) |
| MPO off | manual (`mpo_disabled`) | 1 % Low +0.98 % (CI −1.2..3.9); 3 restarts, daemon on (Independent Flip): 24.0 against 24.4 and 24.9 stock | — | no improvement | [restart](./2026-12-06-reboot.md), [restart batch](#restart-batch-priority-separation-mpo-and-disablepagingexecutive-2026-12-12) |
| `DisablePagingExecutive` | manual (`paging_shield`) | 2 restarts against 2 stock, daemon off: 1 % Low 27.9 against 27.7 (+0.8 %) | — | no improvement | [restart batch](#restart-batch-priority-separation-mpo-and-disablepagingexecutive-2026-12-12) |
| FSE (full-screen) | manual | 0 % | — | no effect | [fse](./2026-11-20-octopath-fse.md) |
| Unreal preset: visual cuts | no (`auto_engine_presets`) | 1 % Low **+38.4 %** (CI 33.0..43.5) | not applicable (Unity) | improves | [cuts](./2026-12-05-cut-levels.md) |
| Unreal preset: streaming and AsyncCompute | no (`auto_engine_presets`) | −0.26 % | not applicable | no effect | [f2-4](./2026-11-22-octopath-f2-4.md) |
| Internal resolution at 85 % (FXAA) | no (`unreal_internal_resolution`) | FPS **+24 %** | not applicable | improves | [resolution](./2026-12-04-i1-resolution.md) |
| DXVK (Vulkan over DX11) | manual (installer removed) | 1 % Low **−19 %** (CI −20..−18) | not applicable (ACE) | worsens | [dxvk](./2026-12-06-dxvk.md) |
| AMD shader cache forced (0x3200) | manual | 1 % Low +0.94 % (CI −3.0..4.7) | — | inconclusive | [shader cache](./2026-12-13-shader-cache.md) (2026-12-13) |

¹ Key added in phase F1b (PR #62): it turns each function off separately so it can be measured without touching the rest of the daemon.

**Never measured separately:** memory compression (it changed within [restart](./2026-12-06-reboot.md), together with other settings), `ApuPowerMode` (`apu_gpu_priority_at_start`), the VRAM report (`auto_vram_reporting`), MMCSS, UMA boost and the tessellation cap.

## What Octopath and Endfield agree on

- **Agreement: isolation only shows up under background load.** With Chrome working in the background, 1 % Low rises 30 % in Octopath and 60 % in Endfield; measured alone (F1c), isolation raises Octopath's 1 % Low by 80 %, so it is the function with the largest effect measured alone (the loads differ, so the +80 % is not compared with the +30 %). Without load, the average FPS of the two stays within ±3 %; 1 % Low rises 1.8 % in Octopath and 2.2 % in Endfield, with intervals that touch 3 %, so it is inconclusive. The effect comes from taking CPU away from the background, not from speeding up the game.
- **Agreement: high priority adds nothing on its own.** In Octopath it gives 0 % without load, and with Chrome (F1c) it does not move the average FPS (+0.1 %); its 1 % Low (−5.8 %) is inconclusive. In Endfield the daemon also raises it, to HIGH (it labelled the game DX11 by a fallback; the real API is Vulkan, see [the 2026-12-13 report](./2026-12-13-endfield.md)), but without load it changes nothing.
- **Cannot be compared:**
  - Endfield was only measured with the whole daemon. The per-function runs of 2026-12-13 (T1 to T4) are void: the daemon did not register the game session (fixed the same day), and they were not repeated. The F1b keys already allow turning off each function.
  - The Unreal preset, internal resolution and DXVK do not apply to Endfield: it is Unity, and DXVK is prohibited with anti-cheat.
- **They worsen in every measured case:** confining the game to fewer threads, `CPMINCORES` and DXVK. None is on by default; `CPMINCORES` has already been removed and the DXVK installation too.

## F1c measurement: each function alone in Octopath with Chrome

**What it tries to check:** how much each factory function contributes on its own, turning it off with its F1b key and leaving everything else the same.

**Method (2026-12-11, 19:39–21:37):**
1. Octopath Traveler II open on the desktop (session 1), the same scene, with Chrome loading the background.
2. For each function, two daemon configurations: **A**, the factory one, and **B**, the same with that function changed. In the isolation case, A and B also have the purge and the UMA guard off, so they do not mix; the APU plan is off by default, so in its case the on side is B.
3. Interleaved ABBA A/B with `scripts/ab_loop_task.ps1` (ConfigA/ConfigB mode, PR #63): 6 captures of 60 s per side, PresentMon, without the first 5 seconds of each.
4. Effect = function on versus off, on the grouped 1 % Low, with CI95 by a 1 s block bootstrap (`scripts/remote/vfframes.py`).

| Function | Average FPS | 1 % Low (off → on) | CI95 of 1 % Low | Verdict | Slowest frame, off / on |
|---|---|---|---|---|---|
| Isolation (`background_isolation`) | 14.1 → 26.1 (**+85.2 %**) | 11.55 → 20.78 (**+79.9 %**) | +72.8..+86.2 | **improves** | 94 / 61 ms |
| Priority (`game_priority_boost`) | +0.1 % | 22.03 → 20.75 (−5.8 %) | −11.2..+0.3 | inconclusive | 54 / 63 ms |
| APU plan (`auto_power_profile`) | +0.1 % | 20.76 → 21.92 (+5.6 %) | −1.3..+16.3 | inconclusive | 151 / 54 ms |
| Purge (`memory_purge`) | −0.4 % | +0.1 % | −1.7..+2.0 | **no effect** | 53 / 57 ms |
| UMA guard (`uma_memory_guard`) | +0.0 % | 21.90 → 21.04 (−3.9 %) | −11.8..+1.5 | inconclusive (unstable candidate) | 54 / 185 ms |
| Flip model (`flip_model_upgrade`) | +0.5 % | −0.2 % | −2.1..+1.6 | **no effect** | 52 / 57 ms |

Per-capture data: [`assets/2026-12-11-matriz-funciones/f1c-octopath.csv`](./assets/2026-12-11-matriz-funciones/f1c-octopath.csv).

**How to read it:**
- Isolation is the only function that moves FPS under load: it almost doubles the average FPS and raises 1 % Low by 80 %.
- Priority, APU plan and UMA guard do not change the average FPS (±0.1 %), and their 1 % Low has intervals that cross zero and ±3 %.
- The six comparisons use 60 s captures (55 s without the warm-up), below the 120 s that `vfframes.py` asks for to give the 1 % Low reliably. The +80 % of isolation does not depend on this. The three inconclusive ones were repeated with 120 s captures (next section); purge and flip were not, because their interval already fit within ±3 %.
- **Frames over 100 ms:** there were two, both with the factory configuration.
  - 151 ms in the APU plan comparison, with the plan **off**: it cannot be attributed to the plan.
  - 185 ms in the UMA guard comparison, with the guard **on** (factory). By rule point 5 of "What is missing", the UMA guard is an **unstable candidate**. It is a single frame in 6 captures, so it is not enough to flag it: it is confirmed or ruled out in the 120 s repetition.

## F1c measurement at 120 s: priority, APU plan and UMA guard

**What it tries to check:** whether the three functions that were inconclusive at 60 s change the 1 % Low when the captures last twice as long, and whether the 185 ms frame of the UMA guard comes back.

**Method (2026-12-12, 12:42–13:50):** the same as F1c, with these changes:
1. 4 captures of 120 s per side (115 s without the first 5) and one discarded warm-up.
2. Purge and flip were not repeated: at 60 s their interval already fit entirely within ±3 %.
3. Before starting, the installed VegaFlow was stopped, so that only the test daemon acted.
4. The laptop's `ab_profile.ps1` still returned the "balanced" power plan when the daemon stopped after each capture (it was removed later, in `bde0d64`). The two arms therefore start from the same plan; in the APU plan, the on arm measures its profile against "balanced", not against the plan that G-Helper sets.

| Function | Average FPS | 1 % Low (off → on) | CI95 of 1 % Low | Verdict | Slowest frame, off / on |
|---|---|---|---|---|---|
| Priority (`game_priority_boost`) | +0.6 % | 22.33 → 22.53 (+0.9 %) | −0.8..+2.6 | **no effect** | 53 / 51 ms |
| APU plan (`auto_power_profile`) | −0.3 % | 21.68 → 21.99 (+1.4 %) | −2.1..+4.8 | inconclusive | 58 / 64 ms |
| UMA guard (`uma_memory_guard`) | −0.4 % | 21.92 → 21.54 (−1.7 %) | −3.6..+0.3 | inconclusive (grazing "no effect") | 55 / 59 ms |

Per-capture data: [`assets/2026-12-11-matriz-funciones/f1c120-octopath.csv`](./assets/2026-12-11-matriz-funciones/f1c120-octopath.csv).

**How to read it:**
- With longer captures the noise drops to less than half: the intervals go from about 12–18 points wide to 3–7.
- **Priority:** the −5.8 % of 60 s was noise; at 120 s it is "no effect".
- **APU plan:** the effect shrinks from +5.6 % to +1.4 % and the interval still touches +4.8 %; if it helps, it is only a little.
- **UMA guard:** the effect shrinks from −3.9 % to −1.7 % and the interval only goes beyond ±3 % by 0.6 points; if it hurts, it is only a little.
- **Unstable:** no frame went over 100 ms (the slowest, 64 ms), and the Windows log of those 4 hours has no application crashes, GPU driver resets or system failures (job `events`, 0 events). The UMA guard **stops being an unstable candidate**: the 185 ms frame did not come back.
- `vfframes.py` marks "does not count" in all three because it asks for 120 s after removing the warm-up and these have 115 s; the verdict in the table applies this matrix's rule (CI95 against ±3 %).

## Restart batch: priority separation, MPO and DisablePagingExecutive (2026-12-12)

**What it tries to check:** whether the three settings that Windows reads only at start-up change the 1 % Low in Octopath.

**Method:**
1. **Priority separation** (`auto_priority_separation`): same as the 120 s batch above, Octopath with Chrome, 4 + 4 captures of 120 s ABBA, the key on against off.
2. **MPO and `DisablePagingExecutive`:** one setting per restart, Octopath without load, then `ab` with the test daemon off and on, 2 captures of 120 s per side, after 2 extra minutes in the scene.
3. Restarts: 1 stock, 2 MPO off (`OverlayTestMode=5`), 3 stock, 4 `DisablePagingExecutive=1`, 5 stock, 6 `DisablePagingExecutive=1`. Each setting was put back afterwards.
4. With the daemon off the game presents in Legacy Flip, where Windows does not use MPO; with the daemon on, in Independent Flip, where it can.

| Setting | 1 % Low, stock | 1 % Low, with the setting | Verdict |
|---|---|---|---|
| Priority separation (Chrome load) | 21.92 | 23.01 (**+5.0 %**, CI 1.9..8.0) | **improves** |
| MPO off, daemon on (Independent Flip) | 24.4 (restart 1), 24.9 (restart 3) | 24.0 | no improvement |
| `DisablePagingExecutive=1`, daemon off | 27.7 (restarts 3 and 5) | 27.9 (restarts 4 and 6) | no improvement |

**How to read it:**
- **Priority separation** also raises the average FPS by 3.9 % (CI 2.4..5.5) and lowers the frame-time deviation from 1.60 to 1.40 ms. It is the only setting of the three that improves. Measured on one game only; it stays off by default until a second game confirms it.
- **MPO off** does not raise the 1 % Low where MPO can act. It stays an option for people who see flicker, not a performance setting.
- **`DisablePagingExecutive`** gives the same figures as stock. Restart 4 looked better with the daemon on (27.8), but restart 6 with the same value did not repeat it, so it was chance.
- **Suspicion, not reproduced:** in 5 of the 6 restarts, the first capture with the daemon on came out worse in the 1 % Low (21.8 to 23.5) than the second (24.5 to 27.3), by 1 FPS in restart 2 and 4 to 5 FPS in the rest; in the 4 captures checked, the dip falls at second 86–87. A longer wait after starting the daemon would not explain it, because the delay from the daemon start to the capture is the same for both passes. Until it is explained, compare the off arm or the second on pass.
- No frame went over 100 ms.

## What is missing

1. ~~Repeat priority, APU plan and UMA guard with 120 s captures~~ (done 2026-12-12: priority "no effect"; APU plan and UMA guard, effect of less than ±5 %). To close those two, a longer batch (6+6 × 180 s) would be needed; not worth it unless their factory value is going to change.
2. Measure together the functions that improve, against the factory configuration.
3. Repeat the per-function runs on Endfield now that the daemon registers the session (T1 to T4 of 2026-12-13 are void).
4. ~~Measure the functions that need a restart~~ (done 2026-12-12: priority separation improves, MPO and `DisablePagingExecutive` give no improvement; the shader cache was measured on 2026-12-13). The never-measured ones are still missing.
5. Mark as **unstable** any function that in one pass leaves a frame over 100 ms or a game crash.
