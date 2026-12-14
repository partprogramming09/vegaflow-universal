# scripts/

Windows (PowerShell) only, except `remote/`, which runs on the Mac. None of them is part of the product: they are for building, measuring and testing.

## Build: `build/`

| Script | What it does |
| --- | --- |
| `build/build.ps1` | Builds the daemon and the test suite; with `-RunTests` runs the whole suite |
| `build/build-cross.sh` | The same from a Mac or Linux with mingw-w64 (cross-compilation); the `.exe` files are tested later on Windows |
| `build/package.sh` | Builds `dist/VegaFlow-<versión>-win-x64.zip` (daemon, `install.ps1`, `uninstall.ps1`, `SHA256SUMS`); it refuses to run if `Cargo.toml`, `src/ui/app_identity.hpp` and `CHANGELOG.md` do not match. The package scripts are in `scripts/package/`; their test is in `tests/package/package_tests.ps1` |

All 3 go up 2 levels to the repo root (`cd "$(dirname "$0")/../.."`, `Split-Path` called 2 times) and only run from a clone.

## CI: `ci/`

| Script | What it does |
| --- | --- |
| `ci/check_layers.sh` | Checks that each folder of `src/` only includes the layers it is allowed to (table in the master plan, section 3b); runs in CI |
| `ci/host-unit-tests.sh` | Compiles with `clang++` and runs on the Mac itself (no Wine or mingw) the C++ unit tests that do not need Windows, against a fake `windows.h` with types only (`tests/host/`). What goes in is set by hand in `tests/host/allowlist.txt` (each `tests/unit/*_tests.cpp` must be listed as `test` or `exclude` with a 1-word reason: `compile`, `link` or `stub`). It prints `HOST UNIT TESTS: N PASSED, M FAILED`, the list of excluded tests, and exits with 0 only if all pass. It does not replace the laptop suite (`build.ps1 -RunTests`) |

## Measure (PresentMon and A/B)

| Script | What it does |
| --- | --- |
| `bench.ps1` | Measures average FPS, 1% Low and 0.1% Low of a process and saves JSON |
| `bench_pack.ps1` | Measures a scene with the protocol and packs the results with the machine fingerprint |
| `ab_loop.ps1` | Interleaved A/B (ABBA) of a game that is already open, daemon off vs. on |
| `ab_loop_task.ps1` | The same A/B with the daemon in the desktop session (tasks `VegaFlow-Start` and `-Stop`); with `-ConfigA` / `-ConfigB` it runs ABBA between 2 daemon configurations (`cfga` vs `cfgb`), restoring `config.json` at the end; `-ConfigOn` applies overrides only to the `on` arm of the normal off/on mode (the `off` arm refuses to run while a daemon is up), with the same `config.ab-orig.json` backup and restore; `-KeepAlive 1` keeps Windows awake during the loop, and an orphan `config.ab-orig.json` from an aborted run is put back at the start (`aviso: config huerfana restaurada`) |
| `bg_load.ps1` | The Chrome background load (`-Load` none/chrome/mix, `-LoadWorkers`) shared by `ab_loop_task.ps1` and the `octo` job: `Start-Load` opens it and `Stop-Load` closes only what it started |
| (session log) | Since E2.6 the daemon writes `logs\session_reports.log` next to its `.exe` (not in the working folder) and rotates it to `.log.1` when it passes 2 MB; `ab_loop.ps1` and `ab_loop_task.ps1` look for it in the `.exe` folder (`-WorkDir` / `-Dir`) and detect the session by write time, not by size |
| `ab_capture.ps1` | A capture of 1 A/B condition (no file references it; candidate for deletion) |
| `charts/measurement_charts.py` | Regenerates the PNG files in `docs/measurements/img/` (Octopath reports) from the figures already measured; requires matplotlib, measures nothing |
| `ab_profile.ps1` | Starts (with an explicit `--daemon`) or stops the daemon as the "applied" condition |

## State and Windows settings

| Script | What it does |
| --- | --- |
| `tweaks_state.ps1` | Shows the registry tweaks against the factory value |
| `setup_tasks.ps1` | Creates the 2 elevated scheduled tasks that restore and review the tweaks |
| `games_tweak.ps1` | Turns the games MMCSS profile on or off for the A/B |
| `hold_timer.ps1` | Requests an NT timer resolution and holds it |
| `sleep_probe.ps1` | Measures how long `Sleep(1)` really lasts |

## Why the measuring and state scripts stay in the root

The Windows measuring and state `.ps1` scripts are deliberately not moved into a subfolder. They run in 2 layouts: the clone and a flat deployed copy (`vfdev` and `remote/gui-install.sh` copy `bench.ps1`, `bench_pack.ps1`, `ab_loop_task.ps1` and `bg_load.ps1` to `C:\dev\vf-pkg\scripts\`; `setup_tasks.ps1` and `remote/deploy_package.ps1` copy `tweaks_state.ps1`, `games_tweak.ps1` and `ab_profile.ps1` to `C:\ProgramData\VegaFlow`). Their path assumes they sit 1 level below the root: `bench.ps1`, `bench_pack.ps1`, `ab_loop.ps1`, `ab_loop_task.ps1` and `hold_timer.ps1` use `Split-Path $PSScriptRoot` for `bench\results`, and `setup_tasks.ps1` looks for `..\build` and `..\config`. In `scripts/bench/` the clone would write to `scripts/bench/results`, and moving them 2 levels down would break the deployed copy; neither can be checked without the laptop and an open game. That is why the topical order of these scripts lives in the tables above and not in folders.

## `remote/`: operating the laptop from the Mac

Development tool with `vfdev`, the jobs in `jobs/`, the references in `baselines/` and the WinBridge package. Its full guide is in [`remote/README.md`](remote/README.md).

`vfdev package-test [ZIP]` tests the package on the laptop with the `tests/package/package_tests.ps1` of the current branch: it builds the zip with `build/package.sh` (or uses the one you pass, or `VFJOB_PKG_ZIP`), copies it with the script to `C:\ProgramData\VegaFlow\pkgtest`, runs the `package-test` job (`jobs/package_test.ps1`, which checks the SHA-256 of both) and brings back the full output, dated, to `build/package-test/`. It exits with 0 only if there was `0 FAILED`. The job is installed once with `vfdev deploy`.

`vfdev octo Conditions=full,factory,... Prefix=x [Captures=1 Seconds=120 Warmup=1 Leave=0 Load=none|chrome]` measures Octopath Traveler II with nobody at the laptop. For each condition it closes the game, writes the `Engine.ini` variant (`factory`, `streaming`, `visual`, `async`, `full` or `keep`; `daemon*` arms start the daemon with a config), opens it through Steam, loads the autosave, checks the scene (a non-black `dda` capture, game in the foreground and 15-55 FPS) and measures with `bench.ps1` (with `Load=chrome`, around each measured capture). At the end it closes the game and returns the original `Engine.ini` (with `Leave=1` it leaves the game open for another job, and `vfdev run octo-close` closes it and returns the file). It brings the verification captures to `build/octo/`. Details in [`remote/README.md`](remote/README.md).

`vfdev ps '<PowerShell>'` runs a PowerShell command on the laptop without quoting problems: it sends it with `-NoProfile -EncodedCommand` (UTF-16LE in base64; if it is long it compresses it with gzip inside a short launcher, because of the ~8191-character limit of the Windows command line), strips the CLIXML noise and the `\r`, masks `Users\<nombre>` as `Users\<usuario>`, and returns the ssh exit code. `build-test` and the guard below use the same function.

**Guard for the installed VegaFlow.** `cross-test`, `build-test` and `gui-tour` exit with code 3 and a message in Spanish if the installed VegaFlow is running on the laptop (a `vegaflow_daemon` whose path is `C:\Program Files\VegaFlow\vegaflow_daemon.exe`), because the tests change the registry and the installed copy would be overwritten by them. With `VFJOB_STOP_INSTALLED=1` the guard stops it itself (it sets `Global\VegaFlowStop`, waits up to 20 s, kills whatever is left of that path and runs `vegaflow_daemon.exe --recover`, showing its output); without the variable it does nothing.

`vfdev gui-tour [DEST]` (DEST defaults to `build/gui-tour`) goes through the 8 GUI screens on the laptop: it checks that nobody is there and that the installed one is not running, runs `cross-test` (if it fails, it stops), closes old GUIs, starts the TEST daemon (`C:\dev\vf-run\build`, `--daemon --observe`, elevated and hidden, in session 1 because the pipe is per session), locks that `build\` folder to Administrators/SYSTEM so the GUI does not show the `config.json` warning (the original ACL is saved and restored at the end; it also deletes the `change_journal.vfj` in that folder and its `.stale-*` copies), opens `--gui`, closes with `Esc` (up to 3 times) the startup prompts that `--observe` always opens (Safe Mode; Esc is the cancel option, which never sends a command to the daemon), and for each N from 1 to 8 it sends only `Ctrl+N`, waits 2 s, captures and brings back `tour-N.png`. A screen is `falla` (fail) if the capture is black or almost the same size as the previous one (a modal prompt or a frozen GUI covers it). On exit, always (trap): it closes the GUI, stops the TEST daemon by its path, and runs `restore` and `state`. It prints `pantalla N: ok|falla (motivo)` and `tour: N/8 ok`; it exits 0 only with 8/8 and a `state` with no failures.

`vfdev game NAME enter|close [--dry-run]` opens a game from closed with its recipe `remote/games/NAME.json` (`endfield`, `octopath`) through the `game_enter` job (`remote/jobs/game_enter.ps1`): applies its registry config with a `.reg` copy, launches, runs the recipe's clicks and keys, waits for "ready" (non-black capture, window in the foreground, FPS inside the band) and ends with `GAME_ENTER NAME lista|fallo MOTIVO`; `close` shuts the game and restores the config. `vfdev deploy` ships `games/*.json` next to the jobs.

`vfdev gui-verify [DEST]` (DEST defaults to `build/gui-verify`) launches `remote/jobs/gui_verify.ps1` on the laptop (elevated in session 1, after `cross-test` and with a temporary ACL on `build\`) to press each GUI button without elevation through UI Automation against `tests/e2e/gui_buttons.tsv`, check the real effects, measure flicker through `BitBlt` and bring `report.tsv` back to the Mac; it exits with `1` if any row is not `OK` and always cleans up and restores on exit.

`vfdev run gui-mem [Wait=N]` reads, without touching anything, the working set and the private working set (MB) of the TEST GUI that `vfdev run gui` opened (it waits N seconds before reading; it fails with a message if no GUI is open). `vfdev screen NAME [DEST]` brings to the Mac the PNG that `vfdev run screenshot Name=NAME` left (by `scp`, with the key from `.env`; `NAME` only letters, digits, dot, dash and underscore) so it can be opened with the image-reading tool.

**Daemon and GUI (F6.5).** Since F6.5 `--gui` is the unelevated client of the daemon's pipe and both are `vegaflow_daemon.exe`: the scripts that count or close processes tell them apart by their command line (CIM `Win32_Process`: `--daemon` is the daemon, `--gui` is the GUI), not by name. Those that start the daemon pass an explicit `--daemon`. `remote/jobs/gui.ps1` opens only the GUI and no longer requires an administrator session, but the daemon must be started separately (`vfdev run daemon-start`, or an elevated `--daemon --observe`). It is the only window (A2): a start without arguments opens `--gui`.
