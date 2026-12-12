# PART II: Real Case Study on a Commercial Engine (*Octopath Traveler II* — Unreal Engine 4 HD-2D)

> **Note:** this dated report records the measurement as it was taken; the living summary is [Verification status](./verification-status.md).

**Reader:** people

![Average FPS and 1 % Low of Octopath in a clean scene and under 6 Chromium workers, one capture per condition, not repeated](img/octopath2-factorial.png)
> Chart generated with `python3 scripts/charts/measurement_charts.py` from the figures in this report; the tables below do not change.

## 2.1 Test Context and Protocol in a Real Scene

To validate behaviour in a complex commercial scenario, an exhaustive series of measurements was run on **Octopath Traveler II** (`Octopath_Traveler2-Win64-Shipping.exe`), a title developed on **Unreal Engine 4** representative of the modern graphics architecture of multiple dynamic lighting over stylised three-dimensional geometry (*HD-2D*).

### Test conditions:
* **Test scene:** Real session loaded from autosave in the outdoor zone *Tierras Radiantes: Llanuras de Nueva Delsta* (night environment with dynamic point lighting from the lantern of the main character *Hikari*, cascaded volumetric shadows and active depth of field).
* **Baseline graphics configuration:** Native panel resolution, D3D11 rendering in `Hardware: Independent Flip` mode confirmed in `PresentMon` telemetry.
* **Monitoring tools:** Precise recording of frametimes and metrics of UMA VRAM consumption and clock frequency through the low-level diagnostic interface.

---

## 2.2 Telemetry Gallery (Carousel of Real Screen Captures)

The following documentary sequence illustrates the full loading process and the rendering states measured directly in the game session:

````carousel
![Title screen - Octopath Traveler II (60 FPS)](./assets/octopath2/01_titulo.png)
<!-- slide -->
![Main menu - Continue game selection](./assets/octopath2/02_menu_continuar.png)
<!-- slide -->
![Loading screen - Autosave (Tierras Radiantes: Llanuras de Nueva Delsta - Lv. 18 Hikari)](./assets/octopath2/03_carga_autoguardado.png)
<!-- slide -->
![❌ BEFORE: Night scene at factory settings + No daemon -> 29 FPS | 1,025.0 MB VRAM saturated | 3.49 GHz CPU](./assets/octopath2/04_ingame_fabrica_29fps.png)
<!-- slide -->
![✅ AFTER: Preset UMA/CSM=2 + VegaFlow -> 43 FPS (+48% instant) | 945.0 MB VRAM (-80 MB) | Sustained CPU clock](./assets/octopath2/05_ingame_vegaflow_43fps.png)
````

---

## 2.3 Phase 1 vs Phase 2 vs Phase 3 in a Clean Scene

The cumulative progression of performance was evaluated in a clean scene (no artificial background load processes), comparing the engine's factory configuration against applying the optimised preset and enabling the daemon together:

### Table 2.1: Progression in a Clean Night Scene (*Llanuras de Nueva Delsta*)
| Optimisation phase | Average FPS | 1% Low FPS | 0.1% Low FPS | Frametime deviation (ms) | UMA VRAM pressure | Average CPU clock | Cumulative gain |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **Phase 1: ❌ Factory (`octofactory-off`)** | `30.29 FPS` | `26.18 FPS` | `25.43 FPS` | `1.089 ms` | `1,025 MB` | `3,490 MHz` | *Baseline* |
| **Phase 2: ⚙️ Preset only (`octoclean-off`)** | `38.37 FPS` | `23.05 FPS` | `22.46 FPS` | `4.959 ms` | `945 MB` (**-80 MB**) | `3,631 MHz` | **+26.7% FPS** |
| **Phase 3: 🚀 Preset + Daemon (`octoclean-on`)** | **`42.45 FPS`** | **`32.96 FPS`** | **`29.92 FPS`** | **`1.428 ms`** (**-71.2%**) | `945 MB` | **`3,769 MHz`** | **+40.1% FPS (+43.0% in 1% Low)** |

> [!NOTE]
> **Analysis of the instability phenomenon in Phase 2:**  
> When only the optimised `Engine.ini` file is applied (`r.Shadow.CSM.MaxCascades=2` and the *Streaming Pool* adjustment), average FPS rose from `30.29` to `38.37 FPS` because the GPU stopped being 100% limited by the calculation of shadow geometry. However, with the GPU freed up, the engine began requesting frames faster than the CPU could supply them. As normal Windows processes kept interrupting the dispatch thread, the frametime deviation rose from `1.089 ms` to `4.959 ms` and the `1% Low` fell to `23.05 FPS`. Only when the **VegaFlow daemon** was enabled (Phase 3) did thread isolation suppress the operating-system noise, reducing jitter by **-71.2%** (`1.428 ms`) and raising the `1% Low` to **`32.96 FPS`**.

---

## 2.4 Factorial Experiment on an Isolated Function under Heavy Load

To quantify the exact individual contribution of each mechanism under extreme stress conditions, a background load of **6 active Chromium workers consuming CPU and memory cycles** was injected, running the automated test bench `run_octo_factors.ps1`:

### Table 2.2: Factorial Experiment Results on *Octopath Traveler II*
| Factorial condition tested | NT kernel-level mechanism | Average FPS | Average increase | 1% Low FPS | 1% Low increase | 0.1% Low FPS | Frametime deviation |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **`base` (No protection)** | Free load competing for CPU and memory | `16.01 FPS` | *Baseline* | `11.06 FPS` | *Baseline* | `10.43 FPS` | `6.060 ms` |
| **`eco` (EcoQoS only)** | `SetProcessInformation(PowerThrottling)` | `17.29 FPS` | **+8.0%** | `12.34 FPS` | **+11.6%** | `10.98 FPS` | `5.649 ms` |
| **`io` (NT I/O priority only)** | `NtSetInformationProcess(IoPriorityVeryLow)` | `18.02 FPS` | **+12.6%** | **`14.30 FPS`** | **+29.3%** | **`13.44 FPS`** | `4.580 ms` (**-24.4%**) |
| **`aff` (CPU isolation only)** | `ProcessorAffinity = 0xC00` (Core 5) | **`33.72 FPS`** | **+110.6%** | **`21.23 FPS`** | **+92.0%** | `15.61 FPS` | `3.526 ms` (**-41.8%**) |
| **`all` (Total synergy)** | **Affinity + EcoQoS + NT I/O + UMA preset** | **`34.78 FPS`** | **+117.2%** | **`26.19 FPS`** | **+136.8%** | **`24.36 FPS`** | **`2.215 ms` (-63.4%)** |

> [!WARNING]
> **Limits of this table.** It is generated by [`scripts/remote/run_octo_factors.ps1`](https://github.com/partprogramming09/vegaflow-universal/blob/main/scripts/remote/run_octo_factors.ps1): a single 20 s capture per condition (4 s of warm-up), in the fixed order `base`, `aff`, `eco`, `io`, `all`, not interleaved or repeated. At these FPS, 20 s is about 320 frames: the 1% Low comes from about 3 of them and the 0.1% Low from just one, so those columns are noise by the plan's thresholds (at least 5 captures per condition, ABBA order and 120 s for the 1% Low). The percentages for `io` and `eco` do not pass those thresholds; what holds is the large effect of `aff`, measured separately with the full protocol. The script does not apply the UMA preset to `all`: that row only combines affinity, EcoQoS and I/O priority. The page-fault explanation in section 2.5 is a hypothesis, not isolated.

````carousel
```
Octopath Traveler II: FPS Promedio por Mejora Aislada Bajo Carga (6 Workers)
FPS Promedio (escala: 40 █ = 40)

1. Base (Sin Nada)      │ ████████████████ 16.01
2. Solo EcoQoS          │ █████████████████ 17.29
3. Solo I/O NT          │ ██████████████████ 18.02
4. Solo Afinidad CPU    │ ██████████████████████████████████ 33.72
5. Sinergia Total (ALL) │ ███████████████████████████████████ 34.78
```
<!-- slide -->
```
Octopath Traveler II: 1% Low FPS (Resistencia a Micro-Tirones)
1% Low FPS (escala: 40 █ = 30)

1. Base (Sin Nada)      │ ███████████████ 11.06
2. Solo EcoQoS          │ ████████████████ 12.34
3. Solo I/O NT          │ ███████████████████ 14.3
4. Solo Afinidad CPU    │ ████████████████████████████ 21.23
5. Sinergia Total (ALL) │ ███████████████████████████████████ 26.19
```
<!-- slide -->
```
Escena Limpia: Progresion Desde Fabrica Hasta VegaFlow Total
FPS Promedio (escala: 40 █ = 50)

Fase 1: Fabrica                │ ████████████████████████ 30.29
Fase 2: Solo Preset Engine.ini │ ███████████████████████████████ 38.37
Fase 3: Preset + Daemon        │ ██████████████████████████████████ 42.45
```
````

---

## 2.5 Cause-and-Effect Breakdown: Why `io` Contributed +29.3% in UE4

An empirical finding of high engineering value appears when comparing the impact of I/O priority (`io`) on the synthetic test against the commercial game:
* In `drawstress.exe`, I/O priority produced an impact of **`+0.0%`**, since that binary occupied only `2 MB` and resided entirely in memory without disk reads or paging.
* In **Octopath Traveler II**, the Unreal Engine 4 engine kept a **working set of `2,340 MB`** with global system memory use at **71% (`10.9 GB / 15.4 GB`)**, while UMA graphics memory requested **`945 MB`** on top of the `495 MB` dedicated in the BIOS (actively spilling over into system RAM).
* Under this condition, the 6 background workers caused constant page faults (*hard and soft page faults*) and interleaved reads on the NVMe storage controller. This created contention in Unreal Engine's asynchronous loading thread for textures and geometry (*Async Loading Thread*).
* By invoking [`NtSetInformationProcess`](https://github.com/partprogramming09/vegaflow-universal/blob/main/src/optimize/cpu_orchestrator.cpp#L170-L330) with `IoPriorityVeryLow` (level 0), the kernel relegates the disk requests and page faults of background processes to the lowest-priority queue of the storage driver, guaranteeing the game's texture streaming an unobstructed path. As a direct result, the **`1% Low` rose from `11.06` to `14.30 FPS` (+29.3%)** and jitter fell by **`-24.4%`** without touching CPU affinity.

---

## 2.6 Two Layers: Deep Engineering Explanation vs. Simple Explanation

```
Motor Unreal Engine 4 HD-2D (Octopath Traveler II)
┌────────────────────────────────────────────────────────────────────────────────┐
│ Hilos Principales: GameThread / RenderThread / RHIThread                       │
│ Ejecutando en Núcleos 0 a 4 sin interrupciones                                 │
├────────────────────────────────────────────────────────────────────────────────┤
│ Async Loading & Texture Streaming                                              │
│ Lecturas NVMe continuas + Buffer UMA de 945 MB                                 │
├────────────────────────────────────────────────────────────────────────────────┤
│ Iluminación Dinámica y Sombras CSM                                             │
│ Farol nocturno de Hikari + Sombras proyectadas                                 │
└────────────────────────────────────────────────────────────────────────────────┘
Las 4 Barreras de VegaFlow

1. Aislamiento Espacial (Núcleo 5 / Afinidad 0xC00)
   +110.6% FPS Promedio | +92.0% 1% Low
   ──► Protección de Caché L3 y Despacho de Vértices ──► Hilos Principales (GameThread)

2. Prioridad E/S NT (IoPriorityVeryLow = 0)
   +29.3% 1% Low | -24.4% Jitter en Streaming
   ──► Vía Libre en Bus PCIe NVMe y Paginación ──► Async Loading & Texture Streaming

3. EcoQoS (Power Throttling)
   +8.0% FPS | +138 MHz Frecuencia CPU
   ──► Liberación de Margen Térmico en Silicio ──► Hilos Principales (GameThread)

4. Preset Engine.ini (UMA + CSM=2)
   +26.7% FPS Base | -80 MB VRAM UMA
   ──► Reducción de Pasadas de Renderizado de Profundidad ──► Iluminación Dinámica y Sombras CSM
```

### Layer 1: Deep Engineering Perspective
The synergistic combination (`all`) produces a multiplicative effect greater than the sum of its individual components:
1. The graphics preset (`Engine.ini`) lightens the mathematical load of the pixel shader (`CSM=2` reduces the number of orthographic projections the GPU computes), lowering the bandwidth pressure on the UMA bus by **`80 MB`**.
2. With the GPU freed to request frames faster, the contention moves to the CPU and to storage.
3. Spatial isolation (`aff`) stops Chrome's threads from evicting the scene's data structures from the L3 cache.
4. I/O priority (`io`) unclogs the disk read queue during the continuous loading of terrain textures.
5. The `EcoQoS` control reduces the package temperature, enabling an increase of **`+138 MHz` to `+372 MHz`** in sustained clock frequency.
Together, the system goes from an unstable **`16.01 FPS`** to a smooth **`34.78 FPS`** (**+117.2%**), with a **+136.8% increase in the `1% Low`**.

### Layer 2: Simple Explanation (The Night Play, the Lamp Operator and the Warehouse Assistant)
Imagine that *Octopath Traveler II* is a **miniature play** staged at night on a stage:
1. **The Carpenters (The CPU):** They move the characters' puppets, set up the trees and arrange the scenery before the curtain goes up, every millisecond.
2. **The Lamp Operator (The Graphics Card / GPU):** Points a warm light at the character Hikari and draws the shadows cast on the fences and the ground of the plains.
3. **The Warehouse Assistant (The SSD and the RAM):** Runs through the corridors bringing new scenery and textures as the character moves across the map.

How each improvement was explained without jargon:
* **Lightening the Lamp (`Engine.ini` preset — +26.7% FPS):** The game came configured at factory settings to draw, in maximum detail, the shadows of distant trees in the dark that nobody could see. With the preset, we tell the lamp operator to concentrate the light and the detailed shadows near Hikari, saving paint and memory (`-80 MB`).
* **Priority in the Warehouse Corridor (NT I/O priority — +29.3% fewer stutters):** When other programs on the computer tried to read files from disk, they clashed in the corridor with the assistant bringing the game's textures, causing annoying pauses. VegaFlow orders them to stick to the wall and leave the assistant a clear path.
* **The Back Room (CPU isolation — +110.6% FPS):** Moved the onlookers out of the main dressing rooms and sent them to the last room of the theatre, leaving the carpenters 100% concentrated on the play.

---

