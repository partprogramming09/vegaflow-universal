# F5 on the laptop: what was measured and what was not (2026-11-29)

> **Note:** this dated report records the measurement as it was taken; the living summary is [Verification status](./verification-status.md).

**Reader:** people and agents. Part of F5 (PR #39 merged, PR #38 pending).

![Octopath average FPS and 1 % Low with background Chrome, without F5.1 (25.46) against with F5.1 (25.30): no detectable difference](img/f5-reales.png)
> Chart generated with `python3 scripts/charts/measurement_charts.py` from the figures in this report; the tables below do not change.

**In short:** F5.1 does not worsen Octopath's FPS under a real background Chrome load (3 captures per condition, difference of −0.16 FPS with interval [−0.54, +0.21]), but that test **cannot show the gain** of F5.1: all Chrome processes already have a rule by name, so there are no unknown children to inherit. F5.2 and F5.3-4 could not be measured because the laptop does not have what is needed (and nothing was installed).

| Item | Status | What was measured |
|---|---|---|
| F5.1 gain (children that inherit the policy) | **[NOT MEASURED]** | The laptop does not have a heavy load with children of unknown name under a `Throttle` parent (see below) |
| F5.1 no regression (build with F5.1 against the previous one, background Chrome) | **[MEASURED]** | Interleaved ABBA, 3 per condition, see §1 |
| F5.1 same set of isolated processes (`--dry-run --once`) | **[MEASURED]** | 26 PIDs in both builds, §1.3 |
| F5.2 `llama-bench` ABBA | **[NOT MEASURED]** | There is no `llama-bench` or other local AI binary on the laptop, §2 |
| F5.3-4 real Epic/GOG | **[NOT MEASURED]** | No Epic or GOG game is installed, §3 |

## 1. F5.1: parent-child tree

### 1.1 Input → transformation → output

- **Input:** Octopath Traveler II (Steam, scene loaded from the autosave, `Independent Flip`) with a real background load: Chrome without a window (`--headless=new`) with the page `busy.html?n=6` (6 workers), 9 to 10 `chrome.exe` processes alive during the captures, plus what was already running on the laptop (the user's Chrome, EA Desktop, Epic Launcher, SCSKiller).
- **Transformation:** the daemon is switched between captures, the same game open in the same job, in ABBA order: captures 1..6 = A, B, B, A, A, B. **A** = `90d5731` (last commit before PR #39, without F5.1 or F5.2). **B** = `3f0a866` (merge of PR #39: A + F5.1 + F5.2). Both built with `scripts/build/build-cross.sh`, factory configuration (the VegaFlow folder is only written by administrators). Each capture: 120 s `bench` with 5 s of warm-up (`WarmupSeconds=5`), daemon started with the `VegaFlow-Start` task in session 1 (confirmed: `session=1`) and stopped with `VegaFlow-Stop` (RestoreAll). The daemon's `session_reports.log` recorded one Octopath session per capture.
- **Output:** frame CSV and `bench.ps1` JSON, analysed with `vfdev frames` and the chart from the script `scripts/remote/plot_ab_dots.py`.
- **Deviation from the brief:** B is `3f0a866` and not the current `HEAD` (`5f88d13`), because `HEAD` also adds the F6 pipe server and the VRAM change; this way the only difference between A and B is F5.1 + F5.2.

### 1.2 Results (literal figures from the JSON)

| Capture | Build | Frames | Average FPS | 1% Low | 0.1% Low | Frametime deviation (ms) |
|---|---|---|---|---|---|---|
| 1 | A | 2930 | 25.49 | 18.74 | 16.31 | 2.888 |
| 2 | B | 2909 | 25.31 | 20.1 | 16.44 | 2.673 |
| 3 | B | 2877 | 25.03 | 19.41 | 17.88 | 3.123 |
| 4 | A | 2893 | 25.18 | 20.41 | 19.57 | 2.71 |
| 5 | A | 2925 | 25.46 | 20.91 | 19.85 | 2.594 |
| 6 | B | 2907 | 25.3 | 20.44 | 16.17 | 2.761 |

All with `Hardware: Independent Flip` and `clean: true`.

| Measure (average FPS) | A (without F5.1) | B (with F5.1) |
|---|---|---|
| Median | 25.46 | 25.30 |
| Range | 25.18 – 25.49 | 25.03 – 25.31 |
| Mean ± 95 % confidence interval (Student's t, n=3) | 25.38 [24.95, 25.80] | 25.21 [24.82, 25.61] |
| Difference B − A | −0.16 FPS (−0.64 %), 95 % CI of the difference (Welch) [−0.54, +0.21] | |

Literal output of `vfdev frames`:

```
FPS medio: A 25.46 [25.18-25.49]  B 25.30 [25.03-25.31]  cambio -0.66%  -> no cuenta (necesita 1%, rangos sin solape y 5 capturas por condicion; n=3 y 3)
1% Low agrupado: A 19.91  B 19.73  cambio -0.91%  IC95 [-6.2%, +5.5%]  -> no cuenta (necesita capturas de 120 s o mas, cambio sobre 3% y un intervalo que excluya 0)
```

Chart by script: [`assets/f5/f5-1-abba.svg`](./assets/f5/f5-1-abba.svg) (one dot per capture, line at the median; generated with `python3 scripts/remote/plot_ab_dots.py`).

![F5.1 ABBA](./assets/f5/f5-1-abba.svg)

**Reading:** there is no detectable difference between A and B (neither gain nor loss), and the script's own verdict is "does not count" because it has 3 captures and not 5. This is a test of **no regression**, not of gain.

### 1.3 Why this load cannot show the gain of F5.1

F5.1 only touches an **unknown** child (class `UNKNOWN`, action "do not touch") of a `Throttle`/`EcoOnly` parent. Chrome's and Edge's children are called `chrome.exe` and `msedge.exe`: the rule by name (`process_class.rs`, Browsers class, `Throttle` by default) already slows them down in **both** builds, so A and B make the same decision by construction. I checked it with the real daemon: `--dry-run --once` of A and of B on the laptop's real state (no game; the user's Chrome open, EA Desktop, Epic, Steam) give exactly the same: `Background Processes Found: 26 PIDs` and `2 core IDs` in both (the output only differs in free memory and working set, which change between runs).

The other real trees on the laptop are out of scope by design: `EpicWebHelper` and `EACefSubProcess` hang off store launchers (the launcher cut gives no policy), and `msedgewebview2.exe` hangs off `SearchHost.exe` (a Windows process, cut). To measure the gain of F5.1 you need a `Throttle` app with helpers of another name (for example a Slack/Discord/Teams with `calls_voice=throttle`, or a browser with a heavy helper of another name), which is not installed.

### 1.4 Caveats

- n=3 per condition: sensitivity of about ±0.5 FPS; it is not the 5-capture criterion of the test plan.
- The 6 captures give ~25 FPS (not the ~30 of Octopath's clean-scene factory): the Chrome load was on for all of them.
- The Chrome load (temporary task `VF-F5-Load`) dropped on its own once during a previous attempt, and at the end of capture 5 the state marked 0 load processes; the controller restarted it before capture 6. I do not know at what point of capture 5 it dropped; its FPS (25.46) is not distinguishable from the others, and it is left in.
- No "daemon off" condition was taken in this ABBA; the isolation gain (+36 %) is already measured in other reports and is not compared here.
- A warm-up without the daemon (does not count) gave 26.58 average FPS and 10.6 of 1% Low with frametime deviation 14.529 ms, in `Legacy Flip`: the state of the first capture of a freshly opened game is different, which is why it is discarded.

## 2. F5.2: window-less target with local AI: [NOT MEASURED]

There is no `llama-bench` or equivalent binary on the laptop. Search: `llama-bench*`, `llama-cli*`, `llama-server*`, `ollama*`, `koboldcpp*` with `where /R` in `C:\Users`, `C:\Program Files`, `C:\Program Files (x86)`, `C:\ProgramData` and `C:\dev` (limit of 150 s per pattern, so it may be incomplete), and a depth-4 sweep of `C:\` and `D:\`; no results. There is only one Python (`C:\Users\<user>\.local\bin\python.exe`) without any AI library. Nothing was installed. To measure it, it is enough to install a `llama.cpp` binary (`llama-bench.exe`), add it to `custom_game_exes` and repeat the ABBA with `vfdev run bench`.

## 3. F5.3-4: Epic and GOG: [NOT MEASURED]

- **Epic:** the launcher is installed (`C:\Program Files\Epic Games\Launcher`, `EpicGamesLauncher.exe` running) but there is no game: `C:\ProgramData\Epic` does not contain any `.item` and `C:\Program Files (x86)\Epic Games` only has `Epic Online Services`.
- **GOG:** the key `HKLM\SOFTWARE\WOW6432Node\GOG.com` does not exist and neither does GOG Galaxy.
- **Pending measurement:** that the detector's Games tab lists the game, and that SandboxGuard allows its folder and rejects a foreign one.
- **What the user would install** (criteria, not a verified title): free permanently, **without anti-cheat** (EAC, BattlEye: SandboxGuard rejects them on purpose and the test would fail for that reason), small and DirectX 11. For GOG, the offline installer or the Galaxy client must write the `GOG.com\Games` key, which is the one F5.4 reads; a free candidate I recall, unverified, is *Beneath a Steel Sky* (classic adventure).

## 4. State in which the laptop is left

| Item | Before | After |
|---|---|---|
| Octopath `Engine.ini` (SHA-256) | `678e18a4…b817b` | `678e18a4…b817b` (same; `octo-close` too: `restaurado`) |
| `GameUserSettings.ini` (SHA-256) | `3ba74d30…cff38` | `3ba74d30…cff38` (same) |
| Installed `vegaflow_daemon.exe` (SHA-256) | `60B1B794…1081E` | `60B1B794…1081E` (restored) |
| `config\change_journal.vfj` | did not exist | deleted (the new daemon created it) |
| `vfdev run restore` / `state` | — | no error; `state` shows only "report only", with no deviating values |
| Test processes, task `VF-F5-Load`, PresentMon, Octopath | — | none |
| `.vegaflow.bak` files in the game folder or its configuration | — | none |

The copies of the test executables were left in `C:\dev\vf-f5` and the `f5-*` results in the WinBridge results folder.

## 5. Incidents during the measurement

- The **first attempt** of the ABBA was aborted: the Chrome load dropped before the first capture and, when a `bench` was cancelled, an orphaned `PresentMon` was left that made the next one fail (`PresentMon no genero datos`). The orphan was killed, checked with a short capture, and the run was repeated from scratch; the results above are only from the second attempt.
- The installed daemon (built on 2026-11-15) **has no `--version`**: launched with that argument it started as a daemon in session 0 and stayed ~25 minutes with no game. It was stopped with the `Global\VegaFlowStop` event (clean shutdown) and `restore` and `state` were run. Avoid `--version` with that binary.
- The `ab_profile.ps1` installed on the laptop is an earlier version (it does not pass `--daemon`), so the `daemon-start` job of `vfdev` does not work with the current package until a `vfdev deploy`; the `VegaFlow-Start` task was used directly.
