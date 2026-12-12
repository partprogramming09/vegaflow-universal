# Changelog

All notable changes to VegaFlow Universal. Format: [Keep a Changelog](https://keepachangelog.com/en/1.1.0/);
versions follow [Semantic Versioning](https://semver.org/).

## [Unreleased]

## [0.5.0] - 2026-12-10
A stability release, still beta: the window starts the daemon by itself with no UAC prompt, closing it gives everything back, and the screen controls, status bar and keyboard navigation no longer misbehave.

### Added
- The APU mode you choose in the window is remembered: the daemon saves it in `config.json` (`apu_gpu_priority_at_start`, false by default) and applies the last mode when it starts, unless it is in safe mode. Giving everything back keeps the key.

### Changed
- The app is marked as beta in the window, the tray tip and the README.
- The window starts the daemon by itself through the scheduled task `VegaFlow` that the installer always registers, with no UAC prompt; `-Autostart` only adds the logon trigger. Without the task, the window falls back to the UAC prompt.
- Closing the window stops the daemon and gives everything back, without asking, also when the daemon is still starting (the window waits up to 5 s for it).

### Fixed
- No "unclean exit" notice after a clean close.
- Launcher hosts are never classed as games, and detection opens the service manager once per sweep; a negative anti-cheat answer is kept only 250 ms (a positive one 2 s), so a game that just started is not missed.
- The pipe client's waits can be cancelled, and a failed stop-event creation no longer makes every wait fail.
- Closing the window: the window and tray icon hide before waiting on the daemon, open dialogs are cancelled and changes kept when the Windows session ends, no new dialogs open while closing, and a slow UAC launch that finishes after close still gets the shutdown.
- Screen controls stay inside the content area after scrolling, resizing or switching tabs, and no longer draw over the status bar (the window's composited painting ignored their clipping regions).
- The status bar shares narrow widths without overlaps; status-bar buttons are reachable with Tab and Ctrl+N focuses the new tab; memory screen texts are in Spanish and sentence case.

## [0.4.0] - 2026-12-10

One window instead of two: a double-click now opens the window that asks the daemon, and the old elevated window is gone. Unreal Engine games can run at a lower internal resolution, set per game, and the session report says whether the laptop slowed down from heat.

### Changed
- Starting the program with no arguments (double-click) opens `--gui`, the window that asks the daemon through the pipe. It no longer asks for administrator rights; if the daemon is not running, the window offers to start it.

### Removed
- `--gui-local` (the old in-process window that asked for administrator rights and applied changes itself). Passing it is now an unknown-option error (exit code 2), like any other option that does not exist.

### Added
- Unreal Engine preset: optional internal resolution, `unreal_internal_resolution` in `config.json` (0 = off, the default; 50 to 100 percent), with `unreal_resolution_upscaler` choosing FXAA (default) or TAAU. It needs `auto_engine_presets`. At 85 with FXAA it gave +24% average FPS in Octopath Traveler II on the Vega 6 test laptop.
- Per-game internal resolution: `unreal_internal_resolution_per_game` in `config.json` maps a game's exe to 0 or 50..100 (up to 64 games) and falls back to the global value. The window sets it for the game running now (row "Resolución interna (este juego)" in Ajustes) through a new pipe order, the 28th.
- Session report: a "Calor" line says whether the game ran limited by heat, limited without heat, or not limited, from Windows thermal and performance-limit counters; the effective Windows power mode is also written there, in the daemon log and in `--doctor`.
- `--doctor` (text and `--json`): a read-only "Machine" section with memory modules, refresh rate, HAGS, HVCI and orphan Vulkan layers. Each fact says unknown when it cannot be read; the exit code does not change.
- Dev scripts: `vfdev run gui-wheel` turns the real mouse wheel over the test window and grabs frames mid-scroll.

### Fixed
- The automatic Unreal Engine preset now survives the game rewriting `Engine.ini` at start: the daemon checks for its marker in the file instead of trusting the `.vegaflow.bak` copy, and puts the block back at most twice per game session.
- A double-click no longer leaves a black console window open behind the window; starting `--gui` from a terminal keeps that terminal.
- Window: scrolling any page no longer leaves duplicated controls or half-painted frames; the page and its controls are drawn in one pass.

## [0.3.3] - 2026-12-04

The window gets its own icon, a dark title bar and a glyph beside each menu entry, and the saving count no longer counts processes that Windows refused.

### Added
- Window: VegaFlow application icon, a dark title bar, and an icon glyph beside each sidebar entry (Segoe Fluent Icons, falling back to Segoe MDL2 Assets); Configuración has its own sliders glyph, apart from the system-settings gear.
- Benchmarks: `bench.ps1` reports median GPU and CPU busy milliseconds per frame; the A/B loop adds a cooldown and a guard against foreign CPU load, and warns on noisy baselines.
- Dev scripts: `vfdev ps`, `vfdev gui-tour` (screens of every page compared by pixels) and a guard that stops the installed VegaFlow before tests.

### Fixed
- A background process counts as "saving" only when Windows accepted EcoQoS; one where only memory or I/O priority was lowered is no longer counted, in the daemon or in the window. The isolation status reports EcoQoS and secondary-core counts apart.
- Window: the title shows in the title bar and taskbar, the footer replaces the connecting banner once the link is up, the empty History card fits its sentence, and the waiting card says "Modo seguro" once.
- A/B loop: CPU load is read from raw CIM counters, so it works on localized Windows.

### Changed
- CI: the secret scan also runs on every push to `main`. A test proves every window order reaches the daemon and covers all 27.

## [0.3.2] - 2026-12-01

### Added
- Installer: `install.ps1` also creates a `VegaFlow.lnk` shortcut on the public desktop (all users, skipped by `-NoShell`), and `uninstall.ps1` removes it only if it points to the installed daemon. It never saves through a link or folder planted at that path, and a damaged `.lnk` no longer stops the uninstall.

### Changed
- Docs: the guides index opens with a "Where the project stands" table (measured figures and what is not measured), every guide starts with a `Reader:` line, duplicated tier, security and SystemInfo text now links to its single source, and the Octopath reports carry before/after charts (`docs/measurements/img/`).

## [0.3.1] - 2026-11-30

The installer no longer follows links planted inside the install folder, and the local-AI claim is gone from the docs.

### Fixed
- Installer: it refuses an install folder that is itself a junction, and it protects the install tree through open handles (`scripts/package/protect_tree.ps1`) instead of `icacls /T`, which followed junctions. This closes the race between the link check and the permission change. Declared limits: paths longer than 259 characters and UNC paths make the installer stop with an error before it touches anything.
- `vfdev` deploy stops if the runner hash cannot be computed; the attack prerequisites check that the compiler built them.

### Changed
- `protect_tree.ps1` ships in the package and is listed in `SHA256SUMS`; `install.ps1` runs it from the bytes it just verified.
- CI builds the package zip on Linux and runs the install and uninstall package test on a Windows runner.
- The local-AI use case (`llama-bench`) is dropped from the docs by decision; windowless targets still work for any program in `custom_game_exes`. Still **not measured** on hardware: an Epic or GOG game, and F5.1 gain.

## [0.3.0] - 2026-11-29

The window no longer needs administrator rights: it is a separate process that talks to the elevated daemon over a named pipe (F6).

### Added
- Window without administrator rights (F6): plain `--gui` opens an unelevated window that asks the elevated daemon for every read and change over a pipe, with a closed list of 27 orders (`src/model/ipc_protocol.hpp`). Guide: `docs/guides/running-without-admin.md`; security model: `docs/guides/security.md` §4.
- `--daemon` runs the elevated background process and serves the pipe by default; `--no-ipc` turns the pipe off; `--gui-local` keeps the old single-process elevated window.
- "Activar" button: when no daemon is running, the window starts it with one UAC click; until then it shows data it can read itself (system info, the Ajustes switches) and says the daemon is off.
- Dialog on close: the window asks whether to leave VegaFlow's changes in place or give everything back (`GiveBackAll`), and a daemon it started is asked to shut down with the same choice.
- Start-up notices in the window: the daemon answers the journal and restore-point start-up questions over the pipe and shows them in the status instead of asking in a console.
- The autostart task starts the daemon with `--daemon`; the package test checks it (F6.2).
- Attack tests for the pipe from an unelevated process (`ipc_attack`, `ipc_attack2`: malformed frames, out-of-range enums, name and size caps, rate and storms, hijack attempts, restricted token, slow handler) and an end-to-end job on real Windows (`ipc_e2e`).

### Changed
- `--gui` no longer asks for administrator rights. The old behaviour is `--gui-local`.
- Flag contract: `--gui` combined with `--observe`, `--elevate`, `--dry-run`, `--once` or `--monitor` is now a usage error (exit code 2); use `--gui-local` for those. `--daemon --observe` is the daemon that changes nothing.
- `ResolvePendingJournal(RevertAll)` reverts only the previous session's journal entries and RegBackup records, not what the current session changed.
- Status reads at rest no longer load DXGI (+4.2 MB of private memory avoided); purging memory and switching the VRAM override off do the same. The window reads the GPU numbers itself.
- Not measured: the memory and CPU of the window and the daemon together, the time to connect and to show the first snapshot, and the delay of an order (see `docs/measurements/verification-status.md`).
- F5 follow-up measurement (2026-11-29, `docs/measurements/2026-11-29-f5-real-games.md`; the F5 features themselves shipped in 0.2.0): F5.1 (process tree) shows no FPS regression in an ABBA run in Octopath Traveler II with headless Chrome in the background (-0.16 FPS, 95 % interval [-0.54, +0.21], 3 captures per condition), but that load cannot show its gain, so **no gain is measured**. F5.2 (windowless targets, OpenGL) and F5.3-F5.4 (Epic and GOG folders) are still **not measured** on hardware: no `llama-bench` and no Epic or GOG game on the test laptop.

### Security
- Pipe hardening: DACL and integrity level of the pipe, the client verifies the server (the daemon's token, falling back to the pipe owner, SYSTEM accepted) and the server verifies each client; pipe clients with a restricted token are refused.
- The elevated daemon does not read the Steam folder from `HKCU` (a lower-privilege user could write it) and rejects unsafe `installdir` names; it launches in the folder of its own exe.
- Limits: 100 ms floor on write orders without a cooldown, 110 ms spacing of repeated writes from the window, a 256 cap on excluded games and bounded response bodies; a held `LimitReached` order cannot be overwritten by a second one.
- The pipe server shares ownership of its handler and no longer leaks a thread handle; the daemon's command event outlives the callback that rings it.
- Protocol: stricter exe-name stems, enum bounds taken from header constants, a fuzz test that reaches responses.

### Fixed
- `RevertAll` restores the RegBackup originals before the journal, so a key rewritten in this session keeps Windows' original value; it reports a failed RegBackup restore, counts RegBackup records from earlier sessions as pending, and closes every open entry of a reverted key. C++ Test 189.
- The start-up baseline (journal and RegBackup) is read in `main.cpp` before the session opens and before any automatic change.
- `GiveBackAll` over the pipe no longer ends `--observe`.
- The window never says "Conectando" while it is showing data; reads back off when the daemon is slow and a lost order is not repeated blindly.
- Snapshot decoders accept minimal rows; `RescanGames` carries no AppID.

## [0.2.0] - 2026-11-25

New native GUI (Win32, owner-draw controls reachable with Tab).

### Changed
- The window hidden in the tray sleeps on events instead of polling (F4.1): with no game and the window hidden, nothing wakes the process until a foreground, device or power event, or the 30 s safety net.
- Dialogs follow the dark theme (F4.x), including the question about a broken `config.json`.
- A `config.json` that cannot be read is now the person's decision: "Valores de fábrica" (saves a copy of the broken file first) or "Abrir el archivo" (F4.4); before, the daemon went on silently with factory values.
- `session/` is a strict layer (F4.3): it includes nothing from `detect/`, `optimize/` or `windows/`, and `scripts/ci/check_layers.sh` has no exception list. The Windows reads behind `--doctor`, `SystemInfo` and the Ajustes switches, and the game-file buttons, go through ports (`DoctorProbe`, `SystemReads`, `TweakControls`, `GameFiles`); `run_cycle` and the `--status`, `--purge-now` and `--dry-run` commands moved to `app/`. No behaviour change; host tests went from 134 to 268.
- The Unreal Engine `Engine.ini` preset is off unless `config.json` sets `auto_engine_presets` to `true`; it also has an experimental row in Ajustes.
- `--doctor` and `--status` say why the profile is what it is (`VfDecisionReason` mask, one line per rule that fired).
- `--vram-override` and `--observe` help text now describe what the code does.
- No tier caps the CPU frequency any more (`cpu_stapm_cap_mhz = 0`, Smart Uncapped Boost); the old 3000/3400 MHz caps in the docs were removed. Not A/B measured: see `docs/mediciones/estado-de-verificacion.md`.

### Added
- Epic and GOG game folders (F5.3, F5.4): `*.item` manifests and the `GOG.com\Games` registry key are read by the Rust core and their folders join the sandbox with the same checks as a Steam game folder (real path, anti-cheat scan; a game that names an anti-cheat is never modified). Not yet tried with a real Epic or GOG install; the Juegos list still shows Steam only.
- Process tree (F5.1): an unknown child of a throttled or eco-only program (a WebView2 helper, a worker) takes its parent's action. The game, its children, store launchers (Steam and others lend nothing to what they start), Windows processes, per-program exceptions, anti-cheat and any link that cannot be proven (parent exited, reused PID, cycle) are never touched. Not A/B measured.
- Programs without a window listed in `custom_game_exes` (for example `llama-bench`) use the cached session instead of a full scan each cycle (a game brought to the front still takes over), and OpenGL is detected (F5.2). Not measured on hardware.
- "Copiar informe" in the tray menu (F4.1): the same plain-text report as on Inicio, with the Windows user name replaced by <usuario>.
- Memoria tab drawn natively (F4.2): reachable with the keyboard (one Tab stop for the thread map, arrows to move) and a side menu that screen readers and Tab can reach.
- Screens: Inicio, Juegos, Programas, Tu equipo, Configuración, Requisitos, plus Ajustes del sistema and Historial.
  Plain-language text; every tweak shows its evidence status and whether it is measured.
- Juegos: per-game "Aplicar perfil", "Volver al archivo original", "Me fue mal en este juego" (restores the files and
  excludes the game), "Volver a incluir" and DXVK install/remove; anti-cheat games are never touched.
- Programas and Configuración are saved to `config.json` and read back (round trip tested).
- Per-row undo in Historial and a "Devolver todo a como estaba" button.
- Inicio card "¿Algo va mal?": "Devolver todo a como estaba" and "Copiar informe" (plain text on the clipboard: version, machine, memory, the last 30 changes with before and after; the Windows user name in any path is replaced by <usuario>).
- `dxvk.conf.vegaflow.bak`: the game's own `dxvk.conf` is copied before DXVK is deployed and put back on removal.
- `session/` layer: pure screen models and the action objects behind the buttons, tested with in-memory fakes of the
  file system, registry, power plan and clock. `scripts/ci/check_layers.sh` enforces that `ui` includes only `session`
  and `model`.
- WCAG contrast test of the palette; adversarial tests for every new screen and action object.
- `--observe` with `--gui`: opens the window without automatic changes. Remote jobs to open, drive and close the
  test GUI.

### Changed
- The window asks Windows for "DPI unaware, GDI scaled" instead of per-monitor awareness (it was tiny at 125 %) and
  fits the work area (at 150 % on a 1080p screen its status bar hid under the taskbar).
- `WM_COMMAND` is no longer let through the UIPI filter, so a lower-integrity process cannot click the elevated window's
  buttons; a second launch brings the window forward with a registered message instead.
- "Me fue mal en este juego" saves the configuration before touching any game file; a refused save leaves the game as it was.
- `IsDxvkInstalled` needs the VegaFlow marker in `dxvk.conf`: a game that ships its own `d3d11.dll` and `dxgi.dll`
  is no longer reported as having DXVK.
- The UMA guard is shown as active only outside safe mode.
- Memory percent on Inicio is computed in 128 bits; path comparisons fold case the Windows way.

### Fixed
- Safe mode is now honoured by `--monitor` too: before, `--observe --monitor` ran the real cycle. The safe-mode notice says why it is on (`--observe` or two unclean exits) instead of always blaming crashes, and the GUI sidebar shows "Modo seguro: sin cambios" instead of "Auto-Suspensión: ACTIVA". The dry-run `[KPI]` line now says FAILED at 15 MB or more instead of always "passed", the dry run says how many processes *would be* isolated, and a second start with no window to focus says so. Checked by C++ Test 104, the package test (60 passed) and a screenshot of the GUI in safe mode.
- Registry backup records were named with `std::hash`, which a different compiler or build may compute differently; VegaFlow would then miss the first backup and save a value it had already changed as the "original". Records now use a fixed FNV-1a name, and records written by older builds are still found when backing up and restoring. C++ Tests 89 and 103.
- Restoring a game or a background process set its I/O priority to 1, which Windows reads as Low (IO_PRIORITY_HINT: 0 VeryLow, 1 Low, 2 Normal), so every program VegaFlow had confined kept a low disk priority. It now goes back to Normal (2); crash recovery too. C++ Test 102 checks it on Windows.
- `--dry-run` with `--monitor` now only simulates; before, the monitor ran the real cycle. An unknown or mistyped option (`--dryrun`) now stops with exit code 2 instead of being ignored and starting the real daemon. Checked by `tests/package/package_tests.ps1` (52 passed on the test laptop, 2026-11-20).
- `--dxvk-install` and `--dxvk-remove` no longer take the next option as their path (`--dxvk-install --dry-run` used `--dry-run` as the folder and dropped the simulation); a missing path exits with code 2. A dry run of either now fails, instead of reporting success, when the game folder does not exist or may not be changed (anti-cheat or outside the allowed folders), as the real run would. `--elevate --dry-run` and `--elevate --observe` on an elevated process now simulate or observe instead of exiting, and `--elevate` hands every argument to the elevated instance whole, quoted by the Windows rules (a path ending in `\`, an empty value or one with a quote inside used to be split or merged; C++ Test 105). Checked by the package test (56 passed) and C++ Tests 16 and 102 (102 now also covers crash recovery).
- A command-line path with "ñ" or an accent (`--dxvk-install "D:\Juegos\Año"`) arrived broken: Windows hands `main` its arguments in the ANSI code page (1252 on the test laptop) and VegaFlow read them as UTF-8. The arguments are now read from `GetCommandLineW`. C++ Test 106, which also checks that Windows reads back every argument `--elevate` forwards.
- At start (not in `--observe` or safe mode), values that still hold the exact 0.1.x string
  `SwapEffectUpgradeEnable=1;GpuPreference=2;AutoHDREnable=0;` lose its GPU and HDR part and keep the Flip switch; each
  change is journaled and can be undone from Historial.
- Listing a registry key's string values no longer stops at the first value longer than the buffer; that value is
  skipped and the rest are still read.
- Turning VRAM reporting off no longer writes an invented 512 MB: it puts back only the saved original.
- DXVK: a failed backup of the game's own `d3d11.dll`/`dxgi.dll` now stops the install instead of overwriting them; a
  failed copy undoes the half install; removal keeps the `.original.bak` until the original is back and says so when the
  game (open, with the DLLs loaded) blocks it; a game's own DLLs with no VegaFlow marker are never deleted, also from
  `--dxvk-remove`.

- Windowed-game Flip upgrade (E1.4): writes only `SwapEffectUpgradeEnable=1` into the game's `UserGpuPreferences`, so
  the user's `GpuPreference` and `AutoHDREnable` stay as they were (it used to force high-performance GPU and HDR off);
  `HIGHDPIAWARE` is appended to the game's `AppCompatFlags\Layers` instead of replacing its other flags, and skipped when
  another DPI mode is set; applying it again writes nothing and adds no second journal entry.
- Game Bar capture off no longer turns Fullscreen Optimizations off. The four `GameDVR_*FSE*` values are now a hidden,
  unmeasured compatibility row in Ajustes ("apagar las optimizaciones de pantalla completa", for old DX9/DX10 games) that
  the daemon never applies by itself; turning it off puts back only the saved originals.

### Removed
- Unreachable handlers for the old "apply preset" and "elevate" buttons (a posted `WM_COMMAND` could have reached
  them) and the unused in-memory audit list.
- `ExcludeGameAndRevert`, which nothing called: the GUI excludes a game through the Games screen and the next cycle
  restores it. C++ Test 55 now checks that path.
- `ApplyDirectFlipUpgrade` (`AutoFlipModel=1;DirectFlip=1`, keys with no official source) and
  `RemoveFlipModelUpgrade`, which deleted the whole per-game values; neither had a caller outside the tests. Undo goes
  through the change journal, which puts back the exact previous values.

### Known limits
- The window does no DPI scaling of its own (fixed pixels): Windows enlarges it. Checked with screenshots at 125 % and 150 % (not 175 %). Screen readers were not tested.
- Some actions still live in `gui_mode.cpp` (telemetry poll, purge, isolate, restore CPU affinity, history poll): they
  call Windows classes that have no fakes.
- Tab 2 (Memoria UMA & Núcleos CPU) is still the old GDI view.
- "Devolver todo a como estaba" writes Windows defaults without a prior copy for several settings.
- The UMA guard reads a per-process DXGI counter, so it may never see a game's memory use.
- Not built yet: pause VegaFlow per game, welcome screen, panic hotkey, controller input, dry-run preview, copyable
  report, exit warning. Configuración saves at once, but the daemon reads interval and memory limits at start.
- See `docs/mediciones/estado-de-verificacion.md` for what is measured and what is not.

## [0.1.0] - 2026-11-14

First packaged release. Windows x64 only; the binary is not code-signed.

### Added
- Windows daemon (C++20) with a Rust core (`rust/vegaflow-core`) that makes the decisions behind injectable ports.
- Universal device profile: CPU, GPU with its connection type (integrated, discrete, eGPU), RAM, storage, power,
  display, Windows and architecture, read through DXCore and SetupAPI.
- CPU topology for hybrid Intel (low-power E-cores excluded), multi-CCD AMD and more than 64 logical processors.
- Process classification with a full-path check, DX3D DLL check and generic anti-cheat signals; games with
  anti-cheat are never touched.
- One memory-purge rule and one UMA guard (threshold 0.85, shared 90 s pause).
- Game `.ini` and Unity `boot.config` editor that keeps BOM, UTF-16 and CRLF, with a `.vegaflow.bak` copy verified
  byte by byte before anything is written.
- Atomic change journal (`config\change_journal.vfj`): safe mode after two abnormal exits, recovery with
  `--restore-registry`, optional System Restore point.
- File access limited to an allow-list of folders (junctions and 8.3 names resolved, checked by handle).
- `config.json` next to the executable, read only if no other account can write that folder.
- Package with `install.ps1` and `uninstall.ps1` (both with `-DryRun`), SHA-256 checks and an Add/Remove Programs
  entry. `vegaflow_daemon.exe --version`.

### Removed
- ETW frame telemetry and every FPS field: VegaFlow is not a frame-time meter.
- The C++ copy of the CPU Sets split, the 0.5 ms NT timer tweak and the MMCSS `GPU Priority` tweak.

### Changed
- The window no longer shows the test laptop's CPU or GPU on other machines, no longer uses another program's
  name for its window class and title, and its texts no longer promise gains.

### Known limits
- The new GUI (plain-language text, evidence status per tweak) is planned for 0.2.0.
- Tweaks without their own measurement are listed as not measured in `docs/mediciones/estado-de-verificacion.md`.
