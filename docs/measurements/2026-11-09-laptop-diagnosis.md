# Test laptop diagnosis (2026-11-09)

> **Note:** this dated report records the measurement as it was taken; the living summary is [Verification status](./verification-status.md).

**Reader:** people and agents. Readings taken over SSH and with the `doctor` and `state` jobs of WinBridge, without changing anything except what is listed under "Changes made".

Machine: Ryzen 5 4600H with Radeon Vega 6, Windows 11 26H2 (build 26300.9818), 16 GB.

## Phase 0: baseline

Clean clone of `61eed56` on the laptop (new folder; the old copy was not touched), built with `scripts/build.ps1 -RunTests`:

- **C++: 31 of 31 tests green** (202 s, build included).
- **Rust (`cargo test --target x86_64-pc-windows-gnu`): 25 of 25 green.**
- The new clone is at `C:\dev\vegaflow-universal`; `scripts/remote/.env` points there (`VFJOB_REPO`), and `scripts/remote/vfdev build-test` confirmed it: 31 of 31. The old copy is still on the laptop, unused, with the old history: do not `push` from it.

## What the research said and what the laptop shows

| Claim (document) | Result on the laptop | Verdict |
|---|---|---|
| The memory channel can be deduced from `Win32_PhysicalMemory` (internal research `recursos-de-windows.md`) | `BankLabel` reads "P0 CHANNEL A" and "P0 CHANNEL B": two 8 GB modules (Micron and ADATA), DDR4-3200, configured at 3200 | **Confirmed on this machine.** Dual channel and at nominal speed. Other manufacturers still to be checked |
| `ConfiguredClockSpeed` and `Speed` exist and can be compared (internal research `fps-y-estabilidad.md`) | Both give 3200 | **Confirmed** |
| HVCI and the virtual machine platform can cost performance | VBS off (`VirtualizationBasedSecurityStatus=0`), no hypervisor, `VirtualMachinePlatform` disabled | On this machine **does not apply** |
| `PERFEPP` only has an effect with CPPC in autonomous mode | `PERFAUTONOMOUS=1` (enabled); EPP at 50 | On this machine `PERFEPP` **does have** an effect |
| An overlay loads `vulkan-1.dll` in a DX11 game (internal research `apis-graficas-dx-y-vulkan.md`) | Octopath Traveler II with the Steam overlay loaded (`gameoverlayrenderer64.dll`): **no** `vulkan-1.dll` | **Disproved** for the Steam overlay in this game |
| "If `d3d11.dll` is in the game folder, it is DXVK" (proposal on the same page) | In the Octopath folder there is a `d3d11.dll` that is **not DXVK**: it is SCSKiller (see below) | **Disproved:** that rule would misclassify |
| Orphaned implicit Vulkan layers | Six layers (Epic overlay, Steam overlay and Steam fossilize, in 64 and 32 bit); all point to files that exist. Each JSON carries its variable to disable it (`disable_environment`, e.g. `DISABLE_VK_LAYER_VALVE_steam_overlay_1`) | None orphaned. **Confirmed** the JSON key name |
| Orphaned Vulkan ICDs | `HKLM\SOFTWARE\Khronos\Vulkan\Drivers` does not exist; the AMD driver registers its Vulkan under the display class key (`VulkanDriverName`) | No leftovers. The path to review is the adapter class, not `Khronos\Vulkan\Drivers` |
| Vega in maintenance | Driver 31.0.21925.1001, date 2026-05-19, a date consistent with the "Adrenalin 26.5.2 for Polaris and Vega" branch cited by the press | Consistent, no confirmation from AMD |
| Steam shader precompilation | The `VkLayer_steam_fossilize` layer is registered and `config.vdf` has `ShaderCacheSize` | Probably active; the switch was not located |
| Shader cache and Storage Sense | D3DSCache 3 MB, AMD DxCache 143 MB, DxcCache 6 MB, VkCache 1 MB; Storage Sense **enabled** | Still unknown whether Storage Sense deletes it |
| Effective power mode | "Balanced" plan with the **"Best performance" overlay on AC power and also on battery** | Who set it is not recorded (neither VegaFlow nor the user says so) |
| Game Mode, GameDVR | Game Mode enabled; Game Bar capture off | No problem |
| HAGS | `HwSchMode` does not exist (driver default) | Not configured |
| Display | 1920×1080 at 60 Hz; the driver says 60 Hz is the maximum | No problem |

## Problems found

1. **SCSKiller inside Octopath Traveler II.** The `d3d11.dll` in the game folder is "SCSKiller D3D12 proxy" 1.4.6.0, unsigned. SCSKiller is a tool against shader-compilation stutter, installed from Downloads (installers dated 2026-10-13 and 2026-10-25), which starts with Windows and saves sessions of Octopath (Steam 1971650) and of an EA game. The file is dated 2026-11-07, so **any Octopath measurement since then includes SCSKiller**. The baseline [`baselines/octopath_world.json`](https://github.com/partprogramming09/vegaflow-universal/blob/main/scripts/remote/baselines/octopath_world.json) entered git on 2026-11-05, before that file, but SCSKiller has been installed since 2026-10-13 and an earlier version of the DLL may already have been in the folder: it is not known for certain whether the baseline includes SCSKiller. Nothing was changed: it is the user's software.
2. **VegaFlow wrote GPU preferences for programs that are not games:** `mmc.exe`, `LockApp.exe`, `ShellHost.exe`, Radeon Software, the EA and Epic launchers, SCSKiller and **the `vegaflow_daemon.exe` itself**. They are false positives of the game detector, and in addition `GpuPreference=2` does nothing on a machine with a single GPU. They stayed in the registry with no copy in `RegBackup`.
3. **Power settings off factory defaults with the daemon stopped:** `PERFBOOSTMODE=3` and `ASPM=0` according to `doctor` and `state`. VegaFlow only writes 4 or 2 to `PERFBOOSTMODE` (`src/optimize/graphics/power_mode.cpp:69-89`), so the 3 was set by another program or by an old version. After running the suite they were 2 and 1. The suite's guard should restore the previous values (3 and 0), and reading `power_mode.cpp` and `tests/test_main.cpp:74-81` did not reveal which path wrote the factory values: it remains open. If the suite overwrites the values that were there, the sentence "returns the plan to its previous state" in `verification-status.md` is not exact. This is the known defect of changes that survive the daemon (phase 2b).
4. **AMD driver values written to the registry:** `ShaderCache=0x32` (forced), `EnableUlps=0`, `FlipQueueSize=1`, `TurboSync=0`, `Tessellation=64`. `state` marks them "report only" because the factory value is not known; they were not touched.
5. **Heavy background programs:** the EA app (`EACefSubProcess`) has about 18 000 s of CPU and 1 GB of memory; the Epic launcher and its overlay, about 4 600 s each, over two days running. It is exactly the load that background confinement corrects, and that phase 5 should classify as "launcher".

6. **The user's RyzenAdj running throughout:** `C:\RyzenAdj\Auto_Gaming_Watcher.ps1` launches `ryzenadj.exe` every 20 s on AC power (STAPM 30 W, fast 35 W, 85 °C) and every 30 s on battery (15 W). `ryzenadj.exe` fails: 300 error 1000 entries in the application log in 3 days (the maximum read). The folder includes `WinRing0x64.sys`, a driver with a reputation for being vulnerable (not checked against Microsoft's blocklist). It changes the power limits below any measurement; it was not touched.

## Changes made on the laptop

| What | Final state | Copy or rollback |
|---|---|---|
| New clone at `C:\dev\vegaflow-universal` | Kept | The old copy is still intact |
| `vegaflow_daemon.exe` in `C:\ProgramData\VegaFlow` replaced with the one from the clone (`61eed56`) | Kept | The previous one at `vegaflow_daemon.2026-11-08.exe` |
| Tasks `VegaFlow-Start`, `-Stop`, `-State` and `-Restore` with `-WindowStyle Hidden` | Kept (fix) | Same as `scripts/setup_tasks.ps1` in the repo |
| 8 GPU preferences for programs that are not games | Removed | `respaldo-2026-11-09\UserGpuPreferences.reg` |
| `PERFBOOSTMODE` and `ASPM` | Back to 2 and 1 (factory); they were already like that when restored | `respaldo-2026-11-09\*.txt` |
| `config\config.json` (timer at 15.6 ms for a test) | Restored to 0.5 ms | `config.json.2026-11-09.bak` |
| `ab_profile.ps1` (`--dry-run` mode for a test) | Restored | — |
| SCSKiller's `d3d11.dll` in the Octopath folder | Renamed during the tests and **restored** | — |
| SCSKiller program | Closed during the tests; **not reopened** (it starts by itself at sign-in) | — |
| Octopath Traveler II | Opened and closed several times | — |
| EcoQoS applied by hand to background processes | Removed at the end of each test | — |
| Temporary scripts `vfx_*.ps1` and screenshots `oct1/oct2.png` | Deleted | — |

On the Mac, `scripts/remote/.env` (not versioned) now points to the new clone. The `chrome` processes that appear in the tests belong to the user's Chrome running in the background (`--no-startup-window`), not to leftovers of the test load. The JSON summaries of the A/B runs with the corrected tool are in [`assets/2026-11-09/`](https://github.com/partprogramming09/vegaflow-universal/tree/main/docs/measurements/assets/2026-11-09); the frame CSVs (16 MB) stay on the laptop (`vfdev fetch n09fix`).

## Measurements in Octopath Traveler II without SCSKiller (2026-11-09)

Condition: SCSKiller's `d3d11.dll` renamed to `d3d11.dll.scskiller-off` and SCSKiller closed (at the user's request, to measure only VegaFlow); daemon built from `61eed56` deployed (the previous one kept as `vegaflow_daemon.2026-11-08.exe`); autosave scene; PresentMon with `scripts/bench.ps1`. The user's `RyzenAdj` stayed active in all conditions (see problems).

**Test-tool defect, fixed.** The `VegaFlow-Start` task launched PowerShell without `-WindowStyle Hidden` and left an "Administrator: powershell.exe" console on top of the game. It was fixed in the laptop tasks and in `scripts/setup_tasks.ps1`. It was not the cause of the regression below (the regression remains without the console), but it biased any earlier "with daemon" measurement.

| Test (interleaved A/B) | Off | On | Reading |
|---|---|---|---|
| Daemon, no load, 3×120 s (with the console visible) | 42.77 · 42.91 · 42.84 FPS; 1 % Low 33.2 · 34.6 · 34.6 | 42.80 · 42.61 · 42.74; 1 % Low 32.8 · 30.9 · 32.4 | Average equal; 1 % Low ≈ −6 % |
| Daemon, no load, 3×120 s (console fixed) | 42.81 · 42.81 · 42.76; 1 % Low 34.1 · 34.6 · 34.4 | 42.70 · 42.67 · 42.73; 1 % Low 32.2 · 32.1 · 32.6 | **Real regression: 1 % Low ≈ −6 %**; the game moves from Legacy Flip to Independent Flip |
| Daemon, 4 Chrome workers, 3×120 s | 26.78 · 25.70 · 25.66; 1 % Low 18.6 · 18.7 · 17.9 | 35.68 · 34.88 · 35.69; 1 % Low 23.1 · 23.4 · 25.2 | **+36 % average, +30 % of 1 % Low** |
| Daemon without the 0.5 ms timer, no load | 42.83 · 42.83 · 42.85; 1 % Low 34.2 · 34.6 · 35.8 | 42.83 · 42.79 · 42.74; 1 % Low 32.0 · 34.3 · 32.6 | The timer is not the cause |

Isolation with the daemon off (3×60 s interleaved each, no load):

| Component applied by hand | Result |
|---|---|
| Game priority Normal / AboveNormal / High | All 42.8 average and ≈34 of 1 % Low: **HIGH adds nothing without background load**; with load it is not yet isolated |
| APU power profile (`--apu-gpu-priority`: boost 4, EPP 25, ASPM 0) | No change (42.4–42.9; 1 % Low 34–35) |
| `Win32PrioritySeparation=0x28` | No change |
| FSE values in `GameConfigStore` | Already the same with the daemon off: they cannot be the cause |
| EcoQoS only on Epic's overlay (`EOSOverlayRenderer`) | No change (1 % Low 34.0 vs 34.0) |
| Daemon in `--dry-run` (computes without applying) | Stays on Legacy Flip: **the regression comes from something that applies** |
| EcoQoS on the whole session background (33 processes) | No change (1 % Low 33.8 · 34.1 · 33.4 vs 33.9 · 34.0 · 33.6) |
| Rewriting the game's `GameConfigStore` and `UserGpuPreferences` with the same value | No change; stays on Legacy Flip |
| Standby list purge and background flush (`--purge-now`, twice per 90 s measurement) | Within noise (1 % Low average 33.8 with purge, 34.2 without). The shared-memory guard (`EvaluateUmaPressureGuard`) only does this same background flush (`memory_manager.cpp:408`), so it is covered |

The discards are 60 s long (90 s for the purge), with less power than the 120 s A/B: a small difference might not show.

What the daemon actually applies without load (read live): High priority and I/O 2 to the game; EcoQoS to **the whole** session background even if it uses no CPU (Chrome, Steam, EA, Epic and its overlay, `msedgewebview2`, `AUEPMaster`), without confining anyone with CPU Sets. The code sets I/O to 2 with the comment "High", but in NT 2 is Normal (`src/optimize/cpu_orchestrator.cpp:180`).

**Cause of the no-load regression: not isolated.** No component applied separately from outside reproduces it, nor the switch to Independent Flip. Remaining suspects: the game's I/O and memory priority, the window's thread, and the combinations (for example, High plus EcoQoS at once). The next step is a diagnostic build with one switch per component (code work, with its test).

## Pending

- Isolate the no-load 1 % Low regression with a diagnostic build.
- SCSKiller: its `d3d11.dll` is already restored; the program was closed during the tests and starts again at sign-in.
- Tests from the internal research `fps-y-estabilidad.md` that need the game restarted: internal resolution and FPS cap.
