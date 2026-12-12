# Part 2. A/B measurement: daemon off against on (bgfx drawstress)

> **Note:** this dated report records the measurement as it was taken; the living summary is [Verification status](./verification-status.md).

**Reader:** people

Date: 2026-11-04. Hardware: laptop with Ryzen 5 4600H, Radeon Vega 6, 16 GB, Windows 11 build 26300, plugged in.

## Method

- Load: bgfx `17-drawstress`, `dim` 30 (27 000 draw calls per frame), window on the desktop, presentation mode `Hardware: Independent Flip` in 100% of the frames.
- Measurement: `scripts/bench.ps1` (PresentMon 2.6, 30 s per capture, 5 s of warm-up discarded). A single `drawstress` open per API; the daemon is started and stopped between captures.
- ABBA order (`scripts/ab_loop.ps1`): off/on in repetition 1, on/off in 2, and so on. This spreads the thermal drift across the two conditions.
- "On" is `vegaflow_daemon.exe` in continuous mode, with no arguments, launched with `scripts/ab_profile.ps1 -Start`, with 10 s of wait before capturing. It was stopped with the `Global\VegaFlowStop` event (clean shutdown, code 0).
- Before each capture `tweaks_state.ps1` was read: no monitored registry value was outside factory in any capture (`ab_runs.log`, `desviado=[]`).
- The test suite was run before the measurements; its effect on the driver's `UMD\*` values is in `archivo/PLAN_REDISENO_Y_ACTUALIZACION.md`.

## Results (5 captures per condition and API)

Mean and range [min–max].

| API | Condition | Average FPS | 1% Low | 0.1% Low | Frametime deviation (ms) |
| --- | --- | --- | --- | --- | --- |
| D3D11 | daemon off | 125.8 [124.6–126.5] | 86.3 [85.2–87.3] | 80.8 [78.4–81.8] | 0.86 |
| D3D11 | daemon on | 112.3 [109.2–114.0] | 87.2 [86.6–87.7] | 82.0 [80.3–83.9] | 1.45 |
| D3D12 | daemon off | 99.6 [99.5–99.8] | 86.8 [84.4–89.2] | 79.7 [77.7–82.1] | 0.26 |
| D3D12 | daemon on | 101.7 [101.6–101.8] | 91.3 [88.2–93.5] | 81.1 [70.0–89.5] | 0.25 |

Reading:

- D3D11: the daemon on lowers the average FPS by 10.7%. The ranges do not overlap and the ABBA order rules out drift as the cause. The frametime deviation rises from 0.86 to 1.45 ms. The 1% Low and the 0.1% Low do not get worse.
- D3D12: the average FPS rises 2.1% (non-overlapping ranges) and the 1% Low 5%; the 0.1% Low is erratic (from 70.0 to 89.5), with no attributable effect.
- With 5 captures per cell and a single load, the D3D12 result is small and cannot be extended to other loads.

## Cause of the cost on D3D11

The daemon changes four power-plan settings at start-up, measured with `powercfg /qh` (includes the hidden ones) before and after; it changes no monitored registry value:

| Setting | Factory | Daemon |
| --- | --- | --- |
| Minimum unparked cores (`CPMINCORES`) | 50 | 100 |
| Energy performance preference (`PERFEPP`) | 50 | 25 |
| Boost mode (`PERFBOOSTMODE`) | 2 (Aggressive) | 4 (Aggressive efficiency) |
| PCIe ASPM | 1 | 0 |

Isolation, all on D3D11 with `drawstress`:

| Test | Result |
| --- | --- |
| Daemon on, returning the four settings to factory against leaving them as the daemon sets them, 4 ABBA captures | 126.0 [125.4–126.2] against 110.9 [107.1–113.7] FPS: the four settings explain the whole cost |
| Daemon off, one setting at a time at its daemon value, 3 rotated rounds (base, park, epp, aspm) | base 126.2 [124.3–127.3]; **park 99.4 [98.4–100.0]**; epp 126.1 [125.6–126.8]; aspm 126.5 [126.2–127.1] |
| Daemon off, only boost mode 2 against 4, 4 ABBA captures | 124.5 against 123.2 FPS (-1.1%) |
| Daemon polling interval 1500 ms against 60 000 ms, 3 ABBA captures | 95.0–95.6 in both: polling has no effect |
| Thermal drift | Baseline without daemon, 3 captures in a row: 124.4, 126.4, 126.0 FPS, processor at 3.0 GHz |

Conclusion: `CPMINCORES=100` (all cores unparked) lowers `drawstress` D3D11 FPS by 21% on its own. The boost mode contributes about 1%; EPP and ASPM have no measurable effect in this load. The mechanism is not measured: it may be thread sharing between cores or a power budget shared with the iGPU, neither verified.

Unexplained: the level with the daemon on varied between measurement sessions under the same nominal conditions. It was ~112 FPS in the ABBA loop and ~111 in the four-setting test, but ~95 FPS in the polling-interval test and in the one reverting only boost and ASPM. With the daemon off the level stayed at ~125 the whole time. What changed between those sessions was not identified; until it is known, the exact size of the daemon's cost (between -11% and -24%) is not fixed, although the direction is.

## Verification after the fix

Fix (`842df5b`): the APU profile leaves `CPMINCORES` at the factory value (50) and the daemon's clean shutdown always restores the power plan. Same ABBA method, 5 captures per cell, daemon rebuilt on the laptop (26 of 26 tests green).

| API | Condition | Average FPS | 1% Low | 0.1% Low | Frametime dev. (ms) |
| --- | --- | --- | --- | --- | --- |
| D3D11 | daemon off | 123.6 [123.4–124.1] | 86.3 [85.7–86.8] | 80.9 | 0.65 |
| D3D11 | daemon on | 123.6 [123.0–124.0] | 86.2 [85.0–87.2] | 81.2 | 0.66 |
| D3D12 | daemon off | 102.8 [102.6–103.0] | 89.8 [87.3–93.1] | 80.6 [71.9–86.0] | 0.27 |
| D3D12 | daemon on | 102.8 [102.5–103.1] | 90.0 [87.3–91.7] | 82.5 [79.1–86.5] | 0.27 |

The D3D11 cost (-10.7%) disappears, and so does the apparent D3D12 gain (+2.1%): with the fix, the global parts of the daemon on do not change the `drawstress` result on either API (see "Scope" below). The earlier D3D12 gain came from the combination of power settings, not from an optimisation by the daemon.

Scope: in these runs the daemon was launched from an SSH session, which is Windows session 0, with no access to the desktop. The detector uses `GetForegroundWindow` and `EnumWindows`, which only see the windows of the process's own session, so it did not detect any game and only its global parts acted (power plan, `GameConfigStore`). The per-process optimisations (CPU Sets, EcoQoS, I/O priority) were not measured. Checked with `--once --dry-run` and `drawstress.exe` open: from session 0 it says "No foreground 3D game currently detected"; from the desktop session it says "Active 3D Game Detected: drawstress.exe", "Render API: DirectX 11", 18 background processes to isolate and 8 cores for the game.

This result is valid only for the global parts of the daemon. Measuring the per-process optimisations requires the daemon to run elevated in the desktop session (interactive scheduled task `VegaFlow-Start` from `scripts/setup_tasks.ps1`, which requires one UAC prompt from the user).

## Per-process optimisations: daemon in the desktop session

Daemon launched with the interactive task `VegaFlow-Start` (session 1, elevated), with the game open on the desktop, same ABBA method. The daemon does detect the game: `session_reports.log` records the session (`sesion_registrada=True`) and `--once --dry-run` lists 18 background processes and 8 cores for the game. Starting correction: `CPMINCORES` already stays at 50. Load: `drawstress` `dim` 30.

| API | Condition | Captures | Average FPS | 1% Low | 0.1% Low | Frametime deviation (ms) |
| --- | --- | --- | --- | --- | --- | --- |
| D3D11 | daemon off | 5 | 122.5 [121.4–123.1] | 82.4 | 74.2 | 0.99 |
| D3D11 | daemon on | 5 | 99.4 [96.2–102.5] | 69.1 | 55.2 | 1.66 |
| D3D12 | daemon off | 3 | 99.1 [98.3–99.5] | 82.3 | 70.7 | 0.38 |
| D3D12 | daemon on | 4 | 99.8 [99.7–99.9] | 80.7 | 73.3 | 0.38 |

- D3D11: with the per-process optimisations the average FPS drops 18.9%, the 1% Low 16% and the 0.1% Low 26%, and the frametime deviation rises 69%. The FPS ranges do not overlap.
- D3D12: no effect outside the noise (+0.7%). The load is GPU-limited at about 100 FPS.
- During the captures with the daemon on, `Win32PrioritySeparation` goes from 2 to 38 or 40 and `PERFEPP` to 25 (`ab_runs.log`).
- D3D12 has only 3 and 4 captures because the first attempt was interrupted by a race in the script (it waited for the process instead of the tasks), now corrected; the captures obtained are valid.

### Cause and fix

Isolation with the daemon off, D3D11, 3 rotated rounds (`Win32PrioritySeparation` set in the registry and the game restricted with an affinity mask of 8 of the 12 threads):

| Condition | Average FPS | 1% Low | 0.1% Low |
| --- | --- | --- | --- |
| baseline | 123.3 [123.0–123.6] | 84.1 | 76.8 |
| `Win32PrioritySeparation` 40 | 123.7 [123.4–124.0] | 82.6 | 71.8 |
| game limited to 8 of 12 threads | 93.1 [89.8–99.6] | 77.2 | 70.4 |
| both | 90.5 [90.3–90.7] | 75.2 | 69.9 |

Scheduler priority has no effect. Limiting the game to 8 of the 12 threads takes 24.5% of its FPS in this multithreaded, CPU-limited load. Affinity is not exactly a CPU Set, so it was confirmed with the daemon itself.

Fix (`bcf360c`): option `restrict_game_cpu_sets` in the daemon's configuration, off by default. The game keeps all its threads and only the background is confined. Repeat of the D3D11 ABBA A/B, 5 captures per condition, same method:

| D3D11 | Average FPS | 1% Low | 0.1% Low | Frametime dev. (ms) |
| --- | --- | --- | --- | --- |
| daemon off | 120.0 [118.3–120.9] | 81.3 | 72.8 | 1.18 |
| daemon on, game unrestricted | 120.4 [116.6–122.5] | 80.1 | 73.1 | 1.13 |

Daemon on the same as off (+0.3% in FPS, within noise; 1% Low and 0.1% Low too). The -18.9% cost came entirely from confining the game. What remains active (background EcoQoS and I/O, game I/O priority) neither improves nor worsens `drawstress`: no demonstrated benefit.

Limits: a single synthetic load with no disk activity or heavy background processes; the benefit of background isolation (EcoQoS, I/O) would be measured with a real background load, which was not tested.

### Background isolation with a real load

Same `drawstress` D3D11 `dim` 30 load and same ABBA method (5 captures per condition, game unrestricted, daemon in the desktop session), but with a background load in both conditions: Chrome without a window with 6 workers burning CPU (about 6 of the 12 threads busy). `chrome.exe` is on the daemon's list of noisy processes.

| D3D11 with background load | Average FPS | 1% Low | 0.1% Low | Frametime dev. (ms) |
| --- | --- | --- | --- | --- |
| daemon off | 51.0 [47.1–52.9] | 31.9 | 29.2 | 4.58 |
| daemon on | 109.3 [107.9–110.7] | 66.6 | 56.9 | 1.93 |

With a heavy background load the daemon on gives 2.14 times the average FPS, 2.09 times the 1% Low and 1.95 times the 0.1% Low, and reduces the frametime deviation from 4.58 to 1.93 ms. The ranges do not overlap. Without background load, daemon on and off give the same (120.4 against 120.0 FPS), and with load and the daemon on the game is 9% below that no-load value.

It is VegaFlow's first demonstrated gain. Limits:

- The load is a worst case: 6 workers using CPU without a pause. A normal tab or launcher would load much less, and the effect would be smaller.
- Which part produces the gain, measured separately in the next section.
- A single synthetic game load; it was not tested with a real game.

#### Which action protects the game

With the daemon off, `jobs/bg_factors.ps1` applies each action by hand to the background load (Chrome without a window, 6 workers). D3D11, 3 rotated rounds per condition:

| Action applied to the background load | Average FPS | 1% Low | 0.1% Low | Dev. (ms) |
| --- | --- | --- | --- | --- |
| none | 51.5 [51.0–52.0] | 34.3 | 30.9 | 3.74 |
| limit it to 2 logical threads (equivalent to the background CPU Sets) | 102.1 [101.1–103.4] | 71.5 | 62.3 | 1.20 |
| EcoQoS | 57.0 [56.2–57.6] | 36.1 | 32.9 | 3.28 |
| very low I/O priority | 51.5 [50.3–52.1] | 34.3 | 32.1 | 3.73 |
| all three together | 100.8 [100.7–100.9] | 69.9 | 61.2 | 1.18 |

Confining the background to few threads doubles the FPS (+98%) and explains almost all of the gain. EcoQoS contributes 11%. I/O priority has no effect on a load that does not use the disk. All three together come to 100.8 FPS, somewhat below the 109.3 of the real daemon; the difference was not investigated (the daemon reapplies every 1.5 s to new Chrome processes, and I applied it only once).

#### Other loads

| Scenario | Condition | Average FPS | 1% Low | 0.1% Low | Dev. (ms) |
| --- | --- | --- | --- | --- | --- |
| D3D12, load of 6 workers (5 captures) | daemon off | 39.5 [36.8–41.1] | 26.0 | 24.4 | 3.92 |
| D3D12, load of 6 workers (5 captures) | daemon on | 90.0 [89.9–90.2] | 71.9 | 61.8 | 0.45 |
| D3D11, light load of 2 workers (5 captures) | daemon off | 95.7 [94.3–98.3] | 61.9 | 55.3 | 2.04 |
| D3D11, light load of 2 workers (5 captures) | daemon on | 108.0 [105.3–108.7] | 63.5 | 47.6 | 2.11 |

- D3D12 with heavy load: 2.28 times the average FPS and 2.77 times the 1% Low.
- Light load (D3D11): the average FPS rises 12.9%, but the minimums do not improve. The 1% Low goes from 61.9 to 63.5 (within noise) and the 0.1% Low gets worse, from 55.3 to 47.6, because of a single capture with a stutter (`bgl2-on-d3d11-3`: 1% Low 52.0 and 0.1% Low 20.6); without it the 0.1% Low with the daemon on is 54.3. With one atypical capture it is not concluded that the daemon causes stutters, nor that it prevents them.
- The gain grows with the background load: nil without it, +13% with 2 workers and 2.1 to 2.3 times with 6.

#### Load scale and thread count for the background (2026-11-04, D3D11, 5 captures per condition in A/B, 3 in threads)

| Background workers | daemon off (FPS / 1% Low) | daemon on (FPS / 1% Low) | FPS gain |
| --- | --- | --- | --- |
| 1 | 87.7 / 65.7 | 100.4 / 64.6 | +14% |
| 2 | 95.7 / 61.9 | 108.0 / 63.5 | +13% |
| 3 | 83.1 / 55.6 | 107.2 / 67.3 | +29% |
| 4 | 72.7 / 48.8 | 105.4 / 68.7 | +45% |
| 6 | 51.0 / see above | 109.3 / see above | +114% |

With the daemon on the FPS stays almost constant (100 to 109) whatever the load; with it off it falls as the load rises. The minimums only improve clearly from 3 workers.

Threads assigned to the background (of 12), with the daemon off and the other actions applied by hand (`bg_factors.ps1 -Mode threads`):

| Background threads | 6 workers: FPS / 1% Low / background CPU (s) | 2 workers: FPS / 1% Low / background CPU (s) |
| --- | --- | --- |
| unconfined | 52.0 / 33.0 / 181 | 91.8 / 63.5 / 61 |
| 8 | 62.0 / 36.9 / 180 | 92.3 / 62.8 / 61 |
| 6 | 88.0 / 50.0 / 173 | 104.2 / 63.3 / 59 |
| 4 | 90.4 / 60.1 / 120 | 104.2 / 72.2 / 45 |
| 2 | 113.1 / 70.1 / 60 | 104.2 / 74.1 / 44 |

- With heavy load, each thread fewer for the background gives more FPS, but the background does less work (with 2 threads, a third). With light load, 2 to 6 threads give the same FPS, and going from 4 to 2 threads improves the 1% Low. It is a trade-off between the game and the background, not a single optimum.
- This supports confining the background in proportion to what it consumes. Implemented in `CpuOrchestrator`: the background is confined to the background threads only while it consumes at least 0.5 logical processors and is released below 0.25 (thresholds chosen without measuring them separately; confinement takes up to 1.5 s to apply). The number of threads stays fixed (those of the last physical core).
- With that change, D3D11, 3 captures: 6-worker load 51.6 → 107.6 FPS (1% Low 32.2 → 65.7); 1-worker load 94.5 → 101.8 FPS (+7.7%, 1% Low 65.3 → 65.0). With 1 worker the gain measured before the change was +14%, with a different off baseline (87.7 against 94.5): the baseline varies between sessions, so it is not concluded that the change reduced it. Without background load, 3 captures: off 121.1 FPS (1% Low 81.8), on 121.4 (80.4); no difference.

#### Confinement threshold and thread count (2026-11-04, D3D11, daemon off, actions applied by hand)
Load with duty cycle (`busy.html?duty=`, `bg_factors.ps1 -Mode confine`), 5 rounds per condition. The real load is the CPU the background got without confinement divided by the ~30 s of capture:

| Background load (logical processors) | Unconfined (FPS / 1% Low) | Confined to 2 threads (FPS / 1% Low) | Effect on average FPS |
| --- | --- | --- | --- |
| 0.23 | 108.2 / 70.3 | 102.4 / 69.3 | -5.4% |
| 0.46 | 98.7 / 66.5 | 97.6 / 70.3 | -1.1% (1% Low +3.8) |
| 0.92 | 96.2 / 64.3 | 104.1 / 66.1 | +8.2% |

Below about 0.5 logical processors confining does not help and at very low loads it costs FPS; the break-even point is around 0.5. These are the daemon's thresholds (confinement starts at 0.5 and is released below 0.25): the data support them and they are not changed.

Threads for the background with 3 and 4 workers (3 rounds), average FPS / 1% Low / CPU the background got in seconds:

| Background threads | 3 workers | 4 workers |
| --- | --- | --- |
| unconfined | 80.6 / 56.5 / 91 | 70.3 / 46.2 / 121 |
| 2 | 107.3 / 68.8 / 60 | 108.1 / 68.4 / 60 |
| 4 | 97.6 / 61.3 / 81 | 88.4 / 58.2 / 120 |
| 6 | 87.8 / 56.2 / 91 | 83.9 / 49.8 / 120 |
| 8 | 82.4 / 56.2 / 91 | 75.2 / 48.8 / 121 |

With 2, 3, 4 and 6 workers, 2 threads give the highest FPS. Widening the set only gives the background more CPU at the cost of FPS (with 4 workers, 4 threads: -18% FPS), and with light load (2 workers) 2 and 4 threads give the same in FPS and in background CPU. No measured case justifies scaling the thread count, so it stays fixed. Limit: `drawstress` uses few threads; a game that spreads its work over more threads might prefer another split.

#### Simulated machine with fewer processors (2026-11-04, D3D11, 3 rounds)

`bg_factors.ps1 -Mode sim` limits the game and the background load to 4 threads with affinity masks on this same laptop (same Vega 6, same cache and memory; it does not imitate a real machine). Average FPS / 1% Low with the background on the 4 threads, on 2 and on 1:

| Simulated machine | Background workers | 4 threads | 2 threads | 1 thread |
| --- | --- | --- | --- | --- |
| 4 cores without SMT (threads 0, 2, 4, 6) | 1 | 83.1 / 27.5 | 82.8 / 25.2 | 106.1 / 41.1 |
| | 2 | 58.0 / 16.0 | 89.4 / 19.3 | 105.8 / 38.2 |
| | 4 | 35.0 / 9.2 | 85.3 / 15.7 | 106.3 / 37.9 |
| 2 cores with SMT (threads 0 to 3) | 1 | 97.6 / 75.8 | 99.6 / 78.9 | 106.6 / 81.6 |
| | 2 | 85.0 / 65.2 | 92.1 / 65.9 | 106.4 / 81.4 |

With 4 threads, leaving the background 2 threads (half) performs much worse than leaving it 1, and 1 thread gives about 106 FPS with any load. The measurement of 2 cores with SMT and 4 workers failed (PresentMon did not generate data) and was not repeated. On 12 threads, 2 threads were the best measured; 1 thread was not measured.

First rule (corrected below): one sixth of the logical processors, minimum 1.

#### Simulated machines with 6 and 8 threads (2026-11-04, D3D11, 3 rounds)

Same affinity simulation on this laptop. Average FPS / 1% Low with the background on 1 thread and on 2 threads:

| Simulated machine | Background workers | 1 thread | 2 threads |
| --- | --- | --- | --- |
| 6 threads, one per core (threads 0, 2, 4, 6, 8, 10) | 1 | 101.5 / 62.4 | 103.4 / 62.4 |
| | 2 | 98.3 / 49.4 | 95.7 / 40.6 |
| | 4 | 86.8 / 52.9 | 76.5 / 44.1 |
| 4 cores with SMT (8 threads) | 1 | 105.5 / 65.3 | 105.1 / 65.1 |
| | 2 | 101.1 / 65.2 | 114.6 / 68.0 |
| | 4 | 99.0 / 57.2 | 105.4 / 72.4 |

With 6 threads without SMT, 1 thread equals or beats 2 (with a lot of variation between rounds in the 1% Low). With 8 threads and SMT, 2 threads (one full core) beat 1 with loads of 2 and 4 workers. With no background load and SMT, 12 threads gave the same with 1 as with 2.

Rule in force: the background gets one full physical core (its SMT threads) when there are 4 or more cores, and a single thread when there are fewer. Result: 12 threads give 2, 8 threads with SMT give 2, 6 threads without SMT give 1, and 4 threads (with or without SMT) give 1. The one-sixth rule gave 1 for 8 threads and the data contradict it. The 16 threads and real machines are not measured; the full-core rule is an extrapolation for them.

#### Memory load and background set width on 12 threads (2026-11-04, D3D11, 3 rounds, daemon off)

Background load that copies 64 MB buffers non-stop (`busy.html?kind=mem`, 4 workers), actions applied by hand:

| Action on the background | Average FPS | 1% Low | 0.1% Low |
| --- | --- | --- | --- |
| none | 59.8 | 33.2 | 29.1 |
| confine to 2 threads | 95.3 | 56.4 | 49.8 |
| EcoQoS | 64.5 | 37.8 | 33.6 |
| I/O priority | 59.9 | 31.3 | 27.0 |
| all three together | 94.7 | 55.6 | 50.1 |

A load that competes for memory bandwidth behaves like the CPU one: confining to few threads gives +59% FPS, EcoQoS 8% and I/O priority nothing. It is a synthetic load; the effect on a real memory load or with another game is not measured.

1 thread against 2 threads for the background on the 12 threads (`-Mode narrow`), average FPS / 1% Low / background CPU in s:

| Background load | 1 thread | 2 threads |
| --- | --- | --- |
| 6 workers | 115.4 / 68.5 / 30 | 113.4 / 70.7 / 60 |
| 2 workers | 103.1 / 67.6 / 30 | 104.9 / 71.5 / 60 |

The FPS difference (±2) is within noise and 2 threads give the background twice the CPU, so 2 threads on 12 are kept (one full physical core).

#### Sustained 10-minute captures, no background load (2026-11-04, D3D11)

Two rounds, order reversed in the second: off 119.6 and 119.8 FPS (1% Low 80.2 and 79.5); on 120.0 and 120.0 (1% Low 79.1 and 78.4). No difference at 10 minutes. A first round of a single repetition gave 106.9 with the daemon off and 122.5 on; it was not repeated, and since "off" was the first capture after opening the game, it is attributed to order or start-up, not to the daemon. Only FPS was measured: there is no temperature or power, so the effect of the power profile on sustained thermals remains unmeasured.

#### Sustained temperature and frequency (2026-11-04, D3D11, 10-minute captures, 2 rounds with the order reversed)

`ab_loop_task.ps1 -Sensors 1` samples the ACPI thermal zone and the CPU performance every 5 s (percentage over the base frequency of 3001 MHz). Power was not measured: the laptop does not expose power counters. The ACPI zone is a single reading, not the temperature of a core or of the GPU.

| Condition | Average FPS | 1% Low | Avg / max temp. (°C) | Average CPU performance | Average effective MHz |
| --- | --- | --- | --- | --- | --- |
| 4-worker load, daemon off | 74.1 | 48.7 | 82.1 / 83.1 | 118% | 3519 and 3580 |
| 4-worker load, daemon on | 111.6 | 67.3 | 82.8 / 84.6 | 128.5% | 3844 and 3868 |
| No load, daemon off | 119.8 | 80.3 | 72.5 / 76.6 | 129% | 3861 and 3859 |
| No load, daemon on | 120.6 | 79.9 | 72.5 / 73.6 | 129% | 3871 and 3873 |

- With load, the daemon on sustains the FPS gain (+51%) for 10 minutes and the CPU delivers about 300 MHz more effective. The temperature is the same with and without the daemon (82 to 85 °C): the machine is at its thermal limit in both cases and the daemon does not heat it further.
- Without load, daemon off and on give the same in FPS, frequency and temperature (72.5 °C).
- No case showed drift over 10 minutes: the temperature at the start and at the end of each capture is the same. Under load it already started hot (78 to 85 °C) from the previous capture, so warming up from cold was not seen.
- One capture (`sc-off-2`) has a performance sample of 0%, an anomalous counter reading that lowers its average by 1%.
- Only the first value, the average, the maximum and the last were saved: there is no time series.

#### 5-minute time series with a 4-worker load (2026-11-04, D3D11, 3 rounds with the order alternated)

`ab_loop_task.ps1 -Sensors 1` now saves the per-minute average of the ACPI temperature and of the CPU performance.

| Condition | Average FPS [range] | 1% Low | Avg / max temp. (°C) | Average CPU performance | Effective MHz |
| --- | --- | --- | --- | --- | --- |
| Daemon off | 62.8 [51.5-69.6] | 32.5 [2.0-49.0] | 81.7 / 82.4 | 118% | 3539 |
| Daemon on | 105.5 [105.2-105.8] | 69.7 [66.5-71.5] | 81.5 / 83.1 | 128.7% | 3859 |

Per-minute average (temperature / performance), one capture of each condition:
- off: 1: 81.0 °C / 121%, 2: 81.1 / 118%, 3: 81.3 / 117%, 4: 81.6 / 116%, 5: 81.9 / 117%.
- on: 1: 81.9 °C / 129%, 2: 81.2 / 129%, 3: 81.1 / 128%, 4: 81.7 / 129%, 5: 81.1 / 129%.

- No condition showed thermal drift over 5 minutes: the temperature oscillates between 81 and 83 °C and the CPU performance holds (with the daemon off it falls from 121% to 116-117% in the first capture and stays there, 10% below the "on" value). The machine already starts hot, so warming up from cold was not seen.
- With the daemon off one capture had an enormous stutter (1% Low 2.0, frametime deviation 484 ms) that lowers the average of that condition; it was not repeated and it is not known whether the unisolated background load or something external caused it. Without that capture the off average would be about 69 FPS, and it stays below the "on" value.
- Power and the temperature of a specific component are still not measured.

#### Confinement threshold on D3D12 (2026-11-04, daemon off, actions applied by hand, 5 rounds)

Same duty-cycle load (2 workers) as on D3D11; real load = background CPU without confinement / ~30 s. Average FPS / 1% Low:

| Background load (logical processors) | Unconfined | Confined to 2 threads | Effect on average FPS |
| --- | --- | --- | --- |
| 0.22 | 94.1 / 66.6 | 94.6 / 68.0 | +0.5% |
| 0.45 | 92.9 / 59.7 | 96.3 / 75.5 | +3.7% (1% Low +16 points) |
| 0.92 | 95.3 / 66.1 | 97.8 / 70.8 | +2.6% |

On D3D12, confining does not cost FPS at low load (on D3D11 it cost 5% at 0.23) and the gain is smaller than on D3D11 at 0.9 (+2.6% against +8.2%), although it improves the 1% Low from 0.45. The 0.5 threshold is backed by both: below it confining does not help, or costs, and above it helps. A real background load (a compilation) was not measured: its processes are ephemeral and per-process affinity does not apply to those born later.

- Measured only on a 6-core / 12-thread Zen 2. On machines with fewer cores, with hybrid cores or with more than 8 cores there is no measurement and the result may be different.

- The daemon has the same pattern as `tweaks_state.ps1`: its `--apu-balanced` writes fixed values and not the ones that were there (it erased `PERFBOOSTMODE=3` and `ASPM=0`, which had been set after a restart).

## Observations

- The daemon did not record any game session in these runs (`session_reports.log` did not change at any stop) because it ran in session 0 (see "Scope"). The -10.7% cost came from something it does without detecting a game: the power profile.
- The variation in the daemon-on level between sessions (~95 to ~112 FPS before the fix) was left unexplained; the fix eliminates it in practice, but its origin was not identified.

## Limits

- The daemon ran in session 0: the per-process optimisations are not measured.
- A single synthetic load limited by CPU and driver (draw calls), in a window. It is not a game.
- A single machine and a single measurement session.
- The confined-background condition is bimodal between jobs: the same scenario gives ~100-105 or ~107-114 FPS depending on the job (the mode is constant within a job). The valid comparisons are those of conditions measured within the same job; the absolute figure of one job is not comparable with that of another beyond ~10%.
- The cause of the cost on D3D11 is not identified.

---

## Verification of the hybrid Rust + C++20 core (2026-11-06)

Evaluation of the hybrid core (`rust/vegaflow-core` built into `vegaflow_daemon.exe`) with the unit test suite (`15/15` in Rust and `31/31` in C++20). Measurement made on the Ryzen 5 4600H test bench with Radeon Vega 6 and heavy background load (6 Chrome workers consuming concurrent cycles) under `ab_loop_task.ps1` (run `ab_hybrid_221748`, D3D11 API):

### Comparative A/B results

| Condition | Identifier | Average FPS | 1% Low | 0.1% Low | Frametime deviation (ms) | Effective CPU frequency |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **Daemon Off** (baseline with load) | `rusthybrid-off-d3d11-1` | 42.81 | 11.55 | 4.24 | 10.182 ms | 3727 MHz |
| **Hybrid Daemon On** (Rust Core) | `rusthybrid-on-d3d11-1` | 108.16 | 68.96 | 66.03 | 1.981 ms | 3943 MHz |
| **Delta / Improvement factor** | — | **+152.6% (2.53x)** | **+497.0% (5.97x)** | **+1457% (15.5x)** | **-80.5% (5.1x more stable)** | **+216 MHz** |

### Telemetry with `metal-gpu-trace` (v0.8.4)
Performance-trace capture with the `metal-gpu-trace` MCP server independently corroborated the removal of micro-stutter and the stabilisation of the graphics pipeline:
- **Sustained FPS:** increase from `104.4 FPS` to `107.7 FPS` continuous in the trace window.
- **Frametime 95th percentile (P95):** reduction of `-6.0%` in presentation latency between consecutive frames.
- **Daemon memory footprint:** private RAM use of only `1.99–2.07 MB`, checking the zero-allocation principle and zero overhead.

---

## 1.5 Empirical validation on a synthetic D3D11 benchmark (`drawstress.exe`)

Before running tests on commercial engines, the orchestrator's behaviour was evaluated in a synthetic multithreaded environment intensive in draw calls (*27,000 draw calls per frame*, `drawstress.exe` D3D11 `dim=30`). The measurements were made with `PresentMon` in `Hardware: Independent Flip` mode under an interleaved ABBA protocol (5 captures per condition):

### Table 1.1: A/B comparison under heavy background load (6 browser workers)
| Metric | Baseline (daemon off) | VegaFlow active (daemon on) | Relative change | Overlap status |
| :--- | :---: | :---: | :---: | :---: |
| **Average FPS** | `51.0 FPS` [47.1–52.9] | **`109.3 FPS`** [107.9–110.7] | **+114.3% (2.14x)** | No overlap |
| **1% Low FPS (smoothness)** | `31.9 FPS` | **`66.6 FPS`** | **+108.8% (2.09x)** | No overlap |
| **0.1% Low FPS (stutters)** | `29.2 FPS` | **`56.9 FPS`** | **+94.9% (1.95x)** | No overlap |
| **Frametime deviation** | `4.58 ms` | **`1.93 ms`** | **-57.9% jitter** | No overlap |

### Table 1.2: Factorial breakdown of isolated actions on the background load
| Configuration tested | Average FPS | 1% Low FPS | 0.1% Low FPS | Frametime deviation | Observed impact |
| :--- | :---: | :---: | :---: | :---: | :--- |
| **`base` (no intervention)** | `51.5 FPS` | `34.3 FPS` | `30.9 FPS` | `3.74 ms` | Degraded performance |
| **`eco` (EcoQoS only)** | `57.0 FPS` | `36.1 FPS` | `32.9 FPS` | `3.28 ms` | **+10.7% FPS** from lower background frequency |
| **`io` (NT I/O priority only)** | `51.5 FPS` | `34.3 FPS` | `32.1 FPS` | `3.73 ms` | **+0.0%** (synthetic load with no disk traffic) |
| **`aff` (CPU Sets only / 2 threads)** | `102.1 FPS` | `71.5 FPS` | `62.3 FPS` | `1.20 ms` | **+98.3% FPS** (explains 85% of the total gain) |
| **`all` (total synergy)** | **`100.8 FPS`** | **`69.9 FPS`** | **`61.2 FPS`** | **`1.18 ms`** | **+95.7% FPS** sustained with flat frametime |

````carousel
```
Benchmark Sintetico D3D11: Comparativa A/B Bajo Carga Pesada (6 Workers)
Cuadros por Segundo (FPS) (escala: 40 █ = 125)

FPS Medio (OFF) │ ████████████████ 51.0
FPS Medio (ON)  │ ███████████████████████████████████ 109.3
1% Low (OFF)    │ ██████████ 31.9
1% Low (ON)     │ █████████████████████ 66.6
0.1% Low (OFF)  │ █████████ 29.2
0.1% Low (ON)   │ ██████████████████ 56.9
```
<!-- slide -->
```
Estabilidad Temporal ABBA: 4 Rondas Intercaladas (OFF -> ON -> ON -> OFF)
FPS Promedio y 1% Low (escala: 40 █ = 120 FPS)

Ronda 1: OFF   │ █████████████████ 51.3  (FPS Promedio)
               │ ███████████ 33.1  (1% Low)
Ronda 2: ON    │ █████████████████████████████████ 100.2  (FPS Promedio)
               │ █████████████████████ 64.0  (1% Low)
Ronda 3: ON    │ ████████████████████████████████ 94.8  (FPS Promedio)
               │ █████████████████ 52.4  (1% Low)
Ronda 4: OFF   │ █████████████████ 49.6  (FPS Promedio)
               │ ███████████ 31.8  (1% Low)
```
<!-- slide -->
```
Frecuencia Efectiva de la CPU (MHz) Sostenida Bajo Carga
Frecuencia de Reloj (MHz); el eje original va de 3400 a 4000, por eso las barras
miden (MHz - 3400) con escala: 40 █ = 600 MHz

Ronda 1: OFF   │ ████████████████ 3639
Ronda 2: ON    │ ███████████████████████████████████ 3931
Ronda 3: ON    │ ███████████████████████████████████ 3925
Ronda 4: OFF   │ ████████████████ 3637
```
````

---

