# Qué hace cada función de VegaFlow a los FPS (2026-12-11)

> **Note:** this dated report is kept in Spanish, as it was recorded. Use your browser's translator to read it in another language; the living summary in English is [Verification status](./verification-status.md).

**Lector:** quien quiera saber, función por función, cuáles mejoran los FPS en el laptop de pruebas (Ryzen 5 4600H + Vega 6), cuáles los empeoran, cuáles dan igual y cuáles no se han medido nunca.

**En una línea:** con carga de fondo, lo que sube los FPS es aislar los procesos de fondo: +30 % en el 1 % Low de Octopath y +60 % en el de Endfield. Sin carga, el daemon no cambia nada que se pueda medir. En Octopath suben los recortes visuales de Unreal y la resolución interna al 85 %. Confinar el juego a menos hilos y DXVK los bajan. El resto da igual o no está medido.

![Efecto de cada función medida: el aislamiento con carga (+30 % y +114 %), los recortes de Unreal (+38 %), la resolución al 85 % (+24 %) y el daemon con Chrome en Endfield (+60 %) suben; CPMINCORES (−21 %), confinar el juego (−19 %) y DXVK (−19 %) bajan; el resto queda dentro de ±3 %](img/matriz-funciones.png)
> Gráfico generado con `python3 scripts/charts/measurement_charts.py` a partir de [`assets/2026-12-11-matriz-funciones/matriz.csv`](./assets/2026-12-11-matriz-funciones/matriz.csv).

## Qué es este informe

- **No es una medición nueva.** Reúne en una tabla lo que ya midieron los informes fechados de esta carpeta. Cada fila cita su informe, y las cifras están copiadas de ellos.
- **Las cifras no se comparan entre filas.** Cada medición usó su escena, su métrica (FPS medio o 1 % Low) y su carga. drawstress es un programa sintético; Octopath Traveler II (Unreal, DX11) y Arknights: Endfield (Unity, DX11, anti-cheat ACE) son juegos reales.
- **Regla del veredicto:**
  - **mejora** o **empeora**: un efecto de más de ±3 %, con el intervalo de confianza del 95 % (IC95) entero de un lado del cero si el informe lo trae;
  - **igual**: dentro de ±3 %;
  - **no concluyente**: el IC95 cruza el 3 %, o el efecto es pequeño pero con cuadros sueltos muy lentos;
  - **no medido**: nunca se midió por separado.
- **De fábrica:**
  - **sí**: el daemon la aplica sin tocar nada;
  - **no**: hay que activarla con su clave del archivo de configuración;
  - **manual**: es un ajuste de Windows o del juego que VegaFlow no aplica;
  - **retirado**: se quitó del código tras medirlo.

## La matriz

| Función | De fábrica (clave) | Octopath | Endfield | Veredicto | Fuente |
|---|---|---|---|---|---|
| Aislamiento de procesos de fondo | sí (`background_isolation`¹) | 1 % Low **+30 %** con 4 workers de Chrome; +1,8 % sin carga (IC −0,1..3,5) | daemon entero: 1 % Low **+60,3 %** con Chrome (IC 58,2..62,4); sin carga, FPS +0,2 % y 1 % Low +2,2 % (IC 0,2..4,4) | **mejora con carga**, igual sin ella | [diagnóstico](./2026-11-09-diagnostico-laptop.md), [f2-4](./2026-11-22-octopath-f2-4.md), [Endfield](./2026-12-11-endfield.md) |
| Ídem en drawstress (sintético) | sí | FPS **+114 %** con 6 workers | — | mejora | [ab-daemon](./2026-11-ab-daemon.md) |
| E/S muy baja al fondo | sí (`background_isolation`¹) | 0 % con un lector de disco de fondo | — | igual | [i2-disco](./2026-12-05-i2-disco-fondo.md) |
| Prioridad alta del juego | sí (`game_priority_boost`¹) | 0 % sin carga | incluida en el daemon entero, sin medir aparte | igual | [diagnóstico](./2026-11-09-diagnostico-laptop.md) |
| Purga de standby y recorte | sí (`memory_purge`¹) | −0,16 %, con 2 cuadros de 62 ms | — | no concluyente | [purga](./2026-12-06-purga-standby.md) |
| Flip model (SwapEffectUpgrade) | sí (`flip_model_upgrade`¹) | — | — | **no medido** | — |
| Guardián de memoria UMA | según dispositivo (`uma_memory_guard`¹) | — | — | **no medido** | — |
| Win32PrioritySeparation | no (`auto_priority_separation`) | drawstress: +1 % | — | igual | [ab-daemon](./2026-11-ab-daemon.md) |
| Plan de energía APU | no (`auto_power_profile`) | drawstress: +1 % | — | igual | [ab-daemon](./2026-11-ab-daemon.md) |
| `CPMINCORES=100` | retirado | drawstress: **−21 %** | — | empeora | [ab-daemon](./2026-11-ab-daemon.md) |
| Confinar el juego a 8 de 12 hilos | no (`restrict_game_cpu_sets`) | drawstress: **−18,9 %** | — | empeora | [ab-daemon](./2026-11-ab-daemon.md) |
| GameDVR apagado | no (`auto_game_dvr_off`) | +0,2 % | — | igual | [juegos reales](./2026-11-juegos-reales.md) |
| MPO apagado | manual | 1 % Low +0,98 % (IC −1,2..3,9) | — | no concluyente | [reinicio](./2026-12-06-reinicio.md) |
| FSE (pantalla completa) | manual | 0 % | — | igual | [fse](./2026-11-20-fse-octopath.md) |
| Preset Unreal: recortes visuales | no (`auto_engine_presets`) | 1 % Low **+38,4 %** (IC 33,0..43,5) | no aplica (Unity) | mejora | [recortes](./2026-12-05-recortes-niveles.md) |
| Preset Unreal: streaming y AsyncCompute | no (`auto_engine_presets`) | −0,26 % | no aplica | igual | [f2-4](./2026-11-22-octopath-f2-4.md) |
| Resolución interna al 85 % (FXAA) | no (`unreal_internal_resolution`) | FPS **+24 %** | no aplica | mejora | [resolución](./2026-12-04-i1-resolucion.md) |
| DXVK (Vulkan sobre DX11) | manual (instalación retirada) | 1 % Low **−19 %** (IC −20..−18) | no aplica (ACE) | empeora | [dxvk](./2026-12-06-dxvk.md) |

¹ Clave nueva del plan en curso (fase F1b), que permitirá apagar cada función por separado para medirla. Mientras no esté fusionada, estas funciones solo se apagan con el daemon entero.

**Nunca medidas por separado:** compresión de memoria y `DisablePagingExecutive` (cambiaron dentro de [reinicio](./2026-12-06-reinicio.md), junto con otros ajustes), `ApuPowerMode` (`apu_gpu_priority_at_start`), el informe de VRAM (`auto_vram_reporting`), MMCSS, la caché de shaders AMD, UMA boost y el tope de teselación.

## Qué coincide entre Octopath y Endfield

- **Coincide: el aislamiento solo se nota con carga de fondo.** Con Chrome trabajando de fondo, el 1 % Low sube un 30 % en Octopath y un 60 % en Endfield. Sin carga, el FPS medio de los dos queda dentro de ±3 %; el 1 % Low sube un 1,8 % en Octopath y un 2,2 % en Endfield, con intervalos que tocan el 3 %, así que no es concluyente. El efecto viene de quitarle CPU al fondo, no de acelerar el juego.
- **Coincide: la prioridad alta no aporta nada por sí sola.** En Octopath da 0 %. En Endfield el daemon también la sube, a HIGH por ser DX11, pero sin carga no cambia nada.
- **No se puede comparar:**
  - Endfield solo se midió con el daemon entero, porque no hay forma de apagar cada función. Eso es lo que añade F1b.
  - El preset de Unreal, la resolución interna y DXVK no se aplican a Endfield: es Unity, y DXVK está prohibido con anti-cheat.
- **Empeoran en todos los casos medidos:** confinar el juego a menos hilos, `CPMINCORES` y DXVK. Ninguna está activa de fábrica; `CPMINCORES` ya se retiró y la instalación de DXVK también.

## Qué falta (fase F1c)

1. Medir con A/B intercalado ABBA, en Octopath con Chrome de fondo, cada función de fábrica apagada por separado: aislamiento, prioridad, flip model, purga y guardián UMA. Requiere las claves de F1b.
2. Hacer lo mismo en Endfield, con el usuario delante: el anti-cheat impide abrirlo a distancia.
3. Medir las funciones nunca medidas que se puedan apagar sin reiniciar.
4. Marcar como **inestable** cualquier función que en una pasada deje un cuadro de más de 100 ms o un cierre del juego.
