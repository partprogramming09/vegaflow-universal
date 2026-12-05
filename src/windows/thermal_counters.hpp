#pragma once
// F3: polls the Windows thermal and CPU-limit counters once per daemon cycle while a game runs, to tell heat from
// other limits in the session report. Read-only; no threads, no callbacks (the daemon loop calls Sample()).

#include "model/heat_report.hpp"

namespace vegaflow {

class ThermalSampler {
public:
    // Opens one PDH query. A missing thermal zone leaves the processor counter alone; with neither, the sampler is inactive.
    ThermalSampler();
    ~ThermalSampler();
    ThermalSampler(const ThermalSampler&) = delete;
    ThermalSampler& operator=(const ThermalSampler&) = delete;

    // Starts a session: zeroes the counts.
    void Reset();
    // One poll; a failed read adds nothing.
    void Sample();
    ThermalCounts Counts() const;
    bool Active() const { return query_ != nullptr; }

private:
    void* query_ = nullptr;         // PDH_HQUERY
    void* perf_limit_ = nullptr;    // PDH_HCOUNTER of % Performance Limit
    void* passive_limit_ = nullptr; // PDH_HCOUNTER of % Passive Limit (wildcard over zones)
    void* throttle_ = nullptr;      // PDH_HCOUNTER of Throttle Reasons (wildcard over zones)
    bool zone_seen_ = false;
    ThermalCounts counts_{};
};

// The daemon's one sampler (created on first use); the GUI never touches it.
ThermalSampler& SessionThermalSampler();

// The verdict of the current session's counts, through policy/thermal.rs.
HeatReport CurrentHeatReport();

} // namespace vegaflow
