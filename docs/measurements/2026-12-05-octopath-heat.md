# Aviso de calor al final de la sesión con Octopath Traveler II (2026-12-05)

> **Note:** this dated report is kept in Spanish, as it was recorded. Use your browser's translator to read it in another language; the living summary in English is [Verification status](./verification-status.md).

**Lector:** quien decida el umbral del aviso `Calor:` del informe de sesión o quiera saber si el laptop de pruebas se limita por temperatura jugando.

![Temperatura entre 73 y 83 °C durante 15 minutos; % Passive Limit y % Performance Limit fijos en 100 en las 450 muestras](img/calor-octopath.png)
> Gráfico generado con `python3 scripts/charts/measurement_charts.py` a partir de `assets/2026-12-05-calor-octopath/heatlog.csv`.

## Qué se midió

- **Pregunta:** ¿el laptop llega a limitarse por calor en una sesión real, y en qué proporción de muestras? De ahí debía salir el umbral del aviso (`HEAT_FRACTION_THRESHOLD`, la fracción de muestras con límite a partir de la cual el informe avisa).
- **Entrada:** Octopath en el escritorio (sesión 1), preset completo, daemon apagado. Cada 2 s, los contadores PDH de Windows `Thermal Zone Information` (% Passive Limit, Throttle Reasons, temperatura) y `Processor Information` (% Performance Limit, % Processor Performance). Son los mismos que lee el daemon.
- **Daemon:** después, 3 minutos con la compilación de la rama de F3 (`--daemon`, sesión 1) y el juego abierto. Al pararse escribe el informe de sesión.

## Resultados

| Qué | Valor |
|---|---|
| Muestras (15 min, cada 2 s) | 450 |
| Temperatura | 73 a 83 °C |
| Muestras con % Passive Limit < 100 | 0 |
| Muestras con % Performance Limit < 100 | 0 |
| Muestras con Throttle Reasons ≠ 0 | 0 |

Línea del daemon en `logs/session_reports.log`:

```
 Calor                 : sin límites (127 muestras)
```

## Lectura

- **En esta sesión no hubo ningún límite**, ni térmico ni de rendimiento: el laptop jugó a 73–83 °C sin recortar la CPU. El aviso dijo lo mismo que el registro independiente.
- **Etiqueta del umbral: no medido.** Sin un solo evento de límite no hay de dónde calibrarlo. El 0,10 (avisar si más del 10 % de las muestras tienen límite) queda provisional y no viene de ninguna cifra de fuera.
- Lo que sí queda medido: la cadena entera (contadores PDH → regla de Rust → informe de sesión) funciona en una sesión real y no da falsos avisos.

## Límites

- Una escena y un día; habitación sin medir. Una sesión más larga, con el cargador desconectado o con carga de fondo podría sí limitarse.
- `% Performance Limit` vale 100 sin calor, así que no se confunde con el modo de energía; no se probó qué marca cuando Windows recorta por batería.

## Cierre

- `octo-close` cerró el juego y devolvió el `Engine.ini` (SHA-256 `678E18A4…F817B`, igual al original). `vfdev run restore` y `vfdev run state`: sin diferencias.
