# Base nueva de Octopath Traveler II: ruido y ms de GPU (2026-12-04)

> **Note:** this dated report is kept in Spanish, as it was recorded. Use your browser's translator to read it in another language; the living summary in English is [Verification status](./verification-status.md).

**Lector:** quien use la base `scripts/remote/baselines/octopath_world_m.json` o mida I1 (resolución interna).

![Barras de FPS medio y 1 % Low por lanzamiento: el lanzamiento 1 en frío va 0,6 FPS más bajo](img/base-m.png)
> Gráfico generado con `python3 scripts/charts/measurement_charts.py` a partir de las cifras de este informe; las tablas de abajo no cambian.

## Qué se midió

Escena del autoguardado en el mundo, con D3D11 y el preset `full` (29 líneas en `[SystemSettings]` de `Engine.ini`). El daemon estaba apagado y SCSKiller activo (su `d3d11.dll` está en la carpeta del juego).

- Comando: `scripts/remote/vfdev octo`, con 5 bloques (5 lanzamientos del juego) y 2 capturas de 125 s por lanzamiento. Se descartan 5 s de calentamiento. Medido con PresentMon.
- Los 5 bloques escribieron y conservaron las 29 líneas (`lineas_escritas=29`, `lineas_tras_arranque=29`).
- Modo de presentación `Hardware: Legacy Flip` en las 10 capturas.
- `octo.ps1` devolvió el `Engine.ini` original: mismo SHA-256 antes y después.
- Windows 10.0.26300. Capturas entre las 12:50 y las 13:29.
- Entre un lanzamiento y el siguiente pasan unos 6,5 min (cerrar, abrir y cargar). No hay pausa de enfriamiento aparte.

## Resultados

Por captura:

| Captura | FPS medio | 1 % Low | 0,1 % Low | Desv. frametime (ms) |
|---|---|---|---|---|
| b01c1 | 42,42 | 38,18 | 34,05 | 0,718 |
| b01c2 | 42,39 | 38,46 | 37,06 | 0,687 |
| b02c1 | 43,01 | 38,92 | 34,25 | 0,733 |
| b02c2 | 43,03 | 39,51 | 38,48 | 0,680 |
| b03c1 | 43,11 | 39,34 | 35,62 | 0,682 |
| b03c2 | 43,08 | 39,88 | 38,99 | 0,635 |
| b04c1 | 43,05 | 39,35 | 35,82 | 0,672 |
| b04c2 | 43,04 | 39,75 | 38,76 | 0,635 |
| b05c1 | 43,11 | 38,81 | 33,30 | 0,729 |
| b05c2 | 43,12 | 39,66 | 38,55 | 0,652 |

Ninguna captura tuvo tirones (`hitches_2x_median` = 0).

Comparación con `vfregress.py --make`. El ruido es cuánto cambia el resultado de un lanzamiento a otro:

| Conjunto | FPS medio | 1 % Low | Ruido FPS | Ruido 1 % Low | Límite FPS | Límite 1 % Low |
|---|---|---|---|---|---|---|
| 5 lanzamientos (base guardada) | 43,04 | 39,23 | 1,66 % | 3,38 % | −6,63 % | −13,53 % |
| Sin el lanzamiento 1 (solo para comparar, no guardada) | 43,07 | 39,39 | 0,21 % | 1,01 % | −1 % | −4,02 % |

El límite es max(1 %, 4 × ruido) para FPS y max(3 %, 4 × ruido) para 1 % Low (`scripts/remote/vfregress.py`). Comprobación: el lanzamiento 5 contra la base da PASS (+0,16 %).

Milisegundos por frame (mediana de las 10 capturas, tras el calentamiento):

| Columna de PresentMon | Mediana | Rango |
|---|---|---|
| `MsBetweenPresents` | 23,20 ms | 23,16–23,54 ms |
| `MsGPUBusy` | 22,91 ms | 22,88–23,26 ms |
| `MsGPUTime` | 23,19 ms | 23,18–23,57 ms |

La GPU está ocupada el 98,8 % de cada frame (22,91 / 23,20). Por eso la escena está limitada por la GPU (Vega 6). `MsCPUBusy` sale igual al intervalo entre frames (23,20 ms), así que no sirve para ver el margen de la CPU en esta escena.

## Qué significa

- El ruido de la base de 5 lanzamientos (1,66 %) supera el 1,5 % fijado como objetivo. **Esta base no detecta una bajada del 6 %**: su límite de FPS es −6,63 %.
- Casi todo el ruido lo pone el lanzamiento 1, en frío: sale 0,6 FPS por debajo del resto en las dos capturas. Sin él, el ruido baja a 0,21 % y el límite de FPS a 1 %. El listón no se bajó: la base guardada incluye el lanzamiento 1. Propuesta para próximas mediciones con `octo`: un lanzamiento de calentamiento que no cuente.
- Con la GPU ocupada casi todo el frame, bajar el trabajo de la GPU (por ejemplo, la resolución interna de I1) es lo que puede subir los FPS en esta escena.

## Límites

- Un solo equipo (Ryzen 5 4600H + Vega 6), una sola escena, personaje quieto.
- Enfriamiento: `vfdev octo` no tiene pausa configurable. La única espera es cerrar y abrir el juego (unos 6,5 min entre lanzamientos). La pausa `-CooldownSeconds` existe solo en `scripts/ab_loop.ps1` y no se usó aquí. No se midió la temperatura.
- SCSKiller estaba activo, a diferencia de la base del 2026-11-09 (`octopath_world.json`): no se comparan entre sí.
