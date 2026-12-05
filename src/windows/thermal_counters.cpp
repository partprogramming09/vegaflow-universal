#include "windows/thermal_counters.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>

#include <vector>

#include "bridge/rust_bridge.h"

namespace vegaflow {

namespace {

// PdhAddEnglishCounterW: the localized names of PdhAddCounterW do not match on a Spanish Windows.
constexpr const wchar_t* kPerfLimitPath = L"\\Processor Information(_Total)\\% Performance Limit";
constexpr const wchar_t* kPassiveLimitPath = L"\\Thermal Zone Information(*)\\% Passive Limit";
constexpr const wchar_t* kThrottlePath = L"\\Thermal Zone Information(*)\\Throttle Reasons";

// Measured 2026-12-05 on the test laptop: 100 at rest, 100, 0. Microsoft does not document the Throttle Reasons bits,
// so any non-zero value counts as a thermal reason instead of guessing one bit.
constexpr double kNoLimitPct = 100.0;

bool IsValidStatus(DWORD status) { return status == PDH_CSTATUS_VALID_DATA || status == PDH_CSTATUS_NEW_DATA; }

bool ReadSingle(PDH_HCOUNTER counter, double& out) {
    PDH_FMT_COUNTERVALUE value{};
    if (PdhGetFormattedCounterValue(counter, PDH_FMT_DOUBLE, nullptr, &value) != ERROR_SUCCESS || !IsValidStatus(value.CStatus)) {
        return false;
    }
    out = value.doubleValue;
    return true;
}

// Every valid instance of a wildcard counter; false when none answered (no such zone).
bool ReadInstances(PDH_HCOUNTER counter, std::vector<double>& out) {
    DWORD bytes = 0;
    DWORD items = 0;
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &items, nullptr) != static_cast<PDH_STATUS>(PDH_MORE_DATA) ||
        bytes == 0) {
        return false;
    }
    std::vector<unsigned char> buffer(bytes);
    auto* array = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buffer.data());
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE, &bytes, &items, array) != ERROR_SUCCESS) return false;
    for (DWORD i = 0; i < items; ++i) {
        if (IsValidStatus(array[i].FmtValue.CStatus)) out.push_back(array[i].FmtValue.doubleValue);
    }
    return !out.empty();
}

} // namespace

ThermalSampler::ThermalSampler() {
    PDH_HQUERY query = nullptr;
    if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS) return;
    PDH_HCOUNTER perf = nullptr;
    PDH_HCOUNTER passive = nullptr;
    PDH_HCOUNTER throttle = nullptr;
    if (PdhAddEnglishCounterW(query, kPerfLimitPath, 0, &perf) != ERROR_SUCCESS) perf = nullptr;
    if (PdhAddEnglishCounterW(query, kPassiveLimitPath, 0, &passive) != ERROR_SUCCESS) passive = nullptr;
    if (PdhAddEnglishCounterW(query, kThrottlePath, 0, &throttle) != ERROR_SUCCESS) throttle = nullptr;
    if (!perf && !passive && !throttle) {
        PdhCloseQuery(query);
        return;
    }
    query_ = query;
    perf_limit_ = perf;
    passive_limit_ = passive;
    throttle_ = throttle;
}

ThermalSampler::~ThermalSampler() {
    if (query_) PdhCloseQuery(static_cast<PDH_HQUERY>(query_));
}

void ThermalSampler::Reset() {
    counts_ = ThermalCounts{};
    zone_seen_ = false;
}

void ThermalSampler::Sample() {
    if (!query_ || PdhCollectQueryData(static_cast<PDH_HQUERY>(query_)) != ERROR_SUCCESS) return;

    ThermalReading reading{};
    double value = kNoLimitPct;
    if (perf_limit_ && ReadSingle(static_cast<PDH_HCOUNTER>(perf_limit_), value)) {
        reading.processor_valid = true;
        reading.perf_limit_pct = value;
    }
    std::vector<double> zones;
    if (passive_limit_ && ReadInstances(static_cast<PDH_HCOUNTER>(passive_limit_), zones)) {
        reading.zone_valid = true;
        for (double v : zones) {
            if (v < kNoLimitPct) reading.thermal_signal = true;
        }
    }
    zones.clear();
    if (throttle_ && ReadInstances(static_cast<PDH_HCOUNTER>(throttle_), zones)) {
        reading.zone_valid = true;
        for (double v : zones) {
            if (v != 0.0) reading.thermal_signal = true;
        }
    }
    if (reading.zone_valid) zone_seen_ = true;
    AddThermalSample(counts_, reading);
}

ThermalCounts ThermalSampler::Counts() const {
    ThermalCounts out = counts_;
    out.has_thermal_zone = zone_seen_;
    return out;
}

ThermalSampler& SessionThermalSampler() {
    static ThermalSampler sampler;
    return sampler;
}

HeatReport CurrentHeatReport() {
    const ThermalCounts c = SessionThermalSampler().Counts();
    HeatReport report{};
    report.samples = c.samples;
    report.has_thermal_zone = c.has_thermal_zone;
    double fraction = 0.0;
    const uint8_t verdict =
        vf_rust_thermal_verdict(c.samples, c.passive_limited, c.perf_limited_no_thermal, c.has_thermal_zone, &fraction);
    report.verdict = verdict <= static_cast<uint8_t>(HeatVerdict::PerfLimited) ? static_cast<HeatVerdict>(verdict) : HeatVerdict::NoData;
    report.fraction = fraction;
    return report;
}

} // namespace vegaflow
