#pragma once
// F6.3a-2: the telemetry the GUI shows, as the daemon will send it (GetStatus). Same data fields as the GUI's own
// dashboard struct (src/ui/gui_window.hpp), without anything about layout. The mapping between the two is app/'s job (F6.3c/F6.4).
// session/ cannot include ui/, so the type lives here. Strings are UTF-8 and at most 512 bytes on the wire.
//
// Not carried: active_game_path (a path of the machine; the GUI only needs the name) and the free-text SystemInfoSnapshot
// (a separate, larger structure; the Equipo screen is not a read of F6.3a). See session/snapshots.hpp.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace vegaflow {

struct StatusCpuSet {
    uint32_t id = 0;
    uint32_t core = 0;
    uint32_t group = 0; // processor group
    bool operator==(const StatusCpuSet&) const = default;
};

// What the user must answer on start-up (the GUI's start-up prompts).
struct StartupPending {
    uint32_t unclean_journal_count = 0; // journal entries left by an unclean exit
    bool safe_mode = false;
    bool offer_restore_point = false;
    std::string config_warning; // at most 512 bytes, "" = none
    bool operator==(const StartupPending&) const = default;
};

struct StatusSnapshot {
    bool is_elevated = false;
    std::string cpu_summary;
    std::string gpu_summary;
    uint32_t physical_cores = 0;
    uint32_t logical_processors = 0;
    std::vector<StatusCpuSet> cpu_sets;
    std::vector<uint32_t> game_cpu_sets;
    std::vector<uint32_t> background_cpu_sets;

    uint64_t total_ram_mb = 0;
    uint64_t free_ram_mb = 0;
    uint64_t standby_ram_mb = 0;
    uint64_t modified_ram_mb = 0;
    uint64_t vram_local_used_mb = 0;
    uint64_t vram_local_budget_mb = 0;

    uint64_t last_purge_before_free_mb = 0;
    uint64_t last_purge_after_free_mb = 0;
    uint32_t last_trimmed_processes = 0;
    uint32_t noisy_bg_processes_count = 0;
    uint32_t isolated_bg_processes_count = 0;

    bool mpo_disabled = false;
    bool mem_compression_enabled = false;
    bool has_amd_driver = false;
    bool has_power_mode = false;
    bool amd_shader_cache_forced = false;

    bool game_active = false;
    bool game_is_foreground = false;
    std::string active_game_name;
    std::string active_game_api;
    uint32_t active_game_pid = 0;

    uint32_t ecoqos_processes_count = 0;
    bool io_priority_active = false;
    bool directflip_active = false;

    uint64_t daemon_private_ws_kb = 0;
    std::string last_action_status;

    uint32_t running_steam_app_id = 0;
    std::string active_game_engine;
    bool has_steam_games = false;

    bool restrict_game_cpu_sets = false;
    bool mmcss_gaming_optimized = false;
    bool amd_dx11_uma_boost = false;
    uint32_t win32_priority_separation = 2;
    bool apu_gpu_priority_active = false;

    bool kernel_paging_shield_active = false;
    uint32_t amd_tessellation_max = 16;

    bool mmcss_task_active = false;
    bool apu_shadows_active = false;
    bool amd_vram_override_active = false;
    uint32_t amd_vram_reported_mb = 0;

    size_t sandbox_violations = 0; // on the wire as u64
    bool sandbox_guard_active = true;

    double dxgi_pressure_ratio = 0.0; // on the wire as parts per million (u32), rounded
    double dxgi_pressure_threshold = 0.0;
    uint32_t uma_guard_interventions = 0;
    bool uma_guard_triggered_live = false;
    bool automatic = true;
    bool uma_guard_enabled = true;

    StartupPending startup;
};

} // namespace vegaflow
