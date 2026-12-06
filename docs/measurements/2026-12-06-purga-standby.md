# Purga de la lista standby con el juego abierto (2026-12-06)

> **Note:** this dated report is kept in Spanish, as it was recorded. Use your browser's translator to read it in another language; the living summary in English is [Verification status](./verification-status.md).

**Lector:** quien decida si el daemon debe seguir purgando la lista standby durante una partida, o con qué regla.

![Sin purga 29,66 FPS medios y 25,42 de 1 % Low; con purga 29,60 y 25,03. La memoria libre sube de ~3 MB a ~3,3 GB en cada purga de nivel 2 y vuelve a 0 en un minuto y medio](img/purga-standby.png)
> Gráfico generado con `python3 scripts/charts/measurement_charts.py` a partir de `assets/2026-12-06-purga-standby/`.

## Qué se midió

- **Pregunta:** cuando falta memoria libre, ¿purgar la lista standby (la caché de archivos ya leídos que Windows guarda en RAM) mejora los FPS o los tirones del juego?
- **Entrada:** Octopath Traveler II (D3D11, `Engine.ini` de fábrica, ~29,7 FPS, Legacy Flip), un solo lanzamiento, daemon apagado. Con el juego ya cargado, un script de PowerShell en sesión 0 crea la misma presión en los dos brazos:
  - reserva RAM privada con bytes aleatorios (la compresión de memoria no la reduce) hasta el 80 % en uso;
  - lee ~50 MB/s de 4 GB de archivos ajenos al juego, que mantienen la lista standby llena (~3,3 a 3,9 GB) y la memoria libre en ~3 MB.
- **Brazo «con purga»:** el mismo script aplica la regla del daemon (`rust/vegaflow-core/src/policy/memory_purge.rs`): libre < 1200 MB, standby ≥ 1500 MB y 90 s desde la última purga → nivel 1 (lista de baja prioridad); si la presión sigue, nivel 2 (lista entera). No se replicaron el salto cuando el juego lee del disco a más de 15 MB/s ni el recorte de procesos de fondo.
- **Orden:** ABBA de 8 capturas de 150 s (con, sin, sin, con, con, sin, sin, con), 20 s de espera tras cada cambio de modo y los primeros 30 s de cada captura descartados.

## Resultados

| Qué | Sin purga (4) | Con purga (4) |
|---|---|---|
| FPS medio (media de capturas) | 29,66 (29,64 a 29,70) | 29,60 (29,56 a 29,63) |
| 1 % Low agrupado (`vfdev frames`) | 25,44 | 25,08 (−1,42 %, IC95 −3,2 % a +0,3 %) |
| Desviación del tiempo de cuadro | 1,24 a 1,33 ms | 1,35 a 1,53 ms |
| Cuadro más largo | 40 a 45 ms | 42 a 63 ms |
| Cuadros de más de 50 ms | 0 | 2 (uno en b04 y otro en b08) |
| Memoria libre en la ventana medida (mediana) | 2 a 3 MB | 298 a 724 MB |

- Cada captura «con purga» tuvo exactamente una purga de nivel 2 dentro de lo medido (68 a 76 s después de empezar); las «sin purga», ninguna, con la standby alta en toda la ventana (`assets/.../memlog.csv`).
- Los dos cuadros de más de 50 ms (62,5 y 62,8 ms) caen en el mismo segundo que la purga de nivel 2. En las otras dos capturas con purga, el cuadro más largo alrededor de la purga fue de ~42 ms, como el máximo normal.
- El nivel 1 casi no hace nada aquí: la standby bajó de 3351 a 3344 MB. Lo que libera memoria es el nivel 2 (3366 → 103 MB de standby; libre de 2 a 3278 MB).
- `vfdev frames`: ningún cambio cuenta (FPS −0,16 %; 1 % Low −1,42 % con un intervalo que incluye 0).

## Lectura

- **Sin ganancia medida:** con el juego ya cargado y presión fuerte, purgar no sube los FPS ni el 1 % Low. El juego tenía su memoria residente y apenas leía del disco, así que la memoria libre que da la purga no la usa nadie: la lectura de fondo la vuelve a llenar en ~90 s.
- **Coste probable:** el nivel 2 coincidió con un cuadro de ~62 ms en 2 de 4 purgas. Con 4 purgas no basta para afirmarlo, pero apunta en contra, no a favor.
- **Qué hace el daemon con esto:** no se cambia nada en este informe. La purga sigue tras la presión de memoria y su efecto en FPS queda «medido sin ganancia» en este escenario.

## Límites

- Un juego, una escena con tope cercano a 30 FPS, un lanzamiento. La presión es artificial (lectura constante de archivos ajenos); un juego que carga niveles o hace streaming de texturas podría comportarse distinto, y ese caso no se midió.
- En una APU, el guardián UMA del daemon ya marca presión con menos de 1536 MB libres (`FREE_RAM_CRITICAL_MB`), antes que los 1200 MB del script. Aquí no cambia nada: la memoria libre estuvo en ~3 MB.
- El script replica la regla, no el daemon entero: falta el salto por lectura de disco del juego y el recorte del conjunto de trabajo de procesos de fondo que acompaña a cada purga.
- `memlog.csv` empieza 256 s antes de la primera captura: ese tramo incluye una tanda fallida (el nombre del proceso no llevaba `.exe`) que puso el modo «con purga» sin medir nada. El gráfico y la tabla empiezan en la primera captura válida.

## Cierre

- El script de carga liberó la memoria y borró sus archivos (`purgeab` vacío, archivo de control borrado). `vfdev run octo-close`: juego cerrado y `Engine.ini` con el mismo SHA-256 que la copia previa (`678E18A4…`). `vfdev run restore` y `vfdev run state`: sin diferencias (0 `DIFERENTE`).
