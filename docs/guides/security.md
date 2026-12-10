# Security: anti-cheat and SandboxGuard

**Reader:** people. Reviewed 2026-12-01.

**In short:** VegaFlow never injects code into or edits files of anti-cheat games, and every file and process action goes through `SandboxGuard`, which resolves the real path before a write.

## 3. Absolute security against anti-cheat systems and the SandboxGuard subsystem

VegaFlow Universal enforces a strict, inviolable security policy: **under no circumstances will DLLs be injected or files of games protected by anti-cheat systems be modified.** Every operation on disk and on processes is governed by an isolation and containment model formalized in the [`SandboxGuard`](https://github.com/partprogramming09/vegaflow-universal/blob/main/src/windows/sandbox_guard.hpp) module.

![If an anti-cheat is detected, VegaFlow runs the non-invasive path, which changes only Windows settings and forbids modifying or injecting game files; otherwise it runs the full path, which adds engine presets and memory purge.](./img/anticheat-safety-matrix.png)


### Signatures monitored in real time:
- **EasyAntiCheat**: `easyanticheat`, `EasyAntiCheat_EOS.dll`
- **BattlEye**: `battleye`, `beservice.exe`
- **Riot Vanguard**: `vanguard`, `vgk.sys`
- **HoYoverse Protect**: `hoyokprotect`, `mhyprot`, `mhypbase` (Zenless Zone Zero, Genshin Impact, Honkai: Star Rail)
- **Tencent AntiCheatExpert**: `anticheatexpert`, `randgrid.sys`, `acebase.dll`
- **Other integrity technologies**: `blackcipher`, `equ8`, `nprotect`, `gameguard`, `xigncode`

Any attempt to deploy DXVK or to overwrite files in a directory with these signatures is **rejected outright by the code** (`blocked_by_anticheat = true`), protecting the user's account from any risk of a ban.

When a protected game is detected, VegaFlow also makes no call to invasive process APIs (`PROCESS_VM_WRITE`), and applies only system-level changes (the Flip Model in the registry, cooperative CPU Sets and a high-precision timer).

### 3.1. Isolation and containment architecture: `SandboxGuard`
Implemented in [`src/windows/sandbox_guard.hpp`](https://github.com/partprogramming09/vegaflow-universal/blob/main/src/windows/sandbox_guard.hpp) and [`src/windows/sandbox_guard.cpp`](https://github.com/partprogramming09/vegaflow-universal/blob/main/src/windows/sandbox_guard.cpp), the `SandboxGuard` subsystem formalizes the **Zero-Trust File Access** security paradigm:

1. **Canonical normalization (`CanonicalizePath`)**:
   - `GetFullPathNameW` makes the path absolute and removes `.` and `..`.
   - The part of the path that already exists is opened and replaced by its real path (`GetFinalPathNameByHandleW`). This resolves junctions, symbolic links and 8.3 short names (`PROGRA~1`). Until 2026-11-10, the code used `weakly_canonical`, which under MinGW did **not** resolve junctions: a junction inside temp pointing to `System32` passed the check (measured on the laptop on 2026-11-10).
   - `\\?\C:\...` is treated as `C:\...`. Any other path starting with `\\` (network, `\\.\`, other forms of `\\?\`) is left as it is, and the decision rejects it for not being local.
   - It uppercases the drive letter and removes the trailing slash.

2. **Strict whitelist vs. system blacklist (inviolable priority)**:
   - **Blacklist (highest priority)**:
     - Categorical write block on disk roots (`C:\`, `D:\`) and on their direct child files (`C:\bootmgr`, `C:\test.txt`) (rule `drive_root`).
     - Critical operating system boot and paging files (`bootmgr`, `pagefile.sys`, `hiberfil.sys`, `swapfile.sys`, `ntldr`, `bootsect.bak`).
     - Windows and system directories (`GetWindowsDirectoryPath()`, `GetSystemDirectoryPath()`, `C:\Windows\System32`, `SysWOW64`, `WinSxS` and equivalents on any volume).
     - Shared system folders: `Program Files\Common Files` and `System Volume Information`.
   - **Where this rule lives:** the Rust core ([`path_policy.rs`](https://github.com/partprogramming09/vegaflow-universal/blob/main/rust/vegaflow-core/src/policy/path_policy.rs)) decides the blacklist classification, not C++. C++ canonicalizes the path, lowercases it with `towlower` (as it always did, so that it does not differ with non-ASCII text) and receives a verdict; the error messages stay the same. Rust and C++ are checked against the same case file, [`tests/vectors/sandbox_blacklist.tsv`](https://github.com/partprogramming09/vegaflow-universal/blob/main/tests/vectors/sandbox_blacklist.tsv) (52 cases; used by C++ Test 33 and by the Rust tests). Two behaviours that look strange are kept on purpose, because that is what the code did: `C:\WindowsApps` is blocked by the prefix `C:\Windows`, and a path `\\servidor\recurso` does not count as a disk root.
   - **Whitelist (allowed folders)**, compared folder by folder (`...\Local` does not allow `...\LocalOtraCosa`):
     - the folder of the VegaFlow executable (no longer its parent folder or the working folder);
     - `steamapps\common` of each Steam library listed in `libraryfolders.vdf` (no longer any path that contains `steamapps\common`). The Rust core ([`steam_library.rs`](https://github.com/partprogramming09/vegaflow-universal/blob/main/rust/vegaflow-core/src/policy/steam_library.rs)) reads the file once per run;
     - `%LOCALAPPDATA%`, the temp folder, `Documents\My Games` and `Saved Games`;
     - the install folder of each Epic and GOG game (F5.3, F5.4). Epic: the `InstallLocation` of each `*.item` manifest in `%ProgramData%\Epic\EpicGamesLauncher\Data\Manifests`, read by [`epic_manifest.rs`](https://github.com/partprogramming09/vegaflow-universal/blob/main/rust/vegaflow-core/src/policy/epic_manifest.rs) (only manifests whose `AppCategories` has `games` and that are not half-installed). GOG: the `path` of each `HKLM\SOFTWARE\WOW6432Node\GOG.com\Games\<id>` key, checked by [`gog_registry.rs`](https://github.com/partprogramming09/vegaflow-universal/blob/main/rust/vegaflow-core/src/policy/gog_registry.rs) (`gameID` must be digits and equal the key name; `exe` must lie inside `path`). Both files go through one strict reader, [`install_dir.rs`](https://github.com/partprogramming09/vegaflow-universal/blob/main/rust/vegaflow-core/src/policy/install_dir.rs): a plain drive path only (no `.`/`..`, UNC, device or `:` names), never a system folder (`C:\Windows`, `C:\Program Files` itself, `C:\Users` or a profile folder, `ProgramData`). These folders get the same checks as a Steam game folder: they are roots only if their real path is the path written (the junction rule below), and the whole game folder is scanned for anti-cheat like a Steam game. A game whose manifest or registry entry already names an anti-cheat (`EasyAntiCheat`, `BattlEye`... from the single list in `sandbox_core.rs`) is never a root at all, so it is never modified;
     - the folders registered at run time (`AddAllowedPath`) and the **read-only** ones (`AddReadOnlyPath`, for example the source DXVK DLLs: they can be read and copied, not written).
     - A folder on this list whose real path is not the path written (because it is a junction, a symbolic link or a volume mounted as a folder, or because it sits under one) **does not count**. The check uses a single resolution (`CanonicalizePath` compared with the path written with long names, case-insensitive), so changing the link midway does not help. The user who owns `Documents\My Games` or a Steam library could make it point to `C:\Program Files`, and the daemon, which runs elevated, would write there. The security review of phase 1 found this (2026-11-10); test 41 checked it in red before the fix.
     - It applies to the fixed folders, the Steam, Epic and GOG ones and the read-only ones. The `AddAllowedPath` ones (only the tests use them) are resolved when they are registered.
     - Cost: a Steam library on a disk mounted as a folder, a profile moved with a junction, or a VegaFlow installed under a link stop working (they are rejected with `NotWhitelisted`).
   - **One decision in Rust:** [`file_access.rs`](https://github.com/partprogramming09/vegaflow-universal/blob/main/rust/vegaflow-core/src/policy/file_access.rs) applies, in this order, the blacklist; "local paths only" (no device or network prefixes, no `:` streams, and only in the form that `CanonicalizePath` gives: no `/`, no double `\\` and no trailing slash, no names ending in `.` or a space, which includes `.` and `..`, and no NUL, because Windows would read those spellings as another path and the blacklist would not recognize them); the anti-cheat check (only on write); and the whitelist. An allowed folder that is a disk root, relative or on the network is ignored. C++ gathers the folders and checks the disk (anti-cheat); Rust decides. Shared cases: [`tests/vectors/file_access.tsv`](https://github.com/partprogramming09/vegaflow-universal/blob/main/tests/vectors/file_access.tsv) (C++ Test 40 and the Rust tests); Test 41 checks each whitelist flaw listed above on Windows.
   - **Remaining risk (Epic and GOG):** the manifests folder is under `ProgramData` and the GOG key is in `HKLM`; a program that can write them can add a game folder, which then allows writes to that folder only (no system folder, no junction, nothing with an anti-cheat). Folder trust (`only_admins_can_write`) is not applied to the manifests, the same as for `libraryfolders.vdf`.
   - **Remaining risk:** `libraryfolders.vdf` and the Steam path in the registry (`HKCU`) can be changed by the user. Adding a fake library only allows its `steamapps\common`, a folder that this user can already write, and never through a junction (see above). A hardlink inside an allowed folder that points to a protected file is not detected (the handle's path is the link's). It remains open, and it is not measured on the laptop whether a user without permissions on the file can create that hardlink.

3. **Quarantine and anti-cheat lockdown**:
   - If an active anti-cheat technology is detected through `DirectoryContainsAntiCheat` (a recursive scan of up to 4 levels of the folder tree) or `PathContainsAntiCheatSignature`, or if the flag `is_anticheat_protected = true` is passed explicitly, the sandbox activates an **immediate lockdown**:
   - Modify, copy and delete actions are denied unconditionally (`SandboxAction::Write`, `SandboxAction::Copy`, `SandboxAction::Delete`).
   - Only safe reading of metadata is allowed (`SandboxAction::Read`).

4. **Safe I/O wrappers** (`SafeWriteFile`, `SafeCopyFile`, `SafeRemoveFile`, `SafeReadFile`):
   - They first validate the path. Then they open the file with `CreateFileW` and **validate again the real path of the opened file** (`GetFinalPathNameByHandleW`). If that real path matches the one already validated, the decision (and the anti-cheat analysis) is not repeated; if it differs, the decision is made again with it. Only then do they change the content, through the same handle. In this way, a folder switched by a junction between the check and the opening is detected (test 42).
   - Writing does not empty the file on opening (`OPEN_ALWAYS`, not `CREATE_ALWAYS`): if the second check fails, the content stays intact, and a newly created file is deleted through its handle.
   - Copying reads the source through its handle (checked) and writes the destination the same way as `SafeWriteFile`; without `overwrite`, an existing destination is rejected (`CREATE_NEW`).
   - Deleting opens with `FILE_FLAG_OPEN_REPARSE_POINT` (a link deletes itself, never its target) and deletes through the handle.
   - What is left: missing intermediate folders are created before the second check. If someone changes a folder at that moment, empty folders may remain outside, but no file.

5. **`config.json`: safe reading and saving** (phase 1b, 2026-11-10). The daemon runs as administrator, so its configuration cannot come from a place that another account can write.
   - **One path only:** `<.exe folder>\config\config.json` ([`config_location.cpp`](https://github.com/partprogramming09/vegaflow-universal/blob/main/src/windows/config_location.cpp)), whatever folder it is started from. The installed copy is:
     - `C:\ProgramData\VegaFlow\config\config.json` when it is set up with `setup_tasks.ps1`, which copies the daemon and its config into that protected folder;
     - `C:\Program Files\VegaFlow\config\config.json` by default with the zip's `install.ps1` (its `-InstallDir` default).
   - **Only read if nobody else could have written it:** the `.exe` folder, the `config` folder and the file must be owned by SYSTEM, Administrators or TrustedInstaller, and no other account may have permission to write, delete or change permissions. C++ reads the owner and the DACL (the access list); [`folder_trust.rs`](https://github.com/partprogramming09/vegaflow-universal/blob/main/rust/vegaflow-core/src/policy/folder_trust.rs) decides. Otherwise, a warning is shown, the factory values are used, and nothing is saved. Running from a repository's `build\` folder (which the user can write to) always gives that warning. `setup_tasks.ps1` sets the owner to Administrators and, on reinstall, keeps an existing `config.json` only if its owner was already Administrators or SYSTEM before the permissions changed (one left earlier by another account is replaced with the repository's). A `config` folder or a file that does not exist yet does not count as untrusted; they are created inside the folder already checked.
   - **Own Rust reader, no dependencies** ([`json_text.rs`](https://github.com/partprogramming09/vegaflow-universal/blob/main/rust/vegaflow-core/src/policy/json_text.rs)): strict JSON (no comments, trailing commas or repeated keys, at most 64 levels), accepts the BOM that Notepad adds, and keeps the key order and the text of numbers. json.h was discarded because it fixed memory overflows on 5 and 8 November 2026.
   - **Rules** ([`config_rules.rs`](https://github.com/partprogramming09/vegaflow-universal/blob/main/rust/vegaflow-core/src/policy/config_rules.rs), cases in [`tests/vectors/config_rules.tsv`](https://github.com/partprogramming09/vegaflow-universal/blob/main/tests/vectors/config_rules.tsv)): ranges that keep the daemon working, not tuning advice (`poll_interval_ms` 250–60000, `min_free_ram_mb` and `min_standby_mb` 128–1048576, `cooldown_seconds` 10–3600, `max_game_disk_read_mb_s` 1–100000, `unreal_internal_resolution` 0 (off) or 50–100). A game name is an `.exe` with no path, which Windows reads as it is, that is not a device name (`CON`, `COM1`…) and is not a Windows process. The same rule applies to the `.exe` files that come from the Steam library.
   - **A bad value invalidates only its key** (it takes the factory value). A corrupt file, a file from a newer version or a rejected value **blocks saving**, and nothing is overwritten by itself: VegaFlow shows a dialog and the person chooses. «Valores de fábrica» (factory values) first copies the current file to `config.json.vegaflow.bak` and then replaces it; it is refused if the folder is not trusted. «Abrir el archivo» (open the file) opens it in Notepad so it can be fixed, followed by a restart. «Decidir después» (decide later) changes nothing. A file that cannot be read is offered only «Abrir el archivo», because it cannot be copied first.
   - **Saving without losing anything** ([`config_file.rs`](https://github.com/partprogramming09/vegaflow-universal/blob/main/rust/vegaflow-core/src/policy/config_file.rs)): the file is re-read, unknown keys are kept at any level, `"version": 1` is written, and the file is replaced whole (`SafeReplaceFile`: temporary file, flush to disk and `MoveFileExW`), so a power cut leaves either the old file or the new one. If a known key was changed by hand since the file was opened, nothing is saved (a restart is requested). A file without `version` is in the previous format; its memory keys are also accepted at the top level, and on saving they move to `memory`.
   - Tests: 44 (fake port), 45 (vectors), 46 (real permissions) and 47 (save to disk and read back). Test 34 also checks that the constants shared with C++ (configuration keys and SID types) have the same values in Rust (`vf_rust_bridge_constants`).
   - Known limits and open items: "Pendiente heredado de la fase 1b" ("open item carried over from phase 1b") in the plan (working material, outside the repository).

6. **Audit and violation log (`SandboxViolationRecord`)**:
   - Each unauthorized access attempt records an event with a precise timestamp in milliseconds (`timestamp_ms`), the requested action (`SandboxAction`), the technical reason (`SandboxDenialReason`) and an explanatory message for forensic traceability.

7. **Safe editor for game `.ini` and `boot.config` files** (phase 2, 2026-11-12):
   - Every modification goes through [`ini_merge.rs`](https://github.com/partprogramming09/vegaflow-universal/blob/main/rust/vegaflow-core/src/policy/ini_merge.rs) in Rust and through [`FileSystem`](https://github.com/partprogramming09/vegaflow-universal/blob/main/src/ports/file_system.hpp) in C++ ([`engine_presets.cpp`](https://github.com/partprogramming09/vegaflow-universal/blob/main/src/optimize/steam/engine_presets.cpp), [`apu_shadow_config.cpp`](https://github.com/partprogramming09/vegaflow-universal/blob/main/src/optimize/steam/apu_shadow_config.cpp)).
   - A single backup, `.vegaflow.bak` (restore accepts a legacy `.bak` if `.vegaflow.bak` does not exist). If the backup fails before editing, the operation stops and the original file stays intact.
   - When restoring, the backup is copied and checked **byte for byte** before `.vegaflow.bak` is deleted.
   - It keeps UTF-8, UTF-8 with BOM, UTF-16 LE/BE with BOM and the original line endings (CRLF, LF or mixed). It only changes its own block (`; [VegaFlowUMA_Start]`..`; [VegaFlowUMA_End]`) or the keys indicated, collapses repeated keys in Unity's `boot.config`, and fails without deleting text if a closing marker is missing. Shared cases are in [`tests/vectors/ini/`](https://github.com/partprogramming09/vegaflow-universal/tree/main/tests/vectors/ini), and Test 48.

8. **Change journal and recovery after abnormal shutdowns** (phase 2b, 2026-11-12):
   - Defined in the ports [`ChangeJournal` and `SystemUndoPort`](https://github.com/partprogramming09/vegaflow-universal/blob/main/src/ports/change_journal.hpp), implemented in [`windows/change_journal.*`](https://github.com/partprogramming09/vegaflow-universal/blob/main/src/windows/change_journal.cpp) and orchestrated in [`session/restore.*`](https://github.com/partprogramming09/vegaflow-universal/blob/main/src/session/restore.cpp).
   - It is stored at `<.exe folder>\config\change_journal.vfj` through atomic replacement (`FileSystem::Replace`; TSV format with strict escaping and a full backup of the last 200 events).
   - **Before** changing a value (registry, power plan, memory compression, per-game DXGI, game configuration file, or the priority/affinity of a process, checking its creation time with `GetProcessTimes` to avoid PID reuse), a `PENDING` entry is written with its original state; **afterwards** it becomes `COMMITTED`.
   - If at startup the previous shutdown was not clean, or changes remain pending, it offers to revert them and reports exactly how many were reverted (`"Se devolvieron X de Y"`, the program's Spanish message, meaning "X of Y were reverted") and the manual steps for any that failed.
   - **Safe mode:** after two abnormal shutdowns in a row (`effective_unclean_streak_ >= 2`, computed from `consecutive_unclean_exits`), VegaFlow starts without applying new settings and warns. `--once` also restores its temporary settings when it exits.
   - A corrupt journal warns without blocking startup, and lets you use `--restore-registry` on the direct backups. Before the first registry change, it offers once to create a Windows restore point (`SRSetRestorePointW` in `srclient.dll`). Tests: 49 (fake port) and 50 (real disk and registry in `HKCU` + `Engine.ini`).
   - Neither console question (restore point, revert after an unclean end) can block an unattended start: they are asked only in a visible console window, for at most 30 s, and no answer means no restore point and nothing reverted, with the offer left for the next attended start (2026-11-22; `session/startup_prompts.*`, `windows/console_prompt.*`, Test 136).

## 4. The window without administrator rights

**In short:** only the daemon runs as administrator. The window is an ordinary program of the same user, and it can reach the daemon only through a private pipe with a fixed list of 28 orders. A pipe is a named channel between two programs on one computer. For example, a program running with Low integrity, such as a browser's renderer, cannot even open the pipe. How to use it is in [Running without administrator rights](./running-without-admin.md).

**Reader:** people and agents

### What is protected and how

| Layer | What it does |
|---|---|
| Pipe name | `\\.\pipe\VegaFlow-ipc-<session number>`: one pipe per Windows session |
| Access list (DACL) | Owner: Administrators. SYSTEM has full control. The daemon's user gets only read and write of data (mask `0x0012019b`), not the right to create new pipe instances |
| Integrity label | Medium, with no-write-up and no-read-up. A Low-integrity process cannot open the pipe |
| Who the server accepts | Only a client of the daemon's own user, or SYSTEM; integrity Medium or higher; not an AppContainer; not a restricted token; same session. Another administrator account is refused |
| What the window checks | It accepts a daemon of its own user or of SYSTEM. If it cannot read the daemon's token, it checks that the pipe's owner is Administrators |
| Why the window has no sandbox | The window is a normal Medium-integrity program: no AppContainer and no restricted token. The server refuses those two kinds of client |
| Closed protocol | 28 typed orders. Settings and ids are enumerations with fixed ranges; the only exception is the Unreal internal resolution, which also accepts 0 (off), globally and for one game. No paths, no registry keys and no free text. Games go by AppID. Programs go by a bare `.exe` name of letters, digits, `.`, `_`, `-` and space, up to 64 bytes |
| Frame size | 16-byte header with a magic number, a version (1), the order and a request id. Requests have at most 4096 bytes of payload, answers at most 65536. Unknown versions and orders are refused |
| Refusals | 12 fixed reasons: bad magic, unknown version, unknown order, payload too large, truncated, trailing bytes, bad enumeration, value out of range, bad name, name too long, refused by the server, limit reached |
| Server limits | A 100 ms floor between the 15 write orders that have no cooldown; a cap of 256 excluded games; the limits on exceptions and manual games are the server's own rules |
| Window limits | Writes of the same kind are spaced by 110 ms; a limit-reached answer is retried once, and while that retry is held, the queue of orders waits behind it |

The 28 orders, by group: reads (6, state snapshots), system (6, for example purge memory, undo one change, give everything back), configuration and programs (6, one of them sets the Unreal internal resolution of a single game and is accepted only for the `.exe` the daemon detects at that moment, at most 64 games, otherwise refused), games by AppID (6), and life cycle (4, for example shutdown with revert).

### The `VegaFlow` task and the start of the daemon

The installer always registers the scheduled task `VegaFlow`: it runs for the group Users with RunLevel Highest and has no trigger, except the logon one that `-Autostart` adds. The window starts the daemon by running that task, so there is no UAC prompt. Two things keep this from becoming a way up:

- **The task's descriptor.** Administrators and SYSTEM have full control; interactive users can only read and run it. They cannot change its action, so the task can only start the installed `vegaflow_daemon.exe --daemon`.
- **The window checks the path.** Before it runs the task, the window checks that the task's action points to the daemon's `.exe` in the protected installation folder; if it does not, it does not run it.

The setting that survives a restart lives in `config.json` inside the installation folder, where only administrators can write. This includes `apu_gpu_priority_at_start`, the APU mode the person last chose. So a process without elevated rights cannot decide what the daemon applies when it starts; it can only ask for a change through the pipe, and the daemon saves it.

### Residual risks (known, accepted)

These are decided by design review on 2026-11-29: the same user is trusted. None of them gives a process with fewer rights administrator rights, but none has been tested as an attack yet.

- A process of the same user can turn the daemon off with "give everything back". It can also resolve the pending journal, answer the restore-point offer, reset the configuration to factory values, and shut down the daemon without reverting.
- A process of the same user can hold the pipe's only slot, so the window cannot connect for a while. The time was not measured.
- The change journal (`change_journal.vfj`) has no size limit, so a long history makes the file grow.
- The residuals of section 3.1 still apply, including the `libraryfolders.vdf` one, which predates this design.

### Checks

Unit tests cover the pipe policy, the encoder and decoder of the protocol, and the refusal cases. The end-to-end job `scripts/remote/ipc_e2e.sh` checks, on a real Windows session, an elevated daemon with an unelevated window, the refusals, an impostor on the pipe, and the clean-up. Results: pending evidence (see the evidence table in the guide). Not yet done: an attack test by an independent tool against the pipe.
