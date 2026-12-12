# Real-game measurements (2026-11-05)

> **Note:** this dated report records the measurement as it was taken; the living summary is [Verification status](./verification-status.md).

**Reader:** people

Octopath Traveler II and Zenless Zone Zero, injected failures and idle cycles. General method and limits: [`2026-11-ab-daemon.md`](./2026-11-ab-daemon.md).

## Real game: Octopath Traveler II (2026-11-05, D3D11)

Fixed autosave scene (character standing still, at night), `Hardware: Independent Flip` in all captures, 30 s per capture (5 s of warm-up), PresentMon through `bench.ps1`, daemon launched with the task `VegaFlow-Start` (session 1). The scene is GPU-limited (game overlay: 43 FPS with the GPU at 98 to 100%, CPU at 15 to 25%). Each condition was measured within the same game launch.

| Condition | Captures | Average FPS (median, range) | 1% Low (median) | 0.1% Low (median) | Frametime dev. (ms) |
| --- | --- | --- | --- | --- | --- |
| No load, daemon off | 3 | 43.06 [42.97-43.15] | 35.9 | 32.3 | 0.67-1.17 |
| No load, daemon on | 3 | 43.53 [43.49-43.58] | 37.4 | 35.4 | 0.76-0.86 |
| Load of 4 workers (Chrome without a window), daemon off | 3 | 27.33 [27.23-27.50] | 19.1 | 16.9 | 4.55-4.63 |
| Load of 4 workers, daemon on | 3 | 36.55 [36.40-37.55] | 25.7 | 18.2 | 2.18-2.51 |

- Without background load the daemon does not change the average FPS (+1.1%, below the 3% threshold). The 1% Low and the 0.1% Low overlap between conditions.
- With 4 background workers the average FPS rises 34% (27.3 to 36.6) and the 1% Low 34% (19.1 to 25.7); the ranges do not overlap. The 0.1% Low (16.9 to 18.2) overlaps and no conclusion is drawn. The frametime deviation is almost halved. Without load the game gave 43.1 FPS: the load lowers it 37% and the daemon recovers 9.2 of the 15.8 FPS lost.
- GameDVR: three phases of 3 captures with a game restart between phases, no daemon and no load. `GameDVR_Enabled` and `AppCaptureEnabled` at 1: 43.10 [43.10-43.11]; at 0: 43.20 [42.79-43.21]; back to 1 after restart: 43.01 [42.96-43.15]. No effect on the average FPS; the 1% Low (38.9, 36.5 and 33.3) varies between launches more than it varies between conditions. Original values restored.

Limits:
- One scene, one game, 3 captures per condition. At 30 s and 43 FPS the 0.1% Low comes from about 2 frames and the 1% Low from about 11: the lows of these captures are noise (the 0.1% Low without load and without the daemon ranged from 23.7 to 38.4).
- It was not checked in `session_reports.log` that the daemon recorded an Octopath session; the gain under load indicates that it did act.
- The load is synthetic (CPU workers in Chrome without a window), not a real browser or launcher.
- `bench.ps1` reads `MsBetweenPresents`, not `MsBetweenDisplayChange`.
- Octopath presented in `Legacy Flip` on 2026-11-03 and in `Independent Flip` today, without the daemon and with factory settings: the presentation mode changes between sessions.

### Background load in the two classes, reduced Phase 2 (2026-11-05, Octopath, D3D11)

Two cells with `ab`: 5 captures per condition, ABBA order, 30 s, one warm-up capture that does not count, Chrome load without a window, within the same game launch, `Independent Flip` in all. Thresholds from Part 1 of this document (set with the baseline noise). The 1 and 6 worker loads in both scenes, the 4 worker load in the world repeated with this method, and the memory load are left out because of the time cap.

Main menu (class capped at 60 FPS), 4 background workers. Verdict by late frames (frame time over 1.5 times the median):

| Condition | Average FPS (median [range]) | Late frames % (median [range]) | Stutters per min (median [range]) |
| --- | --- | --- | --- |
| daemon off | 59.71 [50.27-59.97] | 1.808 [0.200-12.739] | 4.8 [0.0-237.8] |
| daemon on | 59.99 [59.98-60.00] | 0.000 [0.000-0.000] | 0.0 [0.0-0.0] |

- It counts as an improvement under the criterion set (at least 0.1 percentage points and non-overlapping ranges, 5 captures per condition): the best result with the daemon off (0.2%) is worse than the worst with it on (0%). The average FPS rises 0.47%, below the 1% threshold, but it is not the metric of this class.
- Without the daemon the load drops the menu to ~50 FPS in the first two captures with the daemon off (10.4% and 12.7% of late frames) and to 59.7 to 60.0 in the other three: two modes, like the bimodality between jobs already seen. With the daemon, all 5 captures give 59.98 to 60.00.
- The 30 s 1% Low values (off 17.5, 17.1, 34.3, 48.6 and 39.1; on 52.4, 49.4, 54.0, 47.4 and 56.3) are not part of the verdict because of the duration.
- Errors in both conditions: only the ambient noise of `ryzenadj.exe` and its Windows report.

World (GPU-limited), 2 background workers:

| Condition | Average FPS (median [range]) | Stutters per min | 1% Low of 30 s |
| --- | --- | --- | --- |
| daemon off | 37.39 [36.79-37.72] | 0, 0, 0, 14.4, 0 | 30.4, 29.5, 28.0, 15.1, 27.0 |
| daemon on | 37.03 [36.34-37.62] | 0, 0, 0, 0, 0 | 27.4, 30.4, 29.2, 31.0, 29.5 |

- No measurable improvement: the average FPS changes -0.98%, below the 1% threshold, with overlapping ranges. It does not count.
- The 2 worker load lowers the world from 43.1 to ~37 FPS (-13%) with and without the daemon: the daemon does not recover that loss. With 4 workers it did recover it (27.3 to 36.6, +34%, 3 captures per condition in the earlier measurement).
- One captured run with the daemon off had a stutter (14.4 per minute, 1% Low 15.1) and the five with it on did not; the 95% confidence interval of the grouped 1% Low goes from -2.9% to +68.3% because the 30 s captures are too short: there is no verdict on the lows.
- Unverified hypothesis: with 2 workers confined to 2 threads the background consumes the same (2 threads at 100%), so confining does not take load away from it, and the loss of the iGPU, which shares power and memory with the CPU, stays the same; with 4 workers the background does less work.

Limits: one machine, one game, one synthetic load and 5 captures of 30 s per condition; each cell takes about 9 minutes.

#### Realistic-shaped background mix, world (2026-11-05, `ab Load=mix`)

`mix` load of `ab_loop_task.ps1`: Chrome without a window with 3 tabs at 40% duty cycle (bursts) plus 2 PowerShell processes that compute SHA256 hashes of `System32` DLLs non-stop (equivalent to a launcher verifying files). Measured beforehand on the laptop: 3.32 logical processors and no leftover process when closed. It is a synthetic load with a realistic shape: it does not include video, network download or a launcher update, which cannot be reproduced reliably offline. Same cell as the previous ones (5 captures per condition of 30 s, ABBA, warm-up, Octopath world).

| Condition | Average FPS (median [range]) | 1% Low of 30 s | Stutters per min | Late frames % |
| --- | --- | --- | --- | --- |
| daemon off | 41.03 [40.92-41.17] | 35.9, 36.5, 33.8, 33.5, 34.4 | 0, 0, 0, 0, 0 | 0, 0, 0, 0, 0 |
| daemon on | 40.82 [40.71-40.87] | 30.5, 32.6, 33.4, 32.0, 33.9 | 0, 0, 0, 0, 0 | 0.098, 0, 0, 0.196, 0 |

- No improvement: the average FPS changes -0.53%, below the 1% threshold, so it does not count. The ranges do not overlap (the worst capture with the daemon off, 40.92, is above the best with it on, 40.87): the daemon sits a few tenths of an FPS lower, in all 5 captures.
- This mix costs the game little: from 43.1 FPS without load to 41.0 with the daemon off (-4.8%), against -13% with 2 Chrome workers and -37% with 4 Chrome workers at 100% in the same scene. The daemon has no loss to recover.
- The 30 s 1% Low of the daemon on are lower (median 32.6 against 34.4; grouped -7%, 95% confidence interval from -12% to -1.8%). The captures are shorter than the 120 s of the criterion, so there is no verdict, but the sign is negative in 4 of 5 pairs and it stays as a suspicion of a daemon cost under this load; it needs repeating with 120 s captures.
- Unverified hypothesis: the performance loss depends on the type of background work (Chrome's JavaScript loop at 100% weighs more than the hashes and the bursts), not on the number of logical processors it occupies.
- Errors in both conditions: only the ambient noise of `ryzenadj.exe`.

Confirmation with 120 s captures (same scenario, 3 captures per condition, ABBA, warm-up, 4900 frames per capture):

| Condition | Average FPS | 1% Low per capture | 1% Low grouped | Stutters per min | Late frames % |
| --- | --- | --- | --- | --- | --- |
| daemon off | 41.07, 40.90, 41.03 | 35.06, 29.23, 34.85 | 32.71 | 0, 3, 0 | 0.041, 0.163, 0 |
| daemon on | 41.00, 41.09, 40.99 | 33.38, 35.05, 34.00 | 33.99 | 0, 0, 0 | 0.020, 0, 0.020 |

- The average FPS changes -0.07%: the -0.53% difference of the 30 s captures disappears. The grouped 1% Low rises +3.9% with a 95% interval from -3.3% to +14.1% (includes 0): there is no difference. The suspicion of a daemon cost on the lows is not confirmed; the sign even reverses. With this mix the daemon neither helps nor harms.
- One captured run with the daemon off had a stutter (1% Low 29.2, 0.1% Low 15.2, 3 stutters per minute); the three with it on did not. With 3 captures it is not attributed to the daemon.

## Injected failures: killing the daemon mid-session (2026-11-05)

Octopath open, Chrome without a window with 4 workers as background, daemon launched with the task `VegaFlow-Start` (session 1), each state read with `GetProcessInformation` and `GetProcessDefaultCpuSets` and with `tweaks_state.ps1`:

| Moment | Background (Chrome) | Game | Values outside factory |
| --- | --- | --- | --- |
| no daemon | 0 CPU Sets, no EcoQoS | 0 CPU Sets, no EcoQoS | none |
| daemon alive | 2 CPU Sets, EcoQoS active | 0 CPU Sets, no EcoQoS, normal priority | `Win32PrioritySeparation` 40 (factory 2) |
| daemon dead after `Stop-Process -Force` | still with 2 CPU Sets and EcoQoS | same | `Win32PrioritySeparation` still at 40 |
| after `--restore-registry` and `--apu-balanced` | n/a | n/a | none; both exit with code 0 |

- With the daemon alive the isolation is as expected: the background confined to 2 threads with EcoQoS and the game untouched. The daemon did not modify Octopath's `Engine.ini` (same modification date before and during).
- Defect: an unclean shutdown leaves `Win32PrioritySeparation` at 40 and the background processes confined and with EcoQoS for as long as they live. There is no automatic recovery if the daemon does not run again.
- Recovery tested: starting the daemon again and closing it normally (task `VegaFlow-Stop`) returns `Win32PrioritySeparation` to 2, so the backup keeps the original value after the failure; `vegaflow_daemon.exe --restore-registry` also works.
- Proposed correction, not implemented (registering a start-up task needs the user): a task at sign-in that runs `--restore-registry` if the daemon is not running.

## Idle and open/close cycles of the game (2026-11-05)

Daemon in the desktop session, 1 minute idle and then 6 cycles of `drawstress` open for 30 s and closed for 12 s, with a process read at the end of each phase (`cycles.sh`).

| Phase | Private memory | Handles | Accumulated CPU |
| --- | --- | --- | --- |
| Idle | 1.8 MB | 106-107 | 0.77 s in 61 s (0.2 s in the last minute) |
| With the game open (cycles 1 to 6) | 3.6-3.7 MB | 133-137 | |
| With the game closed (cycles 1 to 6) | 2.2 → 2.1 MB | 131 → 127 | |
| Final idle and after 6 cycles | 2.1 MB | 127 | 2.17 s in total |

- Meets the KPI (less than 15 MB private, almost 0% CPU at idle) with a margin of 7 times.
- No leak: the private memory with the game open is constant (3.6 → 3.7 MB) and with it closed it falls (2.2 → 2.1); the handles with it closed fall from 131 to 127 and stabilise; the threads return to 2-3.
- The session log grows 788 bytes per cycle, constant.
- After the clean shutdown the daemon is not running and `doctor` sees no leftover processes.
- Limit: 6 cycles and 8 minutes.

Long idle, 20 minutes without the game, one reading every 2 minutes: private memory 1.8-1.9 MB constant, handles 104 constant, threads 1 to 4, accumulated CPU 0.5 s every 2 minutes (0.4% of a thread, 0.04% of the 12-thread processor), session log not growing (79226 bytes), clean shutdown and no leftover processes. No leak in 20 minutes; a slower leak than that is not ruled out.

## Zenless Zone Zero with anti-cheat (2026-11-05, D3D11)

Second real game, with HoYoverse Protect active. The process loads `d3d11.dll` and `dxgi.dll` and no D3D12 module, so this cell is D3D11, not D3D12. The game ran as administrator (the user opened it with UAC), 1920x1080 in borderless fullscreen according to the registry, fixed scene of the world with the character standing still, 60 FPS cap. The graphics quality could not be recorded: the menu is not in the registry and Windows blocked my keys on the elevated process. Measured with `vfdev run pack`, 1 warm-up and 5 captures of 120 s per condition, no background load, no game files touched; the daemon only detects the game and does not modify it.

| Condition | Average FPS | 1% Low grouped |
| --- | --- | --- |
| Daemon off | 58.57 [58.50-58.68] | 41.90 |
| Daemon on | 58.89 [58.60-58.96] | 41.42 (95% CI of the change -2.4% to +0.2%) |

- No effect: +0.54% FPS (threshold 1%, overlapping ranges) and -1.15% 1% Low (threshold 3%, the interval includes 0). This is what is expected without background load.
- Stability: 5 of 5 captures `clean` with the daemon on, 0 system errors, the game and the anti-cheat kept working (no kick or crash), presentation mode "Hardware Composed: Independent Flip" in all.
- Late frames with the daemon on: 1.75% to 2.39% of the frames (game capped at 60 FPS); the off condition was not read for this count.
- Limits: a single still scene, no background load, D3D11, graphics quality not recorded, one session. It does not measure D3D12 or a CPU-limited game.

