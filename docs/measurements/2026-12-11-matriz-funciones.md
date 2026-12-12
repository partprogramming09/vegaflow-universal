# Qué hace cada función de VegaFlow a los FPS (2026-12-11)

> **Note:** this dated report is kept in Spanish, as it was recorded. Use your browser's translator to read it in another language; the living summary in English is [Verification status](./verification-status.md).

**Lector:** quien quiera saber, función por función, cuáles mejoran los FPS en el laptop de pruebas (Ryzen 5 4600H + Vega 6), cuáles los empeoran, cuáles dan igual y cuáles no se han medido nunca.

**En una línea:** con carga de fondo, lo que sube los FPS es aislar los procesos de fondo: medido solo, sin el resto del daemon, sube un 80 % el 1 % Low de Octopath con Chrome (F1c); con el daemon entero, +60 % en Endfield. Sin carga, el daemon no cambia nada que se pueda medir. En Octopath suben los recortes visuales de Unreal y la resolución interna al 85 %. Confinar el juego a menos hilos y DXVK los bajan. La purga de memoria y el flip model, medidos solos, dan igual; la prioridad, el plan APU y el guardián UMA salieron no concluyentes y se repiten con capturas más largas.

![Efecto de cada función medida: el aislamiento con carga (+30 %, +80 % solo y +114 %), los recortes de Unreal (+38 %), la resolución al 85 % (+24 %) y el daemon con Chrome en Endfield (+60 %) suben; CPMINCORES (−21 %), confinar el juego (−19 %) y DXVK (−19 %) bajan; el resto da igual o no es concluyente](img/matriz-funciones.png)
> Gráfico generado con `python3 scripts/charts/measurement_charts.py` a partir de [`assets/2026-12-11-matriz-funciones/matriz.csv`](./assets/2026-12-11-matriz-funciones/matriz.csv).

## Qué es este informe

- **Reúne lo ya medido y añade una medición nueva.** Casi todas las filas copian cifras de los informes fechados de esta carpeta, y cada una cita el suyo. Las filas marcadas «F1c» salen de la medición por función de este informe (sección [Medición F1c](#medicion-f1c-cada-funcion-sola-en-octopath-con-chrome)).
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
| Aislamiento de procesos de fondo | sí (`background_isolation`¹) | F1c, sola: 1 % Low **+79,9 %** con Chrome (IC 72,8..86,2); 1 % Low **+30 %** con 4 workers de Chrome; +1,8 % sin carga (IC −0,1..3,5) | daemon entero: 1 % Low **+60,3 %** con Chrome (IC 58,2..62,4); sin carga, FPS +0,2 % y 1 % Low +2,2 % (IC 0,2..4,4) | **mejora con carga**, igual sin ella | [diagnóstico](./2026-11-09-diagnostico-laptop.md), [f2-4](./2026-11-22-octopath-f2-4.md), [Endfield](./2026-12-11-endfield.md) |
| Ídem en drawstress (sintético) | sí | FPS **+114 %** con 6 workers | — | mejora | [ab-daemon](./2026-11-ab-daemon.md) |
| E/S muy baja al fondo | sí (`background_isolation`¹) | 0 % con un lector de disco de fondo | — | igual | [i2-disco](./2026-12-05-i2-disco-fondo.md) |
| Prioridad alta del juego | sí (`game_priority_boost`¹) | 0 % sin carga; F1c, con Chrome: FPS +0,1 %, 1 % Low −5,8 % (IC −11,2..0,3) | incluida en el daemon entero, sin medir aparte | igual sin carga; no concluyente con carga | [diagnóstico](./2026-11-09-diagnostico-laptop.md) |
| Purga de standby y recorte | sí (`memory_purge`¹) | F1c: 1 % Low +0,1 % (IC −1,7..2,0); antes −0,16 %, con 2 cuadros de 62 ms | — | igual | [purga](./2026-12-06-purga-standby.md), F1c |
| Flip model (SwapEffectUpgrade) | sí (`flip_model_upgrade`¹) | F1c: 1 % Low −0,2 % (IC −2,1..1,6) | — | igual | F1c |
| Guardián de memoria UMA | según dispositivo (`uma_memory_guard`¹) | F1c: FPS +0,0 %, 1 % Low −3,9 % (IC −11,8..1,5); un cuadro de 185 ms con el guardián encendido | — | no concluyente (candidato a inestable) | F1c |
| Win32PrioritySeparation | no (`auto_priority_separation`) | drawstress: +1 % | — | igual | [ab-daemon](./2026-11-ab-daemon.md) |
| Plan de energía APU | no (`auto_power_profile`) | drawstress: +1 %; F1c en Octopath: FPS +0,1 %, 1 % Low +5,6 % (IC −1,3..16,3) | — | igual en drawstress; no concluyente en Octopath | [ab-daemon](./2026-11-ab-daemon.md), F1c |
| `CPMINCORES=100` | retirado | drawstress: **−21 %** | — | empeora | [ab-daemon](./2026-11-ab-daemon.md) |
| Confinar el juego a 8 de 12 hilos | no (`restrict_game_cpu_sets`) | drawstress: **−18,9 %** | — | empeora | [ab-daemon](./2026-11-ab-daemon.md) |
| GameDVR apagado | no (`auto_game_dvr_off`) | +0,2 % | — | igual | [juegos reales](./2026-11-juegos-reales.md) |
| MPO apagado | manual | 1 % Low +0,98 % (IC −1,2..3,9) | — | no concluyente | [reinicio](./2026-12-06-reinicio.md) |
| FSE (pantalla completa) | manual | 0 % | — | igual | [fse](./2026-11-20-fse-octopath.md) |
| Preset Unreal: recortes visuales | no (`auto_engine_presets`) | 1 % Low **+38,4 %** (IC 33,0..43,5) | no aplica (Unity) | mejora | [recortes](./2026-12-05-recortes-niveles.md) |
| Preset Unreal: streaming y AsyncCompute | no (`auto_engine_presets`) | −0,26 % | no aplica | igual | [f2-4](./2026-11-22-octopath-f2-4.md) |
| Resolución interna al 85 % (FXAA) | no (`unreal_internal_resolution`) | FPS **+24 %** | no aplica | mejora | [resolución](./2026-12-04-i1-resolucion.md) |
| DXVK (Vulkan sobre DX11) | manual (instalación retirada) | 1 % Low **−19 %** (IC −20..−18) | no aplica (ACE) | empeora | [dxvk](./2026-12-06-dxvk.md) |

¹ Clave añadida en la fase F1b (PR #62): apaga cada función por separado para medirla sin tocar el resto del daemon.

**Nunca medidas por separado:** compresión de memoria y `DisablePagingExecutive` (cambiaron dentro de [reinicio](./2026-12-06-reinicio.md), junto con otros ajustes), `ApuPowerMode` (`apu_gpu_priority_at_start`), el informe de VRAM (`auto_vram_reporting`), MMCSS, la caché de shaders AMD, UMA boost y el tope de teselación.

## Qué coincide entre Octopath y Endfield

- **Coincide: el aislamiento solo se nota con carga de fondo.** Con Chrome trabajando de fondo, el 1 % Low sube un 30 % en Octopath y un 60 % en Endfield; medido solo (F1c), el aislamiento sube un 80 % el 1 % Low de Octopath, así que es la función con mayor efecto medido sola (las cargas difieren, así que el +80 % no se compara con el +30 %). Sin carga, el FPS medio de los dos queda dentro de ±3 %; el 1 % Low sube un 1,8 % en Octopath y un 2,2 % en Endfield, con intervalos que tocan el 3 %, así que no es concluyente. El efecto viene de quitarle CPU al fondo, no de acelerar el juego.
- **Coincide: la prioridad alta no aporta nada por sí sola.** En Octopath da 0 % sin carga, y con Chrome (F1c) no mueve el FPS medio (+0,1 %); su 1 % Low (−5,8 %) no es concluyente. En Endfield el daemon también la sube, a HIGH por ser DX11, pero sin carga no cambia nada.
- **No se puede comparar:**
  - Endfield solo se midió con el daemon entero. Las claves de F1b ya permiten apagar cada función, pero medirlo exige abrir el juego con el usuario delante (anti-cheat ACE).
  - El preset de Unreal, la resolución interna y DXVK no se aplican a Endfield: es Unity, y DXVK está prohibido con anti-cheat.
- **Empeoran en todos los casos medidos:** confinar el juego a menos hilos, `CPMINCORES` y DXVK. Ninguna está activa de fábrica; `CPMINCORES` ya se retiró y la instalación de DXVK también.

## Medición F1c: cada función sola en Octopath con Chrome

**Qué trata de comprobar:** cuánto aporta cada función de fábrica por sí sola, apagándola con su clave de F1b y dejando todo lo demás igual.

**Método (2026-12-11, 19:39–21:37):**
1. Octopath Traveler II abierto en el escritorio (sesión 1), la misma escena, con Chrome cargando el fondo.
2. Para cada función, dos configuraciones del daemon: **A**, la de fábrica, y **B**, la misma con esa función cambiada. En el aislamiento, A y B llevan también la purga y el guardián UMA apagados, para que no se mezclen; el plan APU está apagado de fábrica, así que en su caso el lado encendido es B.
3. A/B intercalado ABBA con `scripts/ab_loop_task.ps1` (modo ConfigA/ConfigB, PR #63): 6 capturas de 60 s por lado, PresentMon, sin los 5 primeros segundos de cada una.
4. Efecto = función encendida frente a apagada, en el 1 % Low agrupado, con IC95 por bootstrap de bloques de 1 s (`scripts/remote/vfframes.py`).

| Función | FPS medio | 1 % Low (apagada → encendida) | IC95 del 1 % Low | Veredicto | Cuadro más lento, apagada / encendida |
|---|---|---|---|---|---|
| Aislamiento (`background_isolation`) | 14,1 → 26,1 (**+85,2 %**) | 11,55 → 20,78 (**+79,9 %**) | +72,8..+86,2 | **mejora** | 94 / 61 ms |
| Prioridad (`game_priority_boost`) | +0,1 % | 22,03 → 20,75 (−5,8 %) | −11,2..+0,3 | no concluyente | 54 / 63 ms |
| Plan APU (`auto_power_profile`) | +0,1 % | 20,76 → 21,92 (+5,6 %) | −1,3..+16,3 | no concluyente | 151 / 54 ms |
| Purga (`memory_purge`) | −0,4 % | +0,1 % | −1,7..+2,0 | **igual** | 53 / 57 ms |
| Guardián UMA (`uma_memory_guard`) | +0,0 % | 21,90 → 21,04 (−3,9 %) | −11,8..+1,5 | no concluyente (candidato a inestable) | 54 / 185 ms |
| Flip model (`flip_model_upgrade`) | +0,5 % | −0,2 % | −2,1..+1,6 | **igual** | 52 / 57 ms |

Datos por captura: [`assets/2026-12-11-matriz-funciones/f1c-octopath.csv`](./assets/2026-12-11-matriz-funciones/f1c-octopath.csv).

**Cómo leerlo:**
- El aislamiento es la única función que mueve los FPS con carga: casi duplica el FPS medio y sube un 80 % el 1 % Low.
- Prioridad, plan APU y guardián UMA no cambian el FPS medio (±0,1 %), y su 1 % Low tiene intervalos que cruzan el cero y el ±3 %.
- Las seis comparaciones usan capturas de 60 s (55 s sin el calentamiento), por debajo de los 120 s que `vfframes.py` pide para dar el 1 % Low por firme. El +80 % del aislamiento no depende de ello. Los tres no concluyentes se repitieron con capturas de 120 s (sección siguiente); purga y flip no, porque su intervalo ya cabía dentro de ±3 %.
- **Cuadros de más de 100 ms:** hubo dos, los dos con la configuración de fábrica.
  - 151 ms en la comparación del plan APU, con el plan **apagado**: no se le puede atribuir al plan.
  - 185 ms en la comparación del guardián UMA, con el guardián **encendido** (de fábrica). Por la regla del punto 5 de «Qué falta», el guardián UMA es **candidato a inestable**. Es un solo cuadro en 6 capturas, así que no basta para marcarlo: se confirma o se descarta en la repetición de 120 s.

## Medición F1c a 120 s: prioridad, plan APU y guardián UMA

**Qué trata de comprobar:** si las tres funciones no concluyentes a 60 s cambian el 1 % Low cuando las capturas duran el doble, y si vuelve el cuadro de 185 ms del guardián UMA.

**Método (2026-12-12, 12:42–13:50):** el mismo de F1c, con estos cambios:
1. 4 capturas de 120 s por lado (115 s sin los 5 primeros) y una de calentamiento descartada.
2. Purga y flip no se repitieron: a 60 s su intervalo ya cabía entero dentro de ±3 %.
3. Antes de empezar se paró el VegaFlow instalado, para que solo actuara el daemon de prueba.
4. El `ab_profile.ps1` del laptop todavía devolvía el plan de energía «equilibrado» al parar el daemon tras cada captura (se quitó después, en `bde0d64`). Las dos ramas parten así del mismo plan; en el plan APU, la rama encendida mide su perfil frente a «equilibrado», no frente al plan que fija G-Helper.

| Función | FPS medio | 1 % Low (apagada → encendida) | IC95 del 1 % Low | Veredicto | Cuadro más lento, apagada / encendida |
|---|---|---|---|---|---|
| Prioridad (`game_priority_boost`) | +0,6 % | 22,33 → 22,53 (+0,9 %) | −0,8..+2,6 | **igual** | 53 / 51 ms |
| Plan APU (`auto_power_profile`) | −0,3 % | 21,68 → 21,99 (+1,4 %) | −2,1..+4,8 | no concluyente | 58 / 64 ms |
| Guardián UMA (`uma_memory_guard`) | −0,4 % | 21,92 → 21,54 (−1,7 %) | −3,6..+0,3 | no concluyente (rozando «igual») | 55 / 59 ms |

Datos por captura: [`assets/2026-12-11-matriz-funciones/f1c120-octopath.csv`](./assets/2026-12-11-matriz-funciones/f1c120-octopath.csv).

**Cómo leerlo:**
- Con capturas largas el ruido baja a menos de la mitad: los intervalos pasan de unos 12–18 puntos de ancho a 3–7.
- **Prioridad:** el −5,8 % de 60 s era ruido; a 120 s es «igual».
- **Plan APU:** el efecto se encoge de +5,6 % a +1,4 % y el intervalo todavía toca +4,8 %; si ayuda, es poco.
- **Guardián UMA:** el efecto se encoge de −3,9 % a −1,7 % y el intervalo solo se sale de ±3 % por 0,6 puntos; si perjudica, es poco.
- **Inestable:** ningún cuadro pasó de 100 ms (el más lento, 64 ms), y el registro de Windows de esas 4 horas no tiene cierres de aplicaciones, reinicios del driver de GPU ni fallos del sistema (trabajo `events`, 0 eventos). El guardián UMA **deja de ser candidato a inestable**: el cuadro de 185 ms no volvió.
- `vfframes.py` marca «no cuenta» en las tres porque pide 120 s después de quitar el calentamiento y estas tienen 115 s; el veredicto de la tabla aplica la regla de esta matriz (IC95 frente a ±3 %).

## Qué falta

1. ~~Repetir prioridad, plan APU y guardián UMA con capturas de 120 s~~ (hecho 2026-12-12: prioridad «igual»; plan APU y guardián UMA, efecto de menos de ±5 %). Para cerrar esos dos haría falta una tanda más larga (6+6 × 180 s); no vale la pena salvo que se vaya a cambiar su valor de fábrica.
2. Medir juntas las funciones que mejoran, frente a la configuración de fábrica.
3. Hacer lo mismo en Endfield, con el usuario delante: el anti-cheat impide abrirlo a distancia.
4. Medir las funciones que necesitan reinicio (MPO, `DisablePagingExecutive`, `auto_priority_separation`, la caché de shaders) y las nunca medidas.
5. Marcar como **inestable** cualquier función que en una pasada deje un cuadro de más de 100 ms o un cierre del juego.
