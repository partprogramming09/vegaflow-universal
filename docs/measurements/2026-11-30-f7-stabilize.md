# F7: package test, junctions in the installer and launchers (2026-11-30)

Test bench: laptop with Ryzen 5 4600H, Windows 11, session 1; test binary of `main` plus these changes. Complements [`2026-11-30-f6-ipc.md`](2026-11-30-f6-ipc.md).

## 1. Package test: 65 of 65 (before 62 of 63)

| Step | Command | Result |
|---|---|---|
| First attempt | `scripts/remote/vfdev package-test` | `62 PASSED, 1 FAILED` (`--elevate --observe ya elevado sí observa`) |
| Cause | the failure message now lists the live processes | a `--gui-local` window that I had left open held the daemon's mutex; the second start exited with "already running". It was not the product's fault |
| Fix | `kill-gui`, `gui-mem`, `gui-tray` and `gui` recognise `--gui-local` | `63 PASSED, 0 FAILED` |
| New test 2b (junction inside) and 2c (the folder itself is a junction) | see below | both red before the fix; `67 PASSED, 0 FAILED` after |

## 2. Finding: `icacls /T` follows junctions and `/C` hides failures (measured)

Folder with `a.txt`, a junction `j` pointing to another folder with `secret.txt`, and a broken junction `jg`:

| Command | What happened |
|---|---|
| `icacls <dir> /setowner … /T /C` | processed `j\secret.txt` (outside the folder) and `error al procesar 2 archivos`, but **exit code 0** |
| the same with `/L` | still processes `j\secret.txt`: `/L` does not avoid junctions |
| the same without `/C` | same result, but **exit code 3**: the failure is seen |

Realistic path: an installation folder outside Program Files (`-AllowOutsideProgramFiles`) that another account left with a fake `install.json` and a junction; the elevated installer reset the permissions of the target. The installer should not have to give permissions to anything outside its own folder.
Test 2b (`tests/package/package_tests.ps1`): before the fix, the installation exited with code 0 and the `SDDL` of the target file changed; after it, the installation is rejected ("contains a link", translated) and the `SDDL` stays the same.
Second case (test 2c, reviewer finding reproduced): if the installation folder itself was a junction to another one with `install.json`, the installer copied the daemon to the link's target (`exit code 0`); now it is rejected.
Fix: `scripts/package/install.ps1` and `scripts/setup_tasks.ps1` walk the folder without following links and reject any; `/C` taken out of the `/setowner` and `/reset` calls so that the `$LASTEXITCODE` check works. `setup_tasks.ps1` was only checked to parse (it touches the test machine's tasks and was not run). `Riesgo: 2 y 5`, own commit, independent reviewer (Antigravity, 2 findings: the one at the root was reproduced and fixed).

**Race condition closed (2026-12-01, `2747c2b`):** `scripts/package/protect_tree.ps1` (`Protect-VegaTree`) walks the tree with open handles without following links (`FILE_FLAG_OPEN_REPARSE_POINT`, read/write-only sharing, final path equal to the expected one, no hardlinks) and sets owner and DACL through the handle, instead of `icacls /T` by path; `install.ps1` runs it after verifying its hash. Package test on the laptop: 73 of 73 (tests 2d: a junction inside throws an error and its target does not change; clean tree with Administrators as owner, protected root and inherited children). Independent review (Antigravity neon-low): 3 findings; the one about the `SetKernelObjectSecurity` flags was refuted by the test itself (the root is protected and the children are not). **Declared limits:** an installation path longer than 260 characters or a UNC path makes the installer fail with an error, without touching anything; a handle that another account opened before the permission change keeps its access; `setup_tasks.ps1` does not verify the hash of the helper (it trusts the repository, as with the other scripts it copies).

## 3. Suspicion ruled out: C++ exceptions in Rust callbacks

The 10 callbacks that Rust invokes (`config.cpp`, `profile_reasons.cpp`, `engine_presets.cpp`, `apu_shadow_config.cpp`, `steam_paths.cpp`, `game_launchers.cpp`) are `noexcept` with `try/catch`: nine via `RunCallbackGuarded` and one directly. There is a unit test with `bad_alloc` (`ffi_callback_guard_unit_tests.cpp`). Not reproduced.

## 4. F5.3 (Epic) and F5.4 (GOG) with fabricated data in the real format

There is no Epic or GOG game on the laptop (the Epic launcher is installed, without manifests). Fabricated: two `.item` files in `ProgramData\Epic\EpicGamesLauncher\Data\Manifests` (one normal and one whose executable is `EasyAntiCheat_Launcher.exe`), a key `HKLM\SOFTWARE\WOW6432Node\GOG.com\Games\9999990001`, and folders with a copy of `notepad.exe` as the game. The real daemon was asked with `--dry-run --dxvk-remove <folder>` (it goes through `SandboxGuard`):

| Folder | No data | With data |
|---|---|---|
| Epic game | rejected (exit 1) | **accepted** (exit 0) |
| GOG game | rejected | **accepted** |
| Epic game with anti-cheat | rejected | **rejected** |
| folder outside everything | rejected | rejected |

Everything was deleted (manifests, key, folders and the empty `Manifests` folder the script created). **Not measured:** a real game installed by Epic or GOG (it requires an account; a physical block), and the real writing of DXVK into it.

## Limits of F7

- F5.1 with child processes of another name (ABBA with Slack or Teams) and F5.2 with `llama-bench`: they remain unmeasured (those applications and a local model are not on the laptop; installing them is not justified by one figure).
- The CI job `package-test` (located in `.github/workflows/ci.yml`) is validated as YAML and its test runs on the laptop, but **it has not been run on GitHub**: that requires a push, which is not authorised.
