---
name: vegaflow-methodology
description: Use when developing, modifying, debugging, or reviewing architecture, optimizations, kernel tweaks, or APU/hardware policies in VegaFlow Universal. Covers AMD APU microarchitecture, UMA memory constraints, zero-overhead daemon invariants (<15MB RAM, 0% CPU idle), native Windows NT APIs, strict Anti-Cheat safety, reversible operations, and empirical test validation.
---

# Methodology and Engineering Guide: VegaFlow Universal

This skill is the reference technical and methodological guide for AI agents and software engineers who develop, debug or extend **VegaFlow Universal**. It defines the systems engineering principles, the APU/UMA hardware architecture, the anti-cheat safety standards and the project's empirical validation protocols.

---

## 1. Development Philosophy and Engineering Principles

VegaFlow Universal is governed by four unbreakable pillars:

1. **Technical and Mathematical Rigor**: No optimization is a "magic trick" or a blind copy from forums. Each tweak is grounded in official Microsoft Windows Internals specifications (Windows NT Architecture), AMD SMU/WDDM directives and official DirectX 11/12 and Vulkan standards.
2. **Zero Overhead at Rest**:
   - Private memory consumption (`Private Working Set`): **< 15.0 MB** at all times.
   - CPU use at rest: **0.0%**. Strictly forbidden: any active polling loop (*busy-wait*, aggressive CPU *polling* or *sleep* in a loop). Use exclusively `CreateWaitableTimerExW` with a high-resolution timer (`CREATE_WAITABLE_TIMER_HIGH_RESOLUTION`) signaled by NT events.
3. **Full Reversibility and Zero Damage**:
   - Every change to the Windows Registry or to game engine configuration files (e.g. `Engine.ini`) must create an automatic backup (`.vegaflow.bak` or `.bak`).
   - Each optimization has a mirror restore function (`Restore...()`) that restores the original values without leaving residue.
4. **Absolute Safety Against Anti-Cheat**:
   - **Inviolable rule**: Never inject DLLs, hooks, or modify files in game directories protected by kernel- or user-level Anti-Cheat systems (Easy Anti-Cheat, BattlEye, HoYoKProtect, Vanguard, ACE, mhypbase, etc.).
   - Every interaction with protected processes is done through non-invasive OS-level APIs (DXGI Flip Model in the registry, cooperative assignment of `CPU Sets`, NT timer resolution and the NT I/O hierarchy).

---

## 2. APU Hardware Microarchitecture and UMA Constraints

### 2.1. The UMA (Unified Memory Architecture) Bus Bottleneck
Unlike discrete GPUs with a dedicated 256-bit bus and 300–1000 GB/s (GDDR6), APUs (such as the AMD Ryzen 5 4600H with Radeon Vega 6) share system RAM through a 128-bit dual-channel DDR4/DDR5 bus (~38–42 GB/s on DDR4-3200).
- **Contention problem**: The CPU and the iGPU continuously compete for the same bandwidth. If background processes perform massive reads or Windows enables memory compression (*MemCompression*), the GPU fill rate collapses, causing 1% Low drops and *frametime stutter*.
- **VegaFlow directive**:
  - Isolate secondary processes on exclusive cores (`background_cpu_set_ids`).
  - Apply `ProcessPowerThrottling` (`EcoQoS`) to background processes.
  - Time standby-list purges only when disk I/O activity is low (< 15 MB/s) to avoid *disk paging spikes*.

### 2.2. False 512 MB VRAM Limit and Texture Streaming
For compatibility with legacy systems, the video driver reports 512 MB of dedicated VRAM in `DXGI_ADAPTER_DESC::DedicatedVideoMemory`. Engines such as Unreal Engine 4/5 cap the texture pool (`r.Streaming.PoolSize`) at 512 MB, producing severe *texture pop-in*.
- **VegaFlow solution**: Dynamically sync the texture pool with the real shared memory via `ApuOptimizationPolicy::safe_vram_pool_mb` (typically 4096 MB on 16 GB systems), overriding the limit with `r.Streaming.LimitPoolSizeToVRAM=0`.

### 2.3. Lack of GPL (`VK_EXT_graphics_pipeline_library`) in AMD Vega (GCN 5.0)
AMD Adrenalin drivers for the Vega architecture do not implement native GPL in Vulkan, causing freezes when shaders are compiled in real time.
- **VegaFlow solution**: Integrate the `DXVK-GPLAsync` layer, configuring 6 dedicated asynchronous compilation threads in the background (`dxvk.numCompilerThreads = 6`), eliminating compilation stalls without compromising smoothness.

### 2.4. `AsyncCompute` Not Viable on Small iGPUs ($\le$ 8 CUs)
On integrated processors with 6 to 8 Compute Units (e.g. Vega 6 with 384 Stream Processors), async compute overloads the hardware schedulers and introduces context-switch latency.
- **Directive**: Explicitly disable `AsyncCompute` on Tier 1 and Tier 2 (`r.RDG.AsyncCompute=0`, `D3D12.AsyncCompute=0`).
- **"Do-No-Harm" exception**: On modern RDNA2/3/3.5 APUs (Tier 3, e.g. Radeon 680M/780M with 12 CUs), **preserve** async compute as active (`D3D12.AsyncCompute=1`).

### 2.5. Smart Uncapped Boost (100% CPU + 100% GPU)
To avoid mutual thermal throttling of 35W–45W between CPU and GPU in laptops without artificially capping the frequency:
- **Do not limit MHz**: `policy.cpu_stapm_cap_mhz = 0;` (100% CPU up to 4.0 GHz).
- **Efficient SMU curve**: Set the boost mode to `Efficient Aggressive` (`PERFBOOSTMODE = 4`).
- **SMU energy preference**: Set `PERFEPP = 25` via `GUID_PROCESSOR_ENERGY_PERF_PREFERENCE` (`36687f9e-e3a5-4dbf-b1dc-15eb381c6863`), giving instant response on game threads.
- **PCIe ASPM disabled**: `GUID_PCIEXPRESS_ASPM = 0` to remove the wake-up latency on the Infinity Fabric bus.
- **Real thermal headroom**: The margin comes from reducing the power of background cores with EcoQoS and CPU Set containment, not from limiting the game's clock.

---

## 3. Topological Core Partitioning and L3 Islands (`HardwareProfiler::PartitionCpuSetsFromTopology`)

Core affinity must be intelligent and aware of the L3 cache topology and the core architecture:

```
[AMD Ryzen 5 4600H: 2x CCX Simétricos de 3C/6T (8 MB L3 por CCX)]
+-----------------------------------+   +-----------------------------------+
|         CCX 0 (Isla L3 #0)        |   |         CCX 1 (Isla L3 #1)        |
|  Core 0 (DPC/ISR) | Core 1 | Core 2 |   |  Core 3 | Core 4 | Core 5 (Fondo)   |
|  [256, 257]       | [258..261]     |   |  [262..265]    | [266, 267]       |
+-----------------------------------+   +-----------------------------------+
       ^                                                         ^
       |                                                         |
  Escudo DPC/ISR                                       Aislamiento de Fondo
  (Excluido del juego)                                (Navegadores, Discord, etc.)
```

1. **DPC and Interrupt Shield (Core 0)**:
   - If the processor has $\ge$ 4 physical cores, `Core 0` is excluded from `game_optimal_cpu_set_ids` to protect the game from the latency caused by hardware interrupts (DPC/ISR), network controllers and the storage subsystem.
2. **Hybrid Topology (P-Cores vs E-Cores)**:
   - Cores with `efficiency_class == max_eff` are assigned to the game.
   - Cores of lower efficiency are assigned to `background_cpu_set_ids`.
3. **Asymmetric L3 Islands (Zen 4 + Zen 4c / Zen 5 + Zen 5c)**:
   - If the secondary island has $\le$ 33% of the total cores, it is fully isolated for background tasks.
4. **Symmetric L3 Islands (Multi-CCX, e.g. Ryzen 5 4600H)**:
   - The main CCX is preserved intact for the game.
   - The last physical core of the secondary CCX (Core 5) is taken for background tasks, assigning 8 threads to the game with minimal inter-CCX latency.

---

## 4. Universal 4-Level Classification Engine (`ApuTier`)

Never assume fixed parameters. Every optimization decision must query `ApuOptimizationPolicy`:

| APU Level | Safety Profile | Safe VRAM Pool | DXVK Threads | Tessellation | AsyncCompute | STAPM Cap MHz |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **Tier 1: Entry UMA** | Survival Guard | 1536–2048 MB | 3 threads | 8x | Disabled | 0 (Uncapped Smart Boost) |
| **Tier 2: Mid Vega UMA** | Sweet-Spot Guard | 4096 MB | 6 threads | 16x | Disabled | 0 (Uncapped Smart Boost) |
| **Tier 3: Advanced UMA** | Do-No-Harm Guard | 6144–8192 MB | 6–8 threads | 32x | **Enabled** | 0 (No limits) |
| **Tier 4: Discrete / Custom** | Pass-Through Guard | Driver Default | 8 threads | Native | Native | 0 (No limits) |

### Runtime DXGI Pressure Guard (`MemoryManager::EvaluateUmaPressureGuard`):
Monitors the local video memory budget in real time via `IDXGIAdapter3::QueryVideoMemoryInfo`. If:
- `dxgi_budget_utilization >= 0.85` (85%), or
- `free_and_zero_bytes < 1536 MB`,

it activates the **Preventive Guard**: it immediately trims the working set of background applications and purges the standby list to prevent paging freezes or OOM crashes.

---

## 5. `SandboxGuard` Security Subsystem

Every path or file manipulation must go through `SandboxGuard`:

1. **Canonical Resolution**: Relative or unvalidated paths are forbidden. Use `SandboxGuard::CanonicalizePath()` to unwind symbolic links (*symlinks*), *junctions* and `..` sequences.
2. **System Blacklist**: Flatly deny any access to:
   - Disk roots (`C:\`, `D:\`).
   - Windows directories (`C:\Windows`, `System32`, `SysWOW64`).
   - ProgramData or the Windows boot directories.
3. **Anti-Cheat Shield**: If `SandboxGuard::IsGameAntiCheatProtected(path)` returns true, **all write or DLL deployment operations are vetoed**. Only the non-invasive path is allowed.

---

## 6. Recommended Native Windows NT APIs

When interacting with the operating system, always prefer native APIs over external utilities:

- **High-precision timer (0.5 ms)**:
  `NtSetTimerResolution(5000, TRUE, &current_res)` (via `ntdll.dll`).
- **Cooperative CPU Set assignment**:
  `SetProcessDefaultCpuSets(hProcess, cpu_set_ids.data(), count)`.
- **Efficient throttling (EcoQoS)**:
  `SetProcessInformation(hProcess, ProcessPowerThrottling, &power_throttling, sizeof(power_throttling))`.
- **VRAM budget telemetry**:
  `IDXGIAdapter3::QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &mem_info)`.
- **Windows power schemes**:
  `PowerWriteACValueIndex` / `PowerWriteDCValueIndex` with `powrprof.dll`.

---

## 7. Change Workflow and Validation (TDD & Verification)

Every change to VegaFlow Universal must meet the following strict protocol:

### 1. Build
VegaFlow uses MinGW-w64 (`g++` 16.x) in a Windows environment. Since the compiler lives in the user profile, always build by running:
```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\build\build.ps1
```

### 2. Unit Test Suite Execution
The project contains 57 C++ tests (`build.ps1 -RunTests`) and 252 Rust tests (`cargo test` in `rust/vegaflow-core`, count as of 2026-11-15) that validate all mathematical and safety invariants:
```powershell
powershell -ExecutionPolicy Bypass -File .\scripts\build\build.ps1 -RunTests
```
**Non-negotiable acceptance criterion**: The final result must be exactly:
`TEST RESULTS: 30 PASSED, 0 FAILED`.
Any test failure invalidates the task immediately.

### 3. Live State Verification
Check that the daemon and the telemetry report synchronize correctly:
```powershell
.\build\vegaflow_daemon.exe --status
```
Verify that the privileges sections, CPU topology, APU tier, RAM/VRAM telemetry and private memory footprint (< 15 MB) show optimal and consistent values.

---

## 8. Summary of Commandments for External Agents

- **NEVER** break compatibility with the reference hardware (Ryzen 5 4600H + Vega 6).
- **NEVER** hardcode memory (4096 MB) or frequency (3.4 GHz) constants; always use `ApuOptimizationPolicy`.
- **NEVER** introduce active polling threads or heavy loops into the daemon.
- **NEVER** touch Anti-Cheat-protected game folders.
- **ALWAYS** validate your changes by running the full suite of 57 C++ tests (`build.ps1 -RunTests`).
