# scripts/remote: operating the test laptop from the Mac

**Development-only tool.** It is not part of VegaFlow and is not distributed with it; a user who only wants to play does not need it.

From the Mac, it lets you launch a closed set of jobs in the desktop session of the test laptop (open `drawstress`, measure with PresentMon, start or stop the daemon, run the A/B). A plain SSH session is not enough for this: it runs in Windows session 0, with no desktop, and from there PresentMon sees no frames and the daemon's detector sees no game.

The jobs run on the **WinBridge job runner** (`docs/JOBS.md` in the WinBridge repository), with the `vegaflow` package. The previous own runner (`vfjob`, task `VegaFlow-Run`) is retired (it survives only in git history).

## Pieces

| File | Where it runs | What it does |
| --- | --- | --- |
| `winbridge-package/manifest.json` | laptop (`vegaflow` package) | The allowed jobs: scripts, parameters with their regular expression, time limit, session 1 |
| `jobs/*.ps1` | laptop | The jobs: `state`, `doctor`, `restore`, `daemon-start`, `daemon-stop`, `game`, `kill-game`, `bg-factors`, `gui`, `kill-gui`, `gui-keys`, `gui-wheel` (`Direction=down|up`, `Count=1..20`, `Frames=0..20`: turns the wheel over the TEST GUI's content, only if it is the foreground window; with `Frames` it saves `screens\wheel-<k>.png` 15 ms after each step, to see the repaint mid-scroll), `gui-mem` (`Wait=` seconds; reads the working set and the private set of the TEST GUI, read-only), `clip` (shows the clipboard only if it is the VegaFlow report), `gui-tray` (`Action=hide|minimize|restore|menu|report|cpu`, `Seconds=`: handles the TEST GUI window as the tray and measures its CPU; only touches the window of `C:\dev\vf-run\build\vegaflow_daemon.exe`), `gui-second` (second start with the GUI open), `package-test` (package test with the zip and the script that `vfdev package-test` leaves in `C:\ProgramData\VegaFlow\pkgtest`; checks its SHA-256 and saves the full output to `pkgtest\out\package-test-<fecha>.txt`), `dpi` (`Percent=100/125/150/175/200` changes the screen scale and `Percent=original` restores the saved one), `first-start` (unattended first start without the daemon's journal, which `vfdev first-start` leaves in `C:\ProgramData\VegaFlow\firststart\stage`: hidden or with a temporary task equal to the installer's, which it deletes at the end; passes if `Global\VegaFlowStop` appears in time), `octo` and `octo-close` (Octopath with nobody in front: see "Octopath without supervision"), `disk-bg` (`Reps=`, `Seconds=`: with the game open and the daemon off, measures the game without a background disk reader, with the reader at normal I/O priority (2, fixed) and with the reader at very low (0); it deletes its 2 GB file at the end) |
| `deploy_package.ps1` | laptop, administrator | Installs the package in the WinBridge runner and the files used by the `VegaFlow-*` tasks |
| `setup_capture.ps1` + `capture_dda.py` | laptop, administrator | Installs the tool for the `screenshot` job: copies the Python to `C:\ProgramData\VegaFlow\tools\capture\python`, creates the venv with `dxcam` (Desktop Duplication, pinned versions) and leaves `capture_dda.py` next to it. Everything in an administrators-only folder, because the job runs elevated and a user Python (uv, `%LOCALAPPDATA%`) could be written by anyone. It is installed by hand: `scp` of the 2 files to `C:\dev\vf-pkg` and `powershell -File C:\dev\vf-pkg\setup_capture.ps1` over an administrator SSH session |
| `vfdev` | Mac | `run`, `submit`, `wait`, `status`, `cancel`, `busy`, `list` (to `winbridge jobs`), plus `deploy`, `sync`, `build-test`, `package-test`, `first-start`, `cross-test`, `octo`, `stats` |
| `vfstats.py` | Mac | Groups result rows: n, mean, median and range |
| `vfframes.py` | Mac | Compares 2 conditions with the frame CSVs from `bench.ps1`: grouped frames, the 1% Low confidence interval and a verdict using the thresholds of the test plan |

`pack` (`scripts/bench_pack.ps1`) measures 1 condition with the game already open and packs the CSV, JSON, `--system-info` and the state of the settings so they can be taken to another machine or analyzed with `vfdev frames` and `vfdev regress`. `bench` and `ab` come from `scripts/bench.ps1` and `scripts/ab_loop_task.ps1`. The tasks `VegaFlow-Start`, `-Stop`, `-State` and `-Restore` (interactive and elevated, installed once by the user) are still in use: `daemon-start`, `daemon-stop` and `ab` use them.

## Usage

You need the `winbridge` client on the Mac (`cd <winbridge>/cli && go build -o ~/.local/bin/winbridge .`) or `WINBRIDGE_BIN` with its path.

```sh
scripts/remote/vfdev run doctor
scripts/remote/vfdev run game Api=d3d11 Dim=30
scripts/remote/vfdev run ab Api=d3d11 Reps=5 Seconds=30 LabelPrefix=run1 Load=chrome
scripts/remote/vfdev run ab Api=d3d11 Reps=5 Seconds=30 LabelPrefix=cfg1 ConfigA=memory_purge=false,uma_memory_guard=false ConfigB=memory_purge=true,uma_memory_guard=true   # A/B between 2 daemon configurations (cfga vs cfgb)
scripts/remote/vfdev run bg-factors Mode=confine Workers=4 Reps=3 Seconds=30 Diag=1
scripts/remote/vfdev busy                   # what is running or queued
scripts/remote/vfdev cancel ID              # cancels a job and its process tree
scripts/remote/vfdev deploy                 # installs the package and the compiled daemon (administrator over SSH, no UAC)
scripts/remote/vfdev sync                   # brings the commits of the current branch to the laptop repository (bundle + fast-forward)
scripts/remote/vfdev build-test             # builds and runs the tests on the laptop; exits with an error if any fails
MODE=task scripts/remote/vfdev first-start  # first start without journal (MODE=hidden|task|wt, ARG=once|dry-run, STDIN=file|pipe, JOURNAL=unclean|corrupt, ANSWER=n)
scripts/remote/vfdev package-test [ZIP]     # tests the package (tests/package/package_tests.ps1 of this branch) on the laptop and brings the full output to build/package-test/
scripts/remote/vfdev cross-test             # builds on the Mac, sends only the .exe files and their data to the laptop, and there only runs the tests (the laptop does not build)
scripts/remote/vfdev stats ARCHIVO [PREFIJO]
scripts/remote/vfdev screen NOMBRE [DESTINO]   # brings the PNG left by `vfdev run screenshot Name=NOMBRE`
scripts/remote/vfdev fetch PREFIJO [DESTINO]   # brings the frame JSON and CSV files from the captures with that label (to build/PREFIJO by default)
scripts/remote/vfdev frames 'A/*.csv' 'B/*.csv' # compares 2 conditions with the grouped frames
scripts/remote/vfdev regress scripts/remote/baselines/octopath_world.json 'NUEVAS/*.csv'   # PASS or FAIL against the scene baseline
scripts/remote/vfdev run ab Api=d3d11 Process=juego.exe Reps=5 Seconds=120 Warmup=1 LabelPrefix=run1   # real game: not closed at the end
scripts/remote/vfdev run pack Process=juego.exe Label=escena-condicion Captures=5 Seconds=125   # portable package: warm-up + captures + machine fingerprint in bench\pack-*.zip
scripts/remote/vfdev preflight              # checks doctor, empty job queue and unlocked desktop session
scripts/remote/vfdev run ab Api=d3d11 Reps=5 Seconds=30 LabelPrefix=t5 --fetch build/t5   # runs job and fetches matching results to build/t5
scripts/remote/vfdev verdict 'build/t5/t5-cfga*.csv' 'build/t5/t5-cfgb*.csv'             # mejora / empeora / igual / no concluyente (95% CI on grouped 1% Low, 3% threshold)
scripts/remote/vfdev diagnose 'build/t5/t5-cfga*.csv'                                     # gpu / cpu / tope / mixto, plus composed and hitch flags
```

`ab` and `bg-factors` open `drawstress` by themselves if it is not open and close it at the end. `build-test` is refused while a job is running (`VFJOB_QUEUE=1` skips that check). Variables: `VFJOB_WINBRIDGE_SRC` (folder of the WinBridge source repo: `deploy` computes the SHA-256 of its `runner.ps1` by itself; without it you must give `VFJOB_RUNNER_SHA256`), `VFJOB_HOST` (user@ip), `VFJOB_KEY` (SSH key), `WINBRIDGE_BIN`, `VFJOB_REPO` (repository on the laptop), `VFJOB_MINGW` (`bin` folder of g++), `VFJOB_BASE` (base branch of the bundle, `main`).

## How to measure

- Compare conditions only within the same job (the same game open): with the background confined, FPS is bimodal between jobs (~100-105 or ~107-114 in the same scene), and this happens on any runner.
- At least 3 passes per condition, interleaved, and report the median (`vfdev stats` gives it).
- 1 job at a time, and do not use the laptop while it runs.

## Octopath without supervision (`octo`)

```sh
scripts/remote/vfdev octo Conditions=full,full,full Prefix=base Captures=2          # 3 launches with the preset: baseline
scripts/remote/vfdev regress --make scripts/remote/baselines/x.json "escena" 'D/base-full-b01*.csv' 'D/base-full-b02*.csv' 'D/base-full-b03*.csv'
scripts/remote/vfdev octo Conditions=factory,streaming,visual,async,full,full,async,visual,streaming,factory Prefix=fac   # ABBA per factor
scripts/remote/vfdev octo Conditions=daemonall85,daemonall75 Prefix=all Load=chrome   # F4 daemon 'all' arm with Chrome in the background
scripts/remote/vfdev octo Conditions=full Prefix=reg Captures=0 Warmup=0 Leave=1    # only open and load; the game stays open
scripts/remote/vfdev run ab Api=d3d11 Process=Octopath_Traveler2-Win64-Shipping.exe Reps=3 Seconds=120 Warmup=1 Load=none LabelPrefix=reg
scripts/remote/vfdev run ab Api=d3d11 Process=Endfield.exe Reps=3 Seconds=120 Warmup=1 LabelPrefix=all ConfigOn=auto_priority_separation=true,auto_game_dvr_off=true,auto_vram_reporting=true,auto_engine_presets=true   # F4: off vs the daemon with everything useful on
scripts/remote/vfdev run octo-close                                                  # closes the game and returns Engine.ini
```

Each condition is 1 launch (~7 min with `Warmup=1 Captures=1`): it closes the game, writes its `Engine.ini`, opens it with `steam://rungameid/1971650` (through `explorer`, so it runs as the user and not elevated; it checks that the parent is `steam`), waits 45 s for the title, presses Enter with waits of 4, 4, 4 and 50 s, and checks the scene: a non-black `dda` capture, game in the foreground and 15-55 FPS over 15 s of PresentMon (title and menus run at 60). Before each key it checks that the screen is not locked (`LogonUI`) and that the game is in the foreground. If something does not add up (window that does not appear within 120 s, parent that is not Steam, locked screen, black capture, FPS out of range) it saves `<Prefix>-bNN-fail.png`, closes the game, returns `Engine.ini` and exits with 1; it does not retry.

- Conditions (groups of the preset in `src/optimize/steam/engine_presets.cpp`, with this laptop's values): `factory` has no `[SystemSettings]` block; `streaming` = `r.ShaderPipelineCache.Enabled`, the 7 `r.Streaming.*` and `r.OneFrameThreadLag` (lines 144 and 164-171); `visual` = the 18 quality cuts (172-189); `async` = `r.RDG.AsyncCompute` and `D3D12.AsyncCompute` (190-191); `full` = all 29; `fullcap` = `full` plus `t.MaxFPS=39`; `vshadow`, `vlight` and `vpost` = the visual cuts split into shadows (6), light (5) and post-processing (7); `keep` does not touch the file; `daemon0`, `daemon85fxaa` and `daemonall85`/`daemonall75` start the daemon with `auto_engine_presets` (85/75 % internal resolution with FXAA; the `daemonall*` ones add `auto_priority_separation`, `auto_game_dvr_off` and `auto_vram_reporting`). `Load=chrome` starts the shared Chrome background load (`scripts/bg_load.ps1`) around every measured capture, warm-ups included; `none` is the default.
- The `Engine.ini` it finds is saved to `C:\ProgramData\VegaFlow\octo\Engine.orig.ini`; `octo_close.ps1` returns it, compares the SHA-256 and deletes the copy. It refuses if that copy already has `[SystemSettings]` (it would not know which one is the factory one). Even so, copy the `Engine.ini` yourself outside the game folder before starting.
- It measures with the daemon off (it refuses if it is running). Labels: `<Prefix>-<cond>-bNN[cK]` count; `wu-…` (warm-up) and `chk-…` (check) do not, and do not share the prefix with those that count, so `vfdev fetch <Prefix>` brings only the good ones.
- Verification captures: `C:\ProgramData\VegaFlow\screens\<Prefix>-bNN-title.png`, `-loaded.png`; `vfdev octo` brings them to `build/octo/` (or `VFJOB_OCTO_OUT`).
- **If `octo` is cancelled or goes past its limit**, the runner kills its process tree and the `finally` does not run: `Engine.ini` stays with the last variant, the copy remains in `C:\ProgramData\VegaFlow\octo`, and the game (a child of Steam, not of the job) stays open. Fix it with `vfdev run octo-close`.
- SCSKiller: the start line says whether it is running and whether its `d3d11.dll` is in the game folder; closing it is manual (authorized procedure in the project memory).

## Scouting a game without supervision (`scout`)

`vfdev scout NAME [--reps N] [--seconds S] [--dry-run]` chains `game NAME enter`, a 120 s diagnosis (`bench` → `fetch` → `vfdiag --json`), the A/B tests that `scout_ab.json` lists for the diagnosed class (the `always` list first: CPU Sets against CCX), a draft report and `game NAME close` (always, even if a step fails). It needs the recipe `games/NAME.json`; defaults are 3 reps of 60 s (`--reps` 1..20, `--seconds` 30..300). If `enter` does not end in `lista`, no A/B runs and the exit code is 2. A failed A/B shows as `fallo` in its row and the next one runs. The last line is `SCOUT NAME clase=<c> ab=<n> informe=<ruta>`.

The draft is `build/scout/DATE-NAME/report.md` (not versioned); move it to `docs/measurements/` by hand once reviewed. `--dry-run` prints the jobs without calling the laptop. `scout_ab.json` only takes boolean keys that exist in `rust/vegaflow-core/src/policy/config_file.rs`; `tests/test_vfscout.py` checks it.

## Verifying the GUI (`gui-verify`)

```sh
scripts/remote/vfdev gui-verify [DESTINO]   # build/gui-verify by default
```

Runs `cross-test`, locks the ACL of `C:\dev\vf-run\build\` and launches `jobs/gui_verify.ps1` elevated in session 1 (1 scheduled task, without needing `vfdev deploy`). It starts the test daemon (`--daemon` without `--observe`) elevated and the GUI (`--gui`) unelevated, goes through the 8 tabs (plus Requirements), presses each button through UI Automation against `tests/e2e/gui_buttons.tsv`, checks the real effect and the persistence after reopening the GUI, and measures flicker through `BitBlt` on the composed screen. It brings `report.tsv` and the captures to `build/gui-verify/` and exits with `1` if any row is not `OK`. At the end it always cleans up, restores the ACL and checks `state`.

## Security

- The runner runs elevated in the desktop session. It only runs scripts from the package installed in the runner folder (only administrators can write it) and checks their SHA-256; parameters are validated with a regular expression and cannot start with `-` or contain quotes.
- Changing which jobs are allowed requires `vfdev deploy` with an administrator's SSH key.
- Jobs get their own protected `TEMP` from the runner: anything the user must write (browser profiles) needs an explicit path, as `bg_factors.ps1` and `ab_loop_task.ps1` do.
- The VegaFlow folder is set by SID (`*S-1-5-32-544`, `*S-1-5-18`, `*S-1-5-32-545`): text names fail on a Spanish-language Windows. `doctor` reports `carpeta_escribible_por_usuarios`.
- PresentMon and `drawstress` were copied from a user folder without verifying their signature.

## Deployment and runner hash

The newer versions of `Install-WinBridgeJobs.ps1` require the SHA-256 of `runner.ps1`. It must be taken from the WinBridge source repository (`bootstrap/jobs/runner.ps1`), never from the `runner.ps1` installed on the laptop, because the check would then compare a file with itself:

```sh
export VFJOB_RUNNER_SHA256=$(shasum -a 256 <winbridge>/bootstrap/jobs/runner.ps1 | cut -c1-64)
scripts/remote/vfdev deploy
```

## Limits

- 1 job at a time (maximum queue of 20) and session 1 only: there are no session 0 jobs.
- A `main` daemon copied to `C:\ProgramData\VegaFlow` without `config\change_journal.vfj` hangs on its first start through `VegaFlow-Start`: it asks the restore-point question in the console (`src/app/main.cpp:214-216`) and the task's hidden console counts as interactive. Details and how it was handled: `docs/measurements/2026-11-22-octopath-f2-4.md`.
- After a restart you must sign in to the laptop; automatic sign-in does not work with the current Microsoft account.
- Only `gui-keys` presses keys and only `gui-wheel` turns the wheel (Tab, Enter, Esc, Space, arrows, Ctrl+1..8), and only if the foreground window is the TEST GUI; `{SPACE}` activates owner-draw buttons, Enter does not. `gui` opens `--gui` (unelevated client; the daemon runs separately with `daemon-start`). To see the screen: `vfdev run screenshot Name=x` and `scp` of the PNG. It uses Desktop Duplication (`method=dda`), which sees full-screen games; the older GDI method came out black in those cases and remains as a fallback (`method=gdi`). Without `setup_capture.ps1` installed, it falls back to the fallback.
- The `vfjob` MCP no longer exists and was removed from the Claude Code configuration on 2026-11-05.
