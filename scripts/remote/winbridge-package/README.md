# VegaFlow package for the WinBridge runner

The 10 jobs of `vfjob` (`state`, `doctor`, `restore`, `daemon-start`, `daemon-stop`, `game`, `kill-game`, `bench`, `ab`, `bg-factors`) as a package for the WinBridge runner (`docs/JOBS.md` in the WinBridge repository). `manifest.json` has the same parameters, regular expressions and limits as `install_runner.ps1`, plus `env.PRESENTMON_EXE`. The scripts are the same files from this repository, unchanged:

| Job | Script |
| --- | --- |
| `state`, `doctor`, `restore`, `daemon-start`, `daemon-stop`, `game`, `kill-game`, `bg-factors` | `scripts/remote/jobs/<name with _>.ps1` (`daemon_start.ps1`, `kill_game.ps1`, `bg_factors.ps1`...) |
| `bench` | `scripts/bench.ps1` |
| `ab` | `scripts/ab_loop_task.ps1` |

## Install or update (without UAC, over SSH as administrator)

On the laptop: copy `manifest.json` to `%LOCALAPPDATA%\winbridge\bin\jobs\packages\vegaflow\` and the 10 scripts from the table to its `scripts\` subfolder; then:

```
powershell -File %LOCALAPPDATA%\winbridge\bin\jobs\Install-WinBridgeJobs.ps1 -Packages %LOCALAPPDATA%\winbridge\bin\jobs\packages -AgentUser <usuario> -Update
```

Usage: `winbridge jobs run bench Process=drawstress.exe Label=x Seconds=15 WarmupSeconds=5`, `winbridge jobs run ab Api=d3d11 Reps=5 ...` (same as `vfjob run`, with `Key=value`).

## What changes compared with `vfjob`

- **Results of `bench` and `ab`:** the scripts write them to `<scripts folder>\..\bench\results`, that is `C:\ProgramData\WinBridgeJobs\bench\results` (previously `C:\ProgramData\VegaFlow\jobs\bench\results`). Whatever reads them (`vfjob stats`, `sync`) must be adapted.
- **Job environment:** `PATH` from the system only, `PSModulePath` from the system only, `TEMP` = `C:\ProgramData\WinBridgeJobs\tmp`. If a job needs anything else on the `PATH`, it goes in `env` of the manifest.
- **They depend on the old installation** (it stays in `C:\ProgramData\VegaFlow`): the tasks `VegaFlow-Start/Stop/State/Restore`, the daemon, `tweaks_state.ps1`, `tools\` (PresentMon, drawstress, busy.html). Do not retire that folder or those tasks; only the `VegaFlow-Run` task and `vfjob` once a measurement has been compared.
- 1 job at a time, maximum queue of 20, values that do not start with `-` or contain quotes, 200 bytes at most.
- `game`/`drawstress` and `PresentMon` are launched elevated from the runner; with an elevated window in front, WinBridge's `Click/Type/Move` fails (the error says so).

## Status (2026-11-05)

`vfjob` is retired: the `VegaFlow-Run` task is disabled (not deleted) and its files are in `scripts/remote/archive/`. The jobs run here; they are installed with `scripts/remote/vfdev deploy`. Tested on the new runner: `state`, `doctor` and a short `bg-factors` on D3D12 with `Diag=1`.
