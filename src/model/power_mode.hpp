#pragma once
// The effective power mode Windows reports (the Settings "Power mode" slider plus Game Mode), as the words the log, the
// session report and `--doctor` print. Pure: no windows.h, so session/ and the host tests can use it.

namespace vegaflow {

// Values are those of EFFECTIVE_POWER_MODE (V2); -1 means Windows gave no answer (before 1903, or no callback yet).
inline const char* EffectivePowerModeText(int mode) {
    switch (mode) {
    case 0: return "Ahorro de bater\u00eda";
    case 1: return "Mejor bater\u00eda";
    case 2: return "Equilibrado";
    case 3: return "Mejor rendimiento";
    case 4: return "M\u00e1ximo rendimiento";
    case 5: return "Modo juego";
    case 6: return "Realidad mixta";
    case -1: return "no disponible";
    default: return "desconocido";
    }
}

} // namespace vegaflow
