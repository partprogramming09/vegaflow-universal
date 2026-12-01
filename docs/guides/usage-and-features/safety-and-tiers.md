# Anti-cheat, file sandbox and hardware tiers

**Reader:** people. Reviewed 2026-12-01.

**In short:** If a game has kernel-level anti-cheat, VegaFlow changes nothing in its folder and applies only system-wide tweaks, and it blocks every write outside its allowed paths.

### 2.4. Anti-cheat sentinel

VegaFlow recognizes kernel-level anti-cheat (HoYoverse Protect, Riot Vanguard, EasyAntiCheat, BattlEye, AntiCheatExpert and others) by the signatures of their files and services. For a protected game it injects no DLL, edits no file in the game's folder and applies only system-wide tweaks. The full signature list is in [Security](../security.md).

### 2.6. SandboxGuard (file isolation)

Every write, copy or delete goes through `SandboxGuard`: it resolves the real path, allows only a short list of folders, denies system folders and any anti-cheat folder, and logs every refusal. Rules and limits: [Security, section 3.1](../security.md).

### 2.11. Hardware tiers and the runtime memory guard

| Tier | Guard | Machine it targets |
|---|---|---|
| 1 Entry UMA | Survival | ≤ 9 GB of RAM or ≤ 4 physical cores |
| 2 Mid Vega UMA | Sweet-Spot | Vega/GCN 5 with 12–20 GB, or Zen 2/3 with 6–8 cores |
| 3 Advanced UMA | Do-No-Harm | RDNA 2/3/3.5 APUs, Intel Xe/Arc UMA, or ≥ 22 GB |
| 4 Discrete / Custom | Pass-Through | Any GPU that is not integrated |

A runtime guard samples the DXGI video-memory budget; at 85% use, or under 1536 MB of free RAM, it trims background working sets without noticeable pauses. Limits per tier and the guard's details: [APU tiers and guards](../hardware-and-tiers/tiers-and-guards.md).
