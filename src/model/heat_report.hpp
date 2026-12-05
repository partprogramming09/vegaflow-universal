#pragma once
// F3: what the session report says about heat. Plain data and words, no windows.h: session/ and the host tests use it.
// The decision (heat, limited without heat, nothing) is policy/thermal.rs; the counters come from windows/thermal_counters.

#include <cmath>
#include <cstdint>
#include <string>

namespace vegaflow {

// What the polling counted in one session (the input of vf_rust_thermal_verdict).
struct ThermalCounts {
    uint32_t samples = 0;
    uint32_t passive_limited = 0;          // firmware cooled passively in the sample
    uint32_t perf_limited_no_thermal = 0;  // CPU below 100 % performance with no thermal signal (power cap, battery)
    bool has_thermal_zone = false;
};

// One poll as read from PDH; the `*_valid` flags say which counters answered.
struct ThermalReading {
    bool processor_valid = false;
    double perf_limit_pct = 100.0;  // \Processor Information(_Total)\% Performance Limit
    bool zone_valid = false;
    bool thermal_signal = false;    // a zone below 100 % passive limit, or a throttle reason
};

// Same values as HeatVerdict in policy/thermal.rs.
enum class HeatVerdict : uint8_t { NoData = 0, None = 1, Heat = 2, PerfLimited = 3 };

struct HeatReport {
    HeatVerdict verdict = HeatVerdict::NoData;
    double fraction = 0.0;  // 0..1: share of samples the verdict rests on
    uint32_t samples = 0;
    bool has_thermal_zone = false;
};

// A poll that read nothing is not a sample. Thermal evidence wins: the performance limit only counts without it.
inline void AddThermalSample(ThermalCounts& c, const ThermalReading& r) {
    if (!r.processor_valid && !r.zone_valid) return;
    ++c.samples;
    if (r.zone_valid && r.thermal_signal) {
        ++c.passive_limited;
    } else if (r.processor_valid && r.perf_limit_pct < 100.0) {
        ++c.perf_limited_no_thermal;
    }
}

// The "Calor:" value of the session report (UTF-8).
inline std::string HeatLineText(const HeatReport& h) {
    const std::string pct = std::to_string(static_cast<int>(std::lround(h.fraction * 100.0)));
    std::string text;
    switch (h.verdict) {
    case HeatVerdict::NoData: text = "sin muestras"; break;
    case HeatVerdict::None: text = "sin l\u00edmites (" + std::to_string(h.samples) + " muestras)"; break;
    case HeatVerdict::Heat: text = "enfriamiento pasivo en el " + pct + " % de las muestras"; break;
    case HeatVerdict::PerfLimited:
        text = "rendimiento limitado sin calor en el " + pct + " % de las muestras (tope de potencia o bater\u00eda)";
        break;
    default: text = "desconocido"; break;
    }
    // No data says nothing about the sensor; only a session that was sampled can lack one.
    if (h.verdict != HeatVerdict::NoData && !h.has_thermal_zone) text += " (sin sensor t\u00e9rmico)";
    return text;
}

} // namespace vegaflow
