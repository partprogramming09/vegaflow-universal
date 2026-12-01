# VegaFlow features and how to use the daemon

**Reader:** people. Reviewed 2026-12-01.

**In short:** VegaFlow makes games run more smoothly on AMD APUs by changing some Windows, driver and game settings, and it leaves anti-cheat games alone.

## 2. VegaFlow's main modules

![Detection feeds the Rust core, which decides; the C++ layer then acts through four modules, every disk and process write passes SandboxGuard, and the GUI and command line sit on top.](../img/main-modules.png)

The features are split across four pages. The section numbers (2.1 to 2.11 and 5) are kept, so a reference to a section still matches.

## What each page covers

| Page | Sections | What it covers |
|---|---|---|
| [Windows and driver tweaks](./tweaks.md) | 2.1, 2.2, 2.3, 2.5, 2.9, 2.10 | The Windows, GPU driver and game-engine settings that VegaFlow can change, and how each one is applied |
| [Anti-cheat, file sandbox and hardware tiers](./safety-and-tiers.md) | 2.4, 2.6, 2.11 | How it detects anti-cheat, the rules for files, and the four hardware tiers |
| [System information and the window](./system-info-and-gui.md) | 2.7, 2.8 | The hardware report and its JSON export, and the screens of the window |
| [Daemon and command line](./daemon-and-cli.md) | 5 | The console commands, with examples |
