# Prototipo de ventana WebView2 frente a la ventana Win32 actual (2026-12-04)

> **Note:** this dated report is kept in Spanish, as it was recorded. Use your browser's translator to read it in another language; the living summary in English is [Verification status](./verification-status.md).

**Lector:** quien decida si la ventana `--gui` pasa a una interfaz web (WebView2 + TypeScript) o se queda en Win32/GDI (fase A3 del plan).

![Barras de memoria: working set 26,4 MB en Win32 frente a 309,4 MB en WebView2; privado 6,5 MB frente a 67,8 MB](img/webview2-prototipo.png)
> Gráfico generado con `python3 scripts/charts/measurement_charts.py` a partir de las cifras de este informe; las tablas de abajo no cambian.

## Qué se probó

Un prototipo desechable, borrado tras la decisión: su código (`prototypes/webview2/`, `scripts/build/fetch-webview2.sh` y el trabajo remoto `webproto`) vivía en la rama `arq-a3` y no está en `main`. Es un `.exe` en C++ que aloja WebView2 y pinta una página HTML/JS escrita en TypeScript. El botón «Pedir estado» manda un mensaje al anfitrión C++, que pide la orden real `Status` al daemon por el pipe (el mismo cliente `src/windows/ipc_pipe_client*` que usa `--gui`) y devuelve la respuesta en JSON a la página.

Tres preguntas:

1. **¿Compila con MinGW, sin MSVC?** Sí. `VF_WEBPROTO=1 bash scripts/build/build-cross.sh` deja `build/vf_webview_proto.exe`. `WebView2Loader.dll` se carga en tiempo de ejecución (`LoadLibraryW`/`GetProcAddress`) y los manejadores COM están escritos a mano, sin WRL. El SDK viene del NuGet `Microsoft.Web.WebView2` 1.0.4314.35, con el SHA-256 fijado en `scripts/build/fetch-webview2.sh`.
2. **¿Funciona el ida y vuelta página → C++ → daemon → página?** Sí, con datos reales del daemon (captura abajo).
3. **¿Cuánta memoria y cuánto arranque cuesta?** Ver «Resultados».

## Cómo se midió

- Laptop de pruebas (Ryzen 5 4600H + Vega 6, 16 GB), WebView2 Runtime 158.0.4370.61.
- El daemon instalado no abre el pipe, porque es una versión anterior a F6. Por eso se paró y se arrancó el daemon de prueba (`build/vegaflow_daemon.exe --daemon --observe`) en la sesión 1, con una tarea programada temporal. Al terminar, la tarea se borró y se volvió a arrancar el daemon instalado.
- **WebView2:** trabajo remoto `webproto` (`scripts/remote/jobs/webproto.ps1`), lanzado sin elevar en la sesión 1. Abre el prototipo y espera la primera pantalla y el `roundtrip ok`. Luego suma el working set y el privado del exe y de todos sus procesos hijos `msedgewebview2.exe`, y cierra. Trabajo de referencia: `j20261205T013246-325b50`.
- **Win32/GDI:** la ventana `--gui` actual, medida con el trabajo `gui-mem` (un solo proceso). Las tres lecturas dieron casi lo mismo (26,11 / 26,30 / 26,39 MB de working set). La tabla usa la última, tomada con los avisos ya cerrados.
- Working set = memoria física que ocupa el proceso, incluidas las DLL compartidas con otros. Privado = la parte que solo es suya (working set privado). La cifra más justa para comparar es el privado.

## Resultados

| Ventana | Procesos | Working set (MB) | Privado (MB) | Primera pantalla |
|---|---|---|---|---|
| Win32/GDI (`--gui`) | 1 | 26,39 | 6,54 | (no medida) |
| WebView2 (prototipo) | 7 | 309,38 | 67,78 | 398 ms (en frío: 850 ms) |
| Proporción | ×7 | ×11,7 | ×10,4 | |

Reparto del prototipo (working set / privado, MB):

| Proceso | Working set | Privado |
|---|---|---|
| `vf_webview_proto.exe` | 19,60 | 2,04 |
| `msedgewebview2` (navegador) | 114,18 | 24,07 |
| `msedgewebview2` | 63,86 | 21,17 |
| `msedgewebview2` | 49,88 | 10,58 |
| `msedgewebview2` | 33,23 | 5,76 |
| `msedgewebview2` | 19,07 | 2,66 |
| `msedgewebview2` | 9,56 | 1,50 |

- Ida y vuelta de `Status` (página → daemon → página): 28 ms en el registro del trabajo y 22 a 24 ms en la pantalla.
- Repeticiones anteriores del mismo trabajo: primera pantalla 850 ms (la primera vez, en frío), luego 380 y 395 ms. Working set entre 310 y 313 MB y privado entre 68 y 69 MB, así que la cifra es estable.
- El exe solo ocupa poco (2 MB privados). Casi toda la memoria es del motor Edge que WebView2 arranca aparte.

### Capturas

![Ventana del prototipo WebView2 con datos reales del daemon: CPU Ryzen 5 4600H, GPU AMD Radeon Graphics, RAM 5251 de 15788 MB, ningún juego activo, daemon elevado, SandboxGuard activo, ida y vuelta 23 ms](img/webview2-prototipo-ventana.png)

![Ventana Win32 actual (--gui) en la pantalla Inicio: modo seguro, datos del equipo y memoria compartida al 43 %](img/webview2-prototipo-win32.png)

## Lectura

- **Viable:** el SDK enlaza con MinGW y el ida y vuelta por el pipe funciona sin tocar el protocolo ni el daemon.
- **Costo:** unos 10 veces más memoria privada (68 frente a 6,5 MB) y 7 procesos en vez de 1, mientras la ventana está abierta. El daemon no cambia: la regla de quedar bajo 15 MB en reposo es suya, no de la ventana.
- **Contexto:** el usuario de esta app juega en una APU con memoria compartida con la gráfica. Unos 60 MB más solo pesan mientras la ventana está abierta. Si se cierra antes de jugar, no cuestan nada en partida.
- **Sin medir:** el tiempo de arranque de la ventana Win32, y el uso de CPU en reposo de las dos.

## Decisión

El 2026-12-04 el usuario eligió quedarse en Win32/GDI («Win32, dale y arregla la consola negra»). La regla «GUI Win32/GDI» de `CLAUDE.md` no cambia, y la rama del prototipo se borró.
