# Lector de disco de fondo en Octopath Traveler II: prioridad de E/S normal frente a muy baja (2026-12-05)

> **Note:** this dated report is kept in Spanish, as it was recorded. Use your browser's translator to read it in another language; the living summary in English is [Verification status](./verification-status.md).

**Lector:** quien decida si VegaFlow baja la prioridad de disco a los procesos de fondo que leen mucho (idea I2 (b) del plan).

![Barras de FPS medio y 1 % Low: sin lector 29,80; lector con E/S normal 28,87; lector con E/S muy baja 28,87](img/i2-disco-fondo.png)
> Gráfico generado con `python3 scripts/charts/measurement_charts.py` a partir de las cifras de este informe.

## Qué se midió

- **Entrada:** Octopath abierto en el escritorio con su `Engine.ini` de fábrica (`vfdev octo Conditions=keep Prefix=i2r Captures=1 Seconds=30 Warmup=0 Leave=1`, trabajo `j20261205T091227-e89e1a`, comprobación de escena 29,4 FPS), daemon apagado.
- **Carga de fondo:** un proceso aparte lee en bucle un archivo de 2 GB de datos aleatorios con `FILE_FLAG_NO_BUFFERING` (cada lectura va al disco, nunca a la caché), a unos 1,4 GB/s (~87 a 90 GB por captura).
- **Condiciones**, rotadas en cada ronda (3 rondas, 9 capturas de 60 s, PresentMon, 5 s de calentamiento):
  - `none`: sin lector.
  - `base`: lector con prioridad de E/S normal, puesta a 2 de forma explícita (leída de vuelta: 2). Un proceso que arranca el ejecutor de trabajos hereda la prioridad baja (1); la primera corrida (`j20261205T080147-efb399`) midió esa sin darse cuenta y se repitió.
  - `io`: el mismo lector con prioridad de E/S muy baja (`NtSetInformationProcess` clase 33 = 0, leída de vuelta: 0). Es lo único que cambiaría I2 (b).
- Cada captura arranca un lector nuevo, así que la prioridad no pasa de una captura a otra.
- Comando: `scripts/remote/vfdev run disk-bg Reps=3 Seconds=60` (trabajo `j20261205T091547-0a4e5b`, script `scripts/remote/jobs/disk_bg.ps1`).

## Resultados

| Captura | FPS medio | 1 % Low | Lector (MB) | Juego (MB) |
|---|---|---|---|---|
| none 1 / 2 / 3 | 29,85 / 29,76 / 29,80 | 27,35 / 25,90 / 27,29 | — | 0 |
| base 1 / 2 / 3 | 28,87 / 28,85 / 28,89 | 26,35 / 26,24 / 26,21 | 89 589 / 89 333 / 89 516 | 0 a 3,4 |
| io 1 / 2 / 3 | 28,86 / 28,86 / 28,88 | 26,03 / 26,27 / 26,36 | 86 970 / 86 505 / 86 641 | 0 a 3,4 |

`vfdev frames` (intervalo de confianza por bloques de frames):

- **base frente a io:** FPS medio +0,03 %, 1 % Low agrupado +0,26 % (IC95 −1,2 % a +1,9 %, cruza el cero): no hay diferencia; está muy por debajo del límite y además la muestra es corta.
- **none frente a base:** FPS medio +3,20 % (rangos sin solape: 29,76–29,85 frente a 28,85–28,89), 1 % Low agrupado +2,06 % (IC95 −1,7 % a +4,6 %). La herramienta lo marca «no cuenta» porque hay 3 capturas de menos de 120 s; el FPS medio se repite igual que en la primera corrida (−3,16 %).

## Lectura

- **Antes:** sin medición; la idea suponía que el disco del fondo compite con el juego.
- **Ahora:** el lector sí le quita ~1 FPS al juego, pero bajarle la prioridad de disco no lo devuelve: con prioridad 0 el lector lee solo un 3 % menos que con 2 (unos 86,7 GB frente a 89,5 GB por captura). El juego casi no pide disco en esta escena (0 a 3,4 MB por captura), así que no hay cola que la prioridad pueda ordenar: el coste no viene de la cola del disco. De dónde viene no se midió (no se registró la CPU del lector); lo probable es CPU y ancho de banda de memoria, porque en una APU la copia del disco a la RAM comparte esa memoria con la GPU.
- **Etiqueta: medido sin ganancia** para la escena quieta. I2 (b) no se programa.

## I2 (a): el daemon en modo de fondo de Windows

- **Descartado sin medición de FPS, por cota:** en reposo el daemon gasta 0,1 % de un núcleo (594 a 609 ms de CPU en 10 min, medido en E2.4, ver [Verification status](./verification-status.md)). `PROCESS_MODE_BACKGROUND_BEGIN` solo podría devolver al juego una parte de eso, muy por debajo del 1 % que `vfdev frames` puede ver. A cambio, arriesga que el daemon tarde más en ver el juego.
- La cifra es en reposo, sin juego; con el juego abierto no se midió la CPU del daemon.

## Límites

- La escena con el `Engine.ini` de fábrica parece topada cerca de 30 FPS (desviación muy baja en `none`): un efecto más pequeño que el tope podría no verse.
- No se midieron cargas de nivel ni streaming, que es justo cuando el juego sí lee disco y la prioridad podría servir.
- 3 capturas por condición en un solo trabajo; sin temperatura.

## Cierre

- `vfdev run octo-close` cerró el juego y devolvió el `Engine.ini` (SHA-256 `678E18A4…F817B`, igual al original). El daemon quedó apagado para las mediciones siguientes del mismo día.
- Archivos en el Mac: `build/i2/dbg-*.csv` y `.json` (fuera de git).
