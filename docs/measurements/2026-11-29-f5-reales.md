# F5 en el laptop: lo medido y lo no medido (2026-11-29)

> **Note:** this dated report is kept in Spanish, as it was recorded. The living summary in English is [Verification status](./verification-status.md).

**Lector:** personas y agentes. Parte de F5 (PR #39 fusionado, PR #38 pendiente).

![FPS medio y 1 % Low de Octopath con Chrome de fondo, sin F5.1 (25.46) contra con F5.1 (25.30): sin diferencia detectable](img/f5-reales.png)
> Gráfico generado con `python3 scripts/charts/measurement_charts.py` a partir de las cifras de este informe; las tablas de abajo no cambian.

**En corto:** F5.1 no empeora los FPS de Octopath con una carga de fondo real de Chrome (3 capturas por condición, diferencia de −0.16 FPS con intervalo [−0.54, +0.21]), pero esa prueba **no puede mostrar la ganancia** de F5.1: todos los procesos de Chrome ya tienen regla por nombre, así que no hay hijos desconocidos que heredar. F5.2 y F5.3-4 no se pudieron medir porque el laptop no tiene lo necesario (y no se instaló nada).

| Punto | Estado | Qué se midió |
|---|---|---|
| F5.1 ganancia (hijos que heredan la política) | **[NO MEDIDO]** | El laptop no tiene una carga pesada con hijos de nombre desconocido bajo un padre `Throttle` (ver abajo) |
| F5.1 sin regresión (build con F5.1 contra el anterior, Chrome de fondo) | **[MEDIDO]** | ABBA intercalado, 3 por condición, ver §1 |
| F5.1 mismo conjunto de procesos aislados (`--dry-run --once`) | **[MEDIDO]** | 26 PIDs en ambos builds, §1.3 |
| F5.2 `llama-bench` ABBA | **[NO MEDIDO]** | No hay `llama-bench` ni otro binario de IA local en el laptop, §2 |
| F5.3-4 Epic/GOG real | **[NO MEDIDO]** | No hay ningún juego de Epic ni de GOG instalado, §3 |

## 1. F5.1: árbol padre-hijo

### 1.1 Entrada → transformación → salida

- **Entrada:** Octopath Traveler II (Steam, escena cargada desde el autoguardado, `Independent Flip`) con una carga de fondo real: Chrome sin ventana (`--headless=new`) con la página `busy.html?n=6` (6 workers), 9 a 10 procesos `chrome.exe` vivos durante las capturas, más lo que ya corría en el laptop (Chrome del usuario, EA Desktop, Epic Launcher, SCSKiller).
- **Transformación:** el daemon se cambia entre capturas, el mismo juego abierto en el mismo trabajo, en orden ABBA: capturas 1..6 = A, B, B, A, A, B. **A** = `90d5731` (último commit antes del PR #39, sin F5.1 ni F5.2). **B** = `3f0a866` (fusión del PR #39: A + F5.1 + F5.2). Los dos compilados con `scripts/build/build-cross.sh`, configuración de fábrica (la carpeta de VegaFlow solo la escriben administradores). Cada captura: `bench` de 120 s con 5 s de calentamiento (`WarmupSeconds=5`), daemon arrancado con la tarea `VegaFlow-Start` en la sesión 1 (confirmado: `session=1`) y parado con `VegaFlow-Stop` (RestoreAll). El `session_reports.log` del daemon registró una sesión de Octopath por captura.
- **Salida:** CSV de cuadros y JSON de `bench.ps1`, analizados con `vfdev frames` y la gráfica del script `scripts/remote/plot_ab_dots.py`.
- **Desviación del encargo:** B es `3f0a866` y no el `HEAD` actual (`5f88d13`), porque `HEAD` añade además el servidor del pipe de F6 y el cambio de VRAM; así la única diferencia entre A y B es F5.1 + F5.2.

### 1.2 Resultados (cifras literales de los JSON)

| Captura | Build | Cuadros | FPS medio | 1% Low | 0.1% Low | Desv. frametime (ms) |
|---|---|---|---|---|---|---|
| 1 | A | 2930 | 25.49 | 18.74 | 16.31 | 2.888 |
| 2 | B | 2909 | 25.31 | 20.1 | 16.44 | 2.673 |
| 3 | B | 2877 | 25.03 | 19.41 | 17.88 | 3.123 |
| 4 | A | 2893 | 25.18 | 20.41 | 19.57 | 2.71 |
| 5 | A | 2925 | 25.46 | 20.91 | 19.85 | 2.594 |
| 6 | B | 2907 | 25.3 | 20.44 | 16.17 | 2.761 |

Todas con `Hardware: Independent Flip` y `clean: true`.

| Medida (FPS medio) | A (sin F5.1) | B (con F5.1) |
|---|---|---|
| Mediana | 25.46 | 25.30 |
| Rango | 25.18 – 25.49 | 25.03 – 25.31 |
| Media ± intervalo de confianza 95 % (t de Student, n=3) | 25.38 [24.95, 25.80] | 25.21 [24.82, 25.61] |
| Diferencia B − A | −0.16 FPS (−0.64 %), IC 95 % de la diferencia (Welch) [−0.54, +0.21] | |

Salida literal de `vfdev frames`:

```
FPS medio: A 25.46 [25.18-25.49]  B 25.30 [25.03-25.31]  cambio -0.66%  -> no cuenta (necesita 1%, rangos sin solape y 5 capturas por condicion; n=3 y 3)
1% Low agrupado: A 19.91  B 19.73  cambio -0.91%  IC95 [-6.2%, +5.5%]  -> no cuenta (necesita capturas de 120 s o mas, cambio sobre 3% y un intervalo que excluya 0)
```

Gráfica por script: [`assets/f5/f5-1-abba.svg`](./assets/f5/f5-1-abba.svg) (un punto por captura, raya en la mediana; generada con `python3 scripts/remote/plot_ab_dots.py`).

![F5.1 ABBA](./assets/f5/f5-1-abba.svg)

**Lectura:** no hay diferencia detectable entre A y B (ni mejora ni pérdida) y el veredicto del propio script es «no cuenta» por tener 3 capturas y no 5. Esto es una prueba de **no regresión**, no de ganancia.

### 1.3 Por qué esta carga no puede mostrar la ganancia de F5.1

F5.1 solo toca a un hijo **desconocido** (clase `UNKNOWN`, acción «no tocar») de un padre `Throttle`/`EcoOnly`. Los hijos de Chrome y Edge se llaman `chrome.exe` y `msedge.exe`: la regla por nombre (`process_class.rs`, clase Navegadores, `Throttle` por defecto) ya los frena en **ambos** builds, así que A y B toman la misma decisión por construcción. Lo comprobé con el daemon real: `--dry-run --once` de A y de B sobre el estado real del laptop (sin juego; Chrome del usuario abierto, EA Desktop, Epic, Steam) dan exactamente lo mismo: `Background Processes Found: 26 PIDs` y `2 core IDs` en los dos (la salida solo difiere en la memoria libre y el working set, que cambian entre ejecuciones).

Los demás árboles reales del laptop quedan fuera por diseño: `EpicWebHelper` y `EACefSubProcess` cuelgan de lanzadores de tienda (el corte de lanzadores no presta política), y `msedgewebview2.exe` cuelga de `SearchHost.exe` (proceso de Windows, corte). Para medir la ganancia de F5.1 hace falta una app `Throttle` con ayudantes de otro nombre (p. ej. un Slack/Discord/Teams con `calls_voice=throttle`, o un navegador con un ayudante pesado de otro nombre), que no está instalada.

### 1.4 Salvedades

- n=3 por condición: sensibilidad de unos ±0.5 FPS; no es el criterio de 5 capturas del plan de pruebas.
- Las 6 capturas dan ~25 FPS (no los ~30 de la fábrica de la escena limpia de Octopath): la carga de Chrome estaba encendida en todas.
- La carga de Chrome (tarea temporal `VF-F5-Load`) se cayó sola una vez durante un intento previo y al final de la captura 5 el estado marcó 0 procesos de carga; el controlador la reinició antes de la captura 6. No sé en qué momento de la captura 5 se cayó; su FPS (25.46) no se distingue de los demás, y se deja dentro.
- No se tomó una condición «daemon apagado» en este ABBA; la ganancia del aislamiento (+36 %) ya está medida en otros informes y no se compara aquí.
- Un calentamiento sin daemon (no cuenta) dio 26.58 FPS medios y 10.6 de 1% Low con desviación 14.529 ms, en `Legacy Flip`: el estado de la primera captura de un juego recién abierto es distinto, por eso se descarta.

## 2. F5.2: objetivo sin ventana con IA local: [NO MEDIDO]

No hay `llama-bench` ni binario equivalente en el laptop. Búsqueda: `llama-bench*`, `llama-cli*`, `llama-server*`, `ollama*`, `koboldcpp*` con `where /R` en `C:\Users`, `C:\Program Files`, `C:\Program Files (x86)`, `C:\ProgramData` y `C:\dev` (tope de 150 s por patrón, así que puede estar incompleta), y un barrido de profundidad 4 de `C:\` y `D:\`; sin resultados. Solo hay un Python (`C:\Users\<user>\.local\bin\python.exe`) sin ninguna biblioteca de IA. No se instaló nada. Para medirlo basta instalar un binario de `llama.cpp` (`llama-bench.exe`), añadirlo a `custom_game_exes` y repetir el ABBA con `vfdev run bench`.

## 3. F5.3-4: Epic y GOG: [NO MEDIDO]

- **Epic:** el lanzador está instalado (`C:\Program Files\Epic Games\Launcher`, `EpicGamesLauncher.exe` en ejecución) pero no hay ningún juego: `C:\ProgramData\Epic` no contiene ningún `.item` y `C:\Program Files (x86)\Epic Games` solo tiene `Epic Online Services`.
- **GOG:** no existe la clave `HKLM\SOFTWARE\WOW6432Node\GOG.com` ni GOG Galaxy.
- **Pendiente de medir:** que la pestaña Juegos del detector liste el juego, que SandboxGuard permita su carpeta y rechace una ajena.
- **Qué instalaría el usuario** (criterios, no un título verificado): gratis de forma permanente, **sin anti-cheat** (EAC, BattlEye: SandboxGuard los rechaza a propósito y la prueba fallaría por esa razón), pequeño y DirectX 11. Para GOG, el instalador sin conexión (offline) o el cliente Galaxy deben escribir la clave `GOG.com\Games`, que es la que lee F5.4; un candidato gratuito que recuerdo, sin verificar, es *Beneath a Steel Sky* (aventura clásica).

## 4. Estado en que queda el laptop

| Elemento | Antes | Después |
|---|---|---|
| `Engine.ini` de Octopath (SHA-256) | `678e18a4…b817b` | `678e18a4…b817b` (igual; también el `octo-close`: `restaurado`) |
| `GameUserSettings.ini` (SHA-256) | `3ba74d30…cff38` | `3ba74d30…cff38` (igual) |
| `vegaflow_daemon.exe` instalado (SHA-256) | `60B1B794…1081E` | `60B1B794…1081E` (restaurado) |
| `config\change_journal.vfj` | no existía | borrado (lo creó el daemon nuevo) |
| `vfdev run restore` / `state` | — | sin error; `state` muestra solo «solo informe», sin valores desviados |
| Procesos de prueba, tarea `VF-F5-Load`, PresentMon, Octopath | — | ninguno |
| Archivos `.vegaflow.bak` en la carpeta del juego o su configuración | — | ninguno |

Las copias de los ejecutables de prueba quedaron en `C:\dev\vf-f5` y los resultados `f5-*` en la carpeta de resultados de WinBridge.

## 5. Incidentes durante la medición

- El **primer intento** del ABBA se abortó: la carga de Chrome se cayó antes de la primera captura y, al cancelar un `bench`, quedó un `PresentMon` huérfano que hizo fallar el siguiente (`PresentMon no genero datos`). Se mató el huérfano, se comprobó con una captura corta y se repitió desde cero; los resultados de arriba son solo del segundo intento.
- El daemon instalado (compilado el 2026-11-15) **no tiene `--version`**: lanzado con ese argumento arrancó como daemon en la sesión 0 y se quedó ~25 minutos sin juego. Se paró con el evento `Global\VegaFlowStop` (cierre limpio) y se corrió `restore` y `state`. Hay que evitar `--version` con ese binario.
- El `ab_profile.ps1` instalado en el laptop es una versión anterior (no pasa `--daemon`), por lo que el trabajo `daemon-start` de `vfdev` no sirve con el paquete actual hasta un `vfdev deploy`; se usó la tarea `VegaFlow-Start` directamente.
