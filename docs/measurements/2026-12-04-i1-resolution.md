# Resolución interna en Octopath Traveler II: 100, 85 y 75 % (2026-12-04)

> **Note:** this dated report is kept in Spanish, as it was recorded. Use your browser's translator to read it in another language; the living summary in English is [Verification status](./verification-status.md).

**Lector:** quien decida si VegaFlow ofrece una opción de resolución interna para juegos Unreal (idea I1 del plan).

![Barras de FPS medio y 1 % Low por condición: 100 % 42,86; 85 % TAAU 46,28; 75 % TAAU 52,48; 85 % FXAA 53,05](img/i1-resolucion.png)
> Gráfico generado con `python3 scripts/charts/measurement_charts.py` a partir de las cifras de este informe; las tablas de abajo no cambian.

## Qué se midió

Misma escena que la [base M](./2026-12-04-base-m.md): autoguardado en el mundo, D3D11, 1920×1080, daemon apagado y SCSKiller activo. Cuatro condiciones, todas sobre el preset `full` (29 líneas en `[SystemSettings]` de `Engine.ini`):

| Condición | Líneas que añade a `full` |
|---|---|
| `full` (100 %) | ninguna (`r.DefaultFeature.AntiAliasing=1`, FXAA) |
| `fullres85` | `r.ScreenPercentage=85` y `r.TemporalAA.Upsampling=1`; antialiasing pasa a `=2` (TAA) |
| `fullres75` | igual, con `75` |
| `fullres85fxaa` | solo `r.ScreenPercentage=85` (se queda en FXAA) |

- Comando: `scripts/remote/vfdev octo Conditions=full,fullres85,fullres75,fullres85fxaa,fullres85fxaa,fullres75,fullres85,full Prefix=i1 Captures=2 Seconds=120 Warmup=0 WarmLaunch=1`.
- Orden ABCDDCBA: 8 lanzamientos que cuentan y, antes, uno de calentamiento (`full`) que no se mide, porque en la base M el primer lanzamiento en frío subía el ruido de 0,2 % a 1,7 %.
- 2 capturas de 125 s por lanzamiento (se descartan 5 s). PresentMon. Modo `Hardware: Legacy Flip` en las 16 capturas.
- La comprobación de escena dio entre 42,1 y 52,5 FPS: ninguna condición tocó el tope de 60.
- `octo.ps1` devolvió el `Engine.ini` original: mismo SHA-256 antes y después.
- Capturas entre las 13:45 y las 14:35. Trabajo `j20261204T183650-c3ada7`, salida 0.

## Resultados

Por captura (c1 es la primera tras cargar, c2 la segunda):

| Captura | FPS medio | 1 % Low | 0,1 % Low | Desv. frametime (ms) | Tirones |
|---|---|---|---|---|---|
| full b02c1 | 43,05 | 36,61 | 25,45 | 0,889 | 0 |
| full b02c2 | 43,10 | 39,13 | 35,51 | 0,680 | 0 |
| full b09c1 | 42,50 | 36,20 | 25,66 | 0,900 | 0 |
| full b09c2 | 42,78 | 39,06 | 35,53 | 0,690 | 0 |
| fullres85 b03c1 | 46,24 | 39,41 | 28,01 | 0,870 | 1 |
| fullres85 b03c2 | 46,49 | 42,03 | 36,73 | 0,703 | 0 |
| fullres85 b08c1 | 46,20 | 39,32 | 31,22 | 0,817 | 1 |
| fullres85 b08c2 | 46,18 | 41,89 | 38,20 | 0,701 | 0 |
| fullres75 b04c1 | 52,60 | 44,53 | 35,63 | 0,728 | 0 |
| fullres75 b04c2 | 52,76 | 47,30 | 41,04 | 0,662 | 1 |
| fullres75 b07c1 | 52,18 | 44,37 | 30,99 | 0,819 | 2 |
| fullres75 b07c2 | 52,39 | 47,12 | 43,06 | 0,671 | 0 |
| fullres85fxaa b05c1 | 53,13 | 42,89 | 24,24 | 1,051 | 5 |
| fullres85fxaa b05c2 | 53,32 | 47,81 | 42,45 | 0,694 | 0 |
| fullres85fxaa b06c1 | 52,75 | 45,25 | 35,88 | 0,787 | 1 |
| fullres85fxaa b06c2 | 53,00 | 47,73 | 43,34 | 0,698 | 0 |

Tirones = `hitches_2x_median` (frames que duran más del doble de la mediana).

Comparación con `vfregress.py`. La base se hizo con `--make` y las 4 capturas `full` de esta misma corrida (2 lanzamientos): 42,86 FPS, ruido 1,01 % (FPS) y 0,73 % (1 % Low), límite de FPS −4,04 %. `vfregress` avisa de que 2 lanzamientos es poco para estimar el ruido.

| Condición | FPS medio | Cambio FPS | Cambio 1 % Low | Veredicto |
|---|---|---|---|---|
| `fullres85` (85 % TAAU) | 46,22 | +7,85 % | +7,60 % | PASS |
| `fullres75` (75 % TAAU) | 52,50 | +22,49 % | +21,35 % | PASS |
| `fullres85fxaa` (85 % FXAA) | 53,07 | +23,82 % | +21,46 % | PASS |

Las tres suben más que el límite (4,04 %), que es el umbral fijado en el plan para programar la opción. Contra la base M guardada (5 lanzamientos, límite −6,63 %) también pasan: +7,38 %, +21,96 % y +23,29 %; `full` de esta corrida da −0,31 %.

Milisegundos por frame (mediana de las capturas de cada condición):

| Condición | `MsBetweenPresents` | `MsGPUBusy` |
|---|---|---|
| `full` | 23,29 ms | 23,05 ms (99,0 %) |
| `fullres85` | 21,55 ms | 21,32 ms |
| `fullres75` | 19,02 ms | 18,71 ms |
| `fullres85fxaa` | 18,82 ms | 18,52 ms (98,4 %) |

Las cuatro siguen limitadas por la GPU: al bajar los píxeles baja el tiempo de GPU por frame casi en la misma medida.

## Qué significa

- Bajar la resolución interna sube los FPS en esta escena, como esperaba la base M (GPU ocupada el 99 % del frame).
- **El escalado temporal (TAAU) cuesta.** Al 85 %, TAAU da +8 % y FXAA da +24 %: el paso de TAA y la reconstrucción se comen casi toda la ganancia. TAAU al 75 % rinde lo mismo que FXAA al 85 %.
- **Nitidez** (vista en capturas del mismo sitio, recortadas al centro): al 85 % TAAU la imagen se ve más suave; al 75 % TAAU, más borrosa; al 85 % FXAA se ve nítida pero con bordes de píxel irregulares, que en un juego de estética pixel-art se notan. La elección entre las dos variantes rápidas es de gusto; las capturas no se suben al repositorio porque son imágenes del juego.
- La primera captura tras cargar (c1) tiene el 0,1 % Low más bajo y algún tirón en todas las condiciones; la segunda no. Pasa igual en `full`, así que no lo causa la resolución.

## Límites

- Un solo equipo (Ryzen 5 4600H + Vega 6), una sola escena, personaje quieto, 2 lanzamientos por condición.
- No se midió la temperatura ni hay pausa de enfriamiento aparte (unos 6,5 min entre lanzamientos).
- La cuenta `lineas_tras_arranque` del registro salió 0 en todos los lanzamientos por un fallo del propio `octo.ps1` (la variable que guarda las líneas escritas se pisaba con su número); se arregló después de esta corrida. No dice si el juego conservó las líneas, pero los FPS de cada condición cambian claramente, así que se aplicaron. En la base M, con el mismo preset, el juego conservó las 29.
- La nitidez se juzgó a ojo con capturas fijas; el movimiento (donde TAA y FXAA se diferencian más) no se evaluó.

## La opción del daemon (`i1d`, misma noche)

Después de esta medición manual, la variante `fullres85fxaa` se programó como opción del daemon (`unreal_internal_resolution` a 85 dentro del preset automático de Unreal). Esta segunda corrida comprueba que el daemon da la misma ganancia que el `Engine.ini` escrito a mano.

![Barras de FPS medio y 1 % Low con el daemon: preset full 42,84 FPS; con la opción al 85 % FXAA 53,30 FPS (media de las capturas)](img/i1d-daemon.png)

- Condiciones: `daemon0` (daemon con el preset automático y sin resolución interna) y `daemon85fxaa` (el mismo daemon con la opción al 85 %). En las dos, el daemon escribe el bloque en `Engine.ini` y el juego se mide con el daemon encendido.
- Orden: un lanzamiento de calentamiento (`daemon0`, no cuenta), luego `daemon0`, `daemon85fxaa`, `daemon85fxaa`, `daemon0`, `daemon0` y `daemon85fxaa`. 2 capturas de 120 s por lanzamiento. Modo `Hardware: Legacy Flip` en las 12.
- El registro de `octo.ps1` contó las líneas en el bloque de cada lanzamiento (30 en `daemon0`, 31 en `daemon85fxaa`) y tras arrancar el juego encontró el doble (60 y 62): Unreal reescribe el archivo con los mismos valores en su propia sección `[SystemSettings]` y el daemon vuelve a añadir su bloque (ver «Vigilancia del bloque» abajo). Al terminar, `config.json` y `Engine.ini` volvieron con su SHA-256 original.
- Trabajo `j20261205T034758-fdea89`, salida 0.

| Captura | FPS medio | 1 % Low | 0,1 % Low | Desv. frametime (ms) | Tirones |
|---|---|---|---|---|---|
| daemon0 b02c1 | 42,85 | 35,53 | 28,70 | 0,885 | 0 |
| daemon0 b02c2 | 42,94 | 38,95 | 35,78 | 0,692 | 0 |
| daemon0 b05c1 | 42,88 | 36,89 | 26,99 | 0,860 | 0 |
| daemon0 b05c2 | 43,02 | 38,95 | 34,99 | 0,703 | 0 |
| daemon0 b06c1 | 42,69 | 37,44 | 29,60 | 0,811 | 0 |
| daemon0 b06c2 | 42,67 | 37,12 | 33,87 | 0,857 | 0 |
| daemon85fxaa b03c1 | 53,35 | 44,99 | 31,52 | 0,811 | 1 |
| daemon85fxaa b03c2 | 53,56 | 47,98 | 42,51 | 0,665 | 0 |
| daemon85fxaa b04c1 | 53,41 | 45,85 | 38,65 | 0,732 | 0 |
| daemon85fxaa b04c2 | 53,26 | 44,76 | 39,18 | 0,798 | 0 |
| daemon85fxaa b07c1 | 53,01 | 45,09 | 31,88 | 0,816 | 2 |
| daemon85fxaa b07c2 | 53,24 | 47,78 | 42,48 | 0,668 | 0 |

`vfregress.py`, con la base hecha por `--make` sobre las 6 capturas `daemon0` (3 lanzamientos): 42,90 FPS, ruido 0,64 % (FPS) y 2,07 % (1 % Low). Avisa de que 3 lanzamientos es poco y de que el ruido del 1 % Low es alto.

| Condición | FPS medio | Cambio FPS | Cambio 1 % Low | Veredicto |
|---|---|---|---|---|
| `daemon85fxaa` | 53,31 | +24,27 % (límite −2,56 %) | +23,36 % (límite −8,29 %) | PASS |

Mediana de `MsGPUBusy`: 22,99 ms en `daemon0` y 18,38 ms en `daemon85fxaa` (para comparar: 1000 / FPS medio da 23,31 y 18,76 ms; es una cuenta, no una medición).

**Qué significa:** la opción del daemon da lo mismo que la edición manual (+24,27 % contra +23,82 %). La diferencia queda dentro del ruido.

**Vigilancia del bloque (`i1w`):** Unreal reescribe `Engine.ini` al arrancar. Para comprobarlo se lanzó el juego dos veces con el daemon encendido, mirando el archivo cada segundo durante 75 s:

- En el primer arranque, el juego tocó el archivo en el segundo 2 y el daemon escribió el bloque en el segundo 3.
- En el segundo arranque, el juego reescribió el archivo en el segundo 3 y el bloque siguió dentro hasta el final.

El daemon ahora también revisa el bloque cada 3 ciclos durante 40 ciclos, y lo repone como máximo 2 veces si desaparece.

**Reposición en vivo (`i1x` e `i1x2`, `daemon85fxaa`):** en `i1x` (trabajo `j20261205T043909-218cc3`), en el segundo arranque el juego reescribió el archivo en el segundo 2 sin el bloque (sin marca, 0 líneas, 2362 bytes) y el daemon lo volvió a escribir 0,45 s después (marca presente, 31 líneas, 3257 bytes), y así siguió hasta el segundo 61. Antes del arreglo, según el código viejo, el daemon veía la copia `.vegaflow.bak` y daba el bloque por puesto (no se corrió el binario viejo en este caso). `i1x2` (trabajo `j20261205T044258-1b0045`) guardó el archivo final: la reescritura de Unreal conserva los 30 valores sin los comentarios del bloque, y el daemon añade el suyo debajo. Quedan dos secciones `[SystemSettings]` con valores idénticos (comprobado con `diff`), por eso la cuenta sale doble. La reposición no pisa la copia `.vegaflow.bak` (`EnsureBackupBeforeModify` la deja si ya existe): al final de `i1x2` su SHA-256 seguía siendo el del original, y el daemon restaura copiándola entera (`RestoreFromBackupVerified`). No se midió qué hace un tercer arranque con dos secciones `[SystemSettings]` (si Unreal las une o el archivo crece). El registro no dice qué camino del daemon repuso el bloque (sesión nueva o revisión periódica).

**Límites de esta corrida:** los mismos de arriba. Además, son 3 lanzamientos por condición y no se juzgó la imagen de nuevo: es la misma variante FXAA al 85 %.
