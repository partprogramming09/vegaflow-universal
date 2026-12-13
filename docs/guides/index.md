# VegaFlow Universal documentation

**Reader:** people and agents. Reviewed 2026-12-01.

**In short:** VegaFlow is a Windows program that keeps background apps out of a game's way on laptops where the processor and the graphics share memory; each page below answers one question.

Start here. Each page answers one question: find yours.

## Where the project stands

![Detection feeds the Rust core, which decides; the C++ layer then acts through four modules, every disk and process write passes SandboxGuard, and the GUI and command line sit on top.](./img/main-modules.png)

| Status | What | Proof |
|---|---|---|
| What it is | A Windows daemon (C++20 with a Rust core) that isolates background processes and applies per-tier profiles on AMD APUs; it never touches games with anti-cheat | [Vision](./vision-and-principles.md), [Verification status](../measurements/verification-status.md) |
| Measured | Octopath Traveler II with the UMA preset: 30.29 → 42.89 FPS (+41.6%, interleaved); the gain comes from the 18 visual cuts | [2026-11-22](../measurements/2026-11-22-octopath-f2-4.md), [Verification status](../measurements/verification-status.md) |
| Measured | Background isolation under a heavy load: `drawstress` 51.0 → 109.3 FPS (D3D11) and 39.5 → 90.0 (D3D12) | [2026-11 A/B daemon](../measurements/2026-11-ab-daemon.md), [Verification status](../measurements/verification-status.md) |
| Measured | Event loop: about 20× less CPU at rest (2.0% → 0.1% of one core) | [2026-11-21](../measurements/2026-11-21-event-loop.md), [Verification status](../measurements/verification-status.md) |
| Measured | Daemon at rest: 2.0 MB private memory, 10.2 MB working set (limit 15 MB) | [Verification status](../measurements/verification-status.md) (2026-11-15 run) |
| Measured, worse or no gain | DXVK-GPLAsync: −16% average FPS, −19% 1% Low (no longer installed); MPO off, the standby purge and the forced AMD shader cache: no gain measured (the shader cache result is inconclusive) | [2026-12-06 DXVK](../measurements/2026-12-06-dxvk.md), [2026-12-13 shader cache](../measurements/2026-12-13-shader-cache.md), [Verification status](../measurements/verification-status.md) |
| Not measured | DirectFlip, FSR, the power figures, a real Epic/GOG game, the eGPU path (fakes only), F6 window latency | [Verification status](../measurements/verification-status.md) |
| Known defect | A hang on the first unattended daemon start (found, not fixed) | [Verification status](../measurements/verification-status.md) |

## What do you want to do?

| I want to... | Read |
| --- | --- |
| Understand what VegaFlow is and why it exists | [Vision and principles](./vision-and-principles.md) |
| Build and run the tests | [Build and test](./build-and-test.md) |
| Install or uninstall VegaFlow, or check the zip | [Install and uninstall](./install-and-uninstall.md) |
| Use the daemon or learn what each feature does | [Features](./usage-and-features/index.md) |
| Use the window without administrator rights, or know why there are two programs | [Running without administrator rights](./running-without-admin.md) |
| Change a GPU, memory or power optimization | [Hardware and tiers](./hardware-and-tiers/index.md), and before touching it, what was measured in [Verification status](../measurements/verification-status.md) |
| Touch the Rust core or the C++ ↔ Rust boundary | [Rust and C++ core](./rust-cpp-core.md) |
| Touch anti-cheat handling or file isolation | [Security](./security.md) |
| Know what each module does or where a file lives | [Modules](./modules/index.md) |
| Support other hardware (Intel, AMD multi-CCD, dGPU, eGPU) | [Universal pattern](./universal-pattern.md), section 3.5 |
| Follow one module from start to end (`app/`, `session/`, `optimize/`, `windows/`, `ui/`) | [app](./how-it-works-app.md), [session](./how-it-works-session.md), [optimize](./how-it-works-optimize.md), [windows](./how-it-works-windows.md), [ui](./how-it-works-ui.md) |
| Change or redesign the GUI | [How ui/ works](./how-it-works-ui.md) (how a screen is split between `ui/` and `session/`, and the list of screens) |
| See figures and how they were measured | [Measurements](../measurements/verification-status.md) |
| Use the measurement scripts or the remote jobs | [`scripts/README.md`](https://github.com/partprogramming09/vegaflow-universal/blob/main/scripts/README.md) |

## Pages by folder

Each page says on its second line who it is for (`**Reader:**`).

**`guides/`: how it works and how to do things.** Vision and principles, universal pattern, hardware and tiers, Rust and C++ core, security, modules, features, build and test, install and uninstall. Each diagram is an `.html` (the source you edit) with its exported `.png` next to it in `guides/img/`.

**`measurements/`: what was measured.** Dated reports that are never rewritten, plus `verification-status.md`, the living list of what is measured and what is not.

**`adr/`: decisions.** [ADR 0001](../adr/0001-nucleo-que-decide-y-puertos.md): Rust decides, C++ acts through ports (accepted 2026-11-14).

## Rules

1. A measurement carries its date and is never rewritten; if the method changes, it goes in a new file.
2. Each figure lives in one place and the others link to it.
3. A new page is created only when no existing page answers its question.

Outside git: `docs/plans/`, `docs/research/` and `.claude/`.
