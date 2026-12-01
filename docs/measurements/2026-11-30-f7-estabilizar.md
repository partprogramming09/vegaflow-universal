# F7: prueba de paquete, junctions en el instalador y launchers (2026-11-30)

Banco: laptop Ryzen 5 4600H, Windows 11, sesión 1; binario de prueba de `main` más estos cambios. Complementa [`2026-11-30-f6-ipc.md`](2026-11-30-f6-ipc.md).

## 1. Prueba del paquete: 65 de 65 (antes 62 de 63)

| Paso | Comando | Resultado |
|---|---|---|
| Primer intento | `scripts/remote/vfdev package-test` | `62 PASSED, 1 FAILED` (`--elevate --observe ya elevado sí observa`) |
| Causa | el mensaje de fallo ahora lista los procesos vivos | una ventana `--gui-local` que yo dejé abierta tenía el mutex del daemon; el segundo arranque salió con «ya está corriendo». No era del producto |
| Arreglo | `kill-gui`, `gui-mem`, `gui-tray` y `gui` reconocen `--gui-local` | `63 PASSED, 0 FAILED` |
| Prueba nueva 2b (junction dentro) y 2c (la propia carpeta es un junction) | ver abajo | ambas en rojo antes del arreglo; `67 PASSED, 0 FAILED` después |

## 2. Hallazgo: `icacls /T` sigue junctions y `/C` esconde fallos (medido)

Carpeta con `a.txt`, un junction `j` hacia otra carpeta con `secret.txt` y un junction roto `jg`:

| Orden | Qué pasó |
|---|---|
| `icacls <dir> /setowner … /T /C` | procesó `j\secret.txt` (fuera de la carpeta) y `error al procesar 2 archivos`, pero **código 0** |
| lo mismo con `/L` | sigue procesando `j\secret.txt`: `/L` no evita los junctions |
| lo mismo sin `/C` | mismo resultado, pero **código 3**: el fallo se ve |

Camino realista: una carpeta de instalación fuera de Program Files (`-AllowOutsideProgramFiles`) que otra cuenta dejó con un `install.json` falso y un junction; el instalador elevado reseteaba los permisos del destino. El instalador no tenía que volver a dar permisos a nada fuera de su carpeta.
Prueba 2b (`tests/package/package_tests.ps1`): antes del arreglo, la instalación salía con código 0 y el `SDDL` del archivo destino cambiaba; después, la instalación se rechaza («contiene un enlace») y el `SDDL` queda igual.
Segundo caso (prueba 2c, hallazgo del revisor reproducido): si la propia carpeta de instalación era un junction hacia otra con `install.json`, el instalador copiaba el daemon al destino del enlace (`código 0`); ahora se rechaza.
Arreglo: `scripts/package/install.ps1` y `scripts/setup_tasks.ps1` recorren la carpeta sin entrar en enlaces y rechazan cualquiera; `/C` fuera de los `/setowner` y `/reset` para que el control de `$LASTEXITCODE` funcione. `setup_tasks.ps1` solo se comprobó que parsea (toca las tareas del equipo de pruebas y no se ejecutó). `Riesgo: 2 y 5`, commit propio, revisor independiente (Antigravity, 2 hallazgos: el de la raíz se reprodujo y arregló).

**Carrera cerrada (2026-12-01, `2747c2b`):** `scripts/package/protect_tree.ps1` (`Protect-VegaTree`) recorre el árbol con handles abiertos sin seguir enlaces (`FILE_FLAG_OPEN_REPARSE_POINT`, compartir solo lectura/escritura, ruta final igual a la esperada, sin hardlinks) y fija propietario y DACL por el handle, en vez de `icacls /T` por ruta; `install.ps1` lo ejecuta tras verificar su hash. Prueba del paquete en el laptop: 73 de 73 (pruebas 2d: un junction dentro lanza error y su destino no cambia; árbol limpio con propietario Administradores, raíz protegida e hijos heredados). Revisión independiente (Antigravity neon-low): 3 hallazgos; el de los flags de `SetKernelObjectSecurity` se refutó con la propia prueba (la raíz queda protegida y los hijos no). **Límites declarados:** una ruta de instalación de más de 260 caracteres o una ruta UNC hacen fallar el instalador con error, sin tocar nada; un handle que otra cuenta abrió antes del cambio de permisos conserva su acceso; `setup_tasks.ps1` no verifica el hash del helper (confía en el repositorio, como con los demás scripts que copia).

## 3. Sospecha descartada: excepciones C++ en callbacks de Rust

Los 10 callbacks que Rust invoca (`config.cpp`, `profile_reasons.cpp`, `engine_presets.cpp`, `apu_shadow_config.cpp`, `steam_paths.cpp`, `game_launchers.cpp`) son `noexcept` con `try/catch`: nueve vía `RunCallbackGuarded` y uno directo. Hay prueba unitaria con `bad_alloc` (`ffi_callback_guard_unit_tests.cpp`). No se reproduce.

## 4. F5.3 (Epic) y F5.4 (GOG) con datos fabricados en el formato real

No hay juego de Epic ni de GOG en el laptop (el launcher de Epic está instalado, sin manifiestos). Se fabricó: dos `.item` en `ProgramData\Epic\EpicGamesLauncher\Data\Manifests` (uno normal y uno cuyo ejecutable es `EasyAntiCheat_Launcher.exe`), una clave `HKLM\SOFTWARE\WOW6432Node\GOG.com\Games\9999990001`, y carpetas con una copia de `notepad.exe` como juego. Se preguntó al daemon real con `--dry-run --dxvk-remove <carpeta>` (pasa por `SandboxGuard`):

| Carpeta | Sin datos | Con datos |
|---|---|---|
| juego Epic | rechazada (exit 1) | **aceptada** (exit 0) |
| juego GOG | rechazada | **aceptada** |
| juego Epic con anti-cheat | rechazada | **rechazada** |
| carpeta fuera de todo | rechazada | rechazada |

Se borró todo (manifiestos, clave, carpetas y la carpeta `Manifests` vacía que creó el script). **No medido:** un juego real instalado por Epic o GOG (pide una cuenta; bloqueo físico), y la escritura real de DXVK en él.

## Límites de F7

- F5.1 con procesos hijos de otro nombre (ABBA con Slack o Teams) y F5.2 con `llama-bench`: siguen sin medirse (no hay esas aplicaciones ni un modelo local en el laptop; instalarlos no se justifica por una cifra).
- El job de CI `package-test` (ubicado en `.github/workflows/ci.yml`) está validado como YAML y su prueba corre en el laptop, pero **no se ha ejecutado en GitHub**: requiere un push, que no está autorizado.
