# Recortes visuales de Unreal por grupos en Octopath Traveler II (2026-12-05)

> **Note:** this dated report is kept in Spanish, as it was recorded. Use your browser's translator to read it in another language; the living summary in English is [Verification status](./verification-status.md).

**Lector:** quien decida qué recortes visuales del preset de Unreal conservar, quitar u ofrecer por separado.

![Barras de FPS medio y 1 % Low: fábrica 29,94; solo sombras 30,88; solo luz 35,11; solo posproceso 33,86; los 18 juntos 42,35](img/recortes-niveles.png)
> Gráfico generado con `python3 scripts/charts/measurement_charts.py` a partir de las cifras de este informe (media de las 4 capturas; las cifras de `vfdev frames` agrupan los frames y salen unas centésimas distintas).

## Qué se midió

- **Entrada:** Octopath en el escritorio (sesión 1), daemon apagado, SCSKiller activo, misma escena guardada. Cada condición escribe en el `Engine.ini` de fábrica solo su grupo de recortes; `octo.ps1` guarda el original y lo devuelve al final.
- **Los 18 recortes visuales del preset** (`src/optimize/steam/engine_presets.cpp`, líneas 172-189), partidos en tres grupos:
  - `vshadow` (6): las líneas `r.Shadow.*`.
  - `vlight` (5): volumen de luz de translucidez, niebla volumétrica, SSR y las 2 de oclusión ambiental.
  - `vpost` (7): franja de color, grano, desenfoque de movimiento, profundidad de campo, bloom, antialiasing y anisotropía.
  - `visual`: los 18 juntos; `factory`: sin bloque.
- **Orden ABBA:** `factory,vshadow,vlight,vpost,visual,visual,vpost,vlight,vshadow,factory`, con un lanzamiento previo de calentamiento que no cuenta; 2 capturas de 120 s por lanzamiento, así que 4 capturas por condición.
- Comando: `vfdev octo Conditions=<lo de arriba> Prefix=tier Captures=2 Seconds=120 Warmup=0 WarmLaunch=1` (trabajo `j20261205T092721-5b57a5`). Todas las capturas en Legacy Flip y con las líneas escritas leídas de vuelta tras el arranque (6, 5, 7 y 18).

## Resultados

`vfdev frames` contra `factory` (29,91 FPS medio y 26,59 de 1 % Low, con los frames agrupados):

| Grupo | FPS medio | Cambio | 1 % Low | Cambio (IC95) | Veredicto 1 % Low |
|---|---|---|---|---|---|
| Solo sombras (6) | 30,88 | +3,24 % | 26,92 | +1,27 % (−3,2 a +5,8) | no cuenta |
| Solo luz (5) | 35,11 | +17,38 % | 31,08 | +16,90 % (+12,1 a +21,5) | cuenta |
| Solo posproceso (7) | 33,92 | +13,41 % | 29,84 | +12,22 % (+8,3 a +16,2) | cuenta |
| Los 18 juntos | 42,35 | +41,57 % | 36,80 | +38,42 % (+33,0 a +43,5) | cuenta |

- En FPS medio los rangos de cada grupo no se solapan con los de fábrica, pero la herramienta marca «no cuenta» porque pide 5 capturas por condición y aquí hay 4.

## Lectura

- **Antes:** se sabía que los 18 juntos dan mucho (F2, I1), sin saber cuáles.
- **Ahora:** la luz (5 líneas) y el posproceso (7) dan casi toda la ganancia; las sombras dan +3 % de FPS medio y nada medible en 1 % Low.
- Los grupos se refuerzan entre sí: por separado multiplican a +37 % (1,032 × 1,174 × 1,134), y juntos dan +41,6 %.
- **Etiqueta: medido.** Si algún día se ofrecen por separado, las sombras son las primeras candidatas a quedarse en calidad de fábrica, porque son las que menos rinden.
- No se midió la calidad de imagen, que es lo que se paga con cada grupo.

## Límites

- Una sola escena, un solo juego y un solo trabajo; 4 capturas por condición, sin temperatura.
- El preset completo también lleva streaming y async (I1 y F2); aquí cada grupo va solo, sin ellos.

## Cierre

- `octo` cerró el juego y devolvió el `Engine.ini` (SHA-256 `678E18A4…F817B`, igual al original).
- Archivos en el Mac: `build/tier/tier-*.csv` (fuera de git).
