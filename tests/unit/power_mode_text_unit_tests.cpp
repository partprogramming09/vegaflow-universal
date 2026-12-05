// EffectivePowerModeText: the words for the EFFECTIVE_POWER_MODE number (a pure function; the watch itself is Windows-only).
#include <cstring>
#include <iostream>

#include "model/power_mode.hpp"
#include "../test_support.hpp"

namespace vftest {

void Test215() {
    struct Row {
        int mode;
        const char* text;
    };
    const Row rows[] = {
        {-1, "no disponible"},
        {0, "Ahorro de batería"},
        {1, "Mejor batería"},
        {2, "Equilibrado"},
        {3, "Mejor rendimiento"},
        {4, "Máximo rendimiento"},
        {5, "Modo juego"},
        {6, "Realidad mixta"},
        {7, "desconocido"},
        {99, "desconocido"},
    };
    bool ok = true;
    for (const Row& r : rows) {
        if (std::strcmp(vegaflow::EffectivePowerModeText(r.mode), r.text) != 0) {
            std::cout << "  mode " << r.mode << " gave '" << vegaflow::EffectivePowerModeText(r.mode) << "'\n";
            ok = false;
        }
    }
    RecordResult(ok, "Test 215: EffectivePowerModeText names -1, 0..6 and treats the rest as unknown", "");
}

} // namespace vftest
