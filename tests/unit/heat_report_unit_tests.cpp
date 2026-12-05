// F3: the heat line of the session report. Counts -> verdict (the Rust rule through the FFI) -> words, and the polling
// rule that turns one PDH reading into counts. Pure: the counters themselves (windows/thermal_counters) are Windows-only.
#include <cstdint>
#include <iostream>
#include <string>

#include "bridge/rust_bridge.h"
#include "model/heat_report.hpp"
#include "../test_support.hpp"

namespace vftest {

namespace {

using vegaflow::AddThermalSample;
using vegaflow::HeatLineText;
using vegaflow::HeatReport;
using vegaflow::HeatVerdict;
using vegaflow::ThermalCounts;
using vegaflow::ThermalReading;

HeatReport FromCounts(const ThermalCounts& c) {
    HeatReport h;
    double fraction = 0.0;
    h.verdict = static_cast<HeatVerdict>(
        vf_rust_thermal_verdict(c.samples, c.passive_limited, c.perf_limited_no_thermal, c.has_thermal_zone, &fraction));
    h.fraction = fraction;
    h.samples = c.samples;
    h.has_thermal_zone = c.has_thermal_zone;
    return h;
}

} // namespace

void Test216() {
    bool ok = true;
    auto expect = [&ok](const std::string& got, const std::string& want, const char* row) {
        if (got != want) {
            std::cout << "  " << row << ": got '" << got << "', want '" << want << "'\n";
            ok = false;
        }
    };

    // Counts -> words, end to end through the Rust rule.
    struct CountsRow {
        const char* name;
        ThermalCounts counts;
        const char* text;
    };
    const CountsRow counts_rows[] = {
        {"no samples", {0, 0, 0, true}, "sin muestras"},
        {"idle", {20, 0, 0, true}, "sin l\u00edmites (20 muestras)"},
        {"half passive", {20, 10, 0, true}, "enfriamiento pasivo en el 50 % de las muestras"},
        {"power cap only", {20, 0, 10, true}, "rendimiento limitado sin calor en el 50 % de las muestras (tope de potencia o bater\u00eda)"},
        {"no samples, no sensor", {0, 0, 0, false}, "sin muestras"},
        {"no sensor", {20, 0, 0, false}, "sin l\u00edmites (20 muestras) (sin sensor t\u00e9rmico)"},
    };
    for (const CountsRow& r : counts_rows) expect(HeatLineText(FromCounts(r.counts)), r.text, r.name);

    // Reading -> counts: a poll that read nothing is not a sample; thermal evidence wins over the performance limit.
    struct ReadingRow {
        const char* name;
        ThermalReading reading;
        uint32_t samples, passive, perf;
    };
    const ReadingRow reading_rows[] = {
        {"nothing answered", {false, 100.0, false, false}, 0, 0, 0},
        {"at rest", {true, 100.0, true, false}, 1, 0, 0},
        {"zone cooling", {true, 100.0, true, true}, 1, 1, 0},
        {"cap, no thermal signal", {true, 80.0, true, false}, 1, 0, 1},
        {"thermal wins over cap", {true, 80.0, true, true}, 1, 1, 0},
        {"zone counter missing", {true, 80.0, false, false}, 1, 0, 1},
    };
    for (const ReadingRow& r : reading_rows) {
        ThermalCounts c;
        AddThermalSample(c, r.reading);
        if (c.samples != r.samples || c.passive_limited != r.passive || c.perf_limited_no_thermal != r.perf) {
            std::cout << "  " << r.name << ": counted " << c.samples << "/" << c.passive_limited << "/" << c.perf_limited_no_thermal << "\n";
            ok = false;
        }
    }

    RecordResult(ok, "Test 216: the heat line says heat, limited without heat, nothing or no data from the counts", "");
}

} // namespace vftest
