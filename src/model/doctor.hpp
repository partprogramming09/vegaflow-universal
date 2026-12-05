#pragma once
// What `--doctor` reads about the machine, as plain data (the probe fills it, session/doctor builds the report from it).

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace vegaflow {

struct DoctorDisk {
    std::string label; // "System drive", "Game drive"
    std::string path;
    bool probed = false; // false when the Windows call failed
    uint64_t free_bytes = 0;
    uint64_t total_bytes = 0;
};

struct DoctorCacheDir {
    std::string path;
    uint64_t bytes = 0;
    uint32_t files = 0;
    bool exists = false;
};

// The main monitor: what it runs at now and the best it offers at that same resolution.
struct DoctorDisplay {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t current_hz = 0;
    uint32_t max_hz = 0; // at width x height; 0 when the mode list could not be read
};

// The machine facts of `--doctor` (read-only). A fact that could not be read is nullopt: the report says "unknown",
// never a guess.
struct DoctorMachine {
    std::optional<uint32_t> memory_modules; // populated DIMM slots
    std::optional<DoctorDisplay> display;   // the primary monitor
    std::optional<bool> hags;               // Hardware-accelerated GPU scheduling
    std::optional<bool> hvci;               // Memory integrity (hypervisor-enforced code integrity)
    // Enabled Vulkan implicit layers whose .json is gone (UTF-8 paths); nullopt when the registry could not be read.
    std::optional<std::vector<std::string>> orphan_vulkan_layers;
    // EFFECTIVE_POWER_MODE (words: model/power_mode.hpp); -1 when Windows gave no answer.
    int effective_power_mode = -1;
};

} // namespace vegaflow
