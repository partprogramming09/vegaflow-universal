// The status line after "isolate background now": it counts the processes put in EcoQoS and the ones moved to
// secondary cores separately (before, it reported only the second and said "0" while 13 processes were throttled).

#include <cstdio>
#include <string>

#include "optimize/cpu_status_message.hpp"
#include "../test_support.hpp"

namespace vftest {

void Test206() {
    struct Row { const char* name; uint32_t throttled, isolated; const char* expected; };
    const Row rows[] = {
        {"nothing changed", 0, 0, "Aislamiento de procesos de fondo ejecutado: ningún proceso de fondo cambió"},
        {"EcoQoS only (laptop 2026-12-04)", 13, 0,
         "Aislamiento de procesos de fondo ejecutado: 13 procesos en modo ahorro (EcoQoS), 0 movidos a núcleos secundarios"},
        {"one of each", 1, 1,
         "Aislamiento de procesos de fondo ejecutado: 1 proceso en modo ahorro (EcoQoS), 1 movido a núcleos secundarios"},
        {"both", 5, 3,
         "Aislamiento de procesos de fondo ejecutado: 5 procesos en modo ahorro (EcoQoS), 3 movidos a núcleos secundarios"},
    };
    bool ok = true;
    for (const Row& r : rows) {
        const std::string got = vegaflow::DescribeBackgroundIsolation(r.throttled, r.isolated);
        if (got != r.expected) { ok = false; std::fprintf(stderr, "  Test 206 row failed: %s -> %s\n", r.name, got.c_str()); }
    }
    RecordResult(ok, "Test 206: the isolation status counts EcoQoS and secondary-core processes separately");
}

} // namespace vftest
