#include "app/daemon_control.hpp"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <variant>

#include "bridge/rust_bridge.h"
#include "detect/process_detector.hpp"
#include "optimize/cpu_status_message.hpp"
#include "optimize/dxvk_manager.hpp"
#include "optimize/game_files_adapter.hpp"
#include "optimize/steam/steam_engine_optimizer.hpp"
#include "ports/memory_probe.hpp"
#include "ports/text_convert.hpp"
#include "session/config_actions.hpp"
#include "session/config_screen.hpp"
#include "session/control_surface.hpp"
#include "session/wake_loop.hpp"
#include "session/game_actions.hpp"
#include "session/history_screen.hpp"
#include "session/programs_screen.hpp"
#include "session/restore.hpp"
#include "session/settings_actions.hpp"
#include "session/settings_screen.hpp"
#include "session/snapshots.hpp"
#include "session/startup_recovery.hpp"
#include "windows/change_journal.hpp"
#include "windows/sandbox_guard.hpp"
#include "windows/system_counters.hpp"

namespace vegaflow::app {

namespace {
constexpr auto kTweaksTtl = std::chrono::seconds(2);   // the registry reads behind the settings are not free
constexpr auto kNoisyTtl = std::chrono::seconds(3);    // the process scan, same cadence as the GUI's
}

struct DaemonControl::Impl {
    explicit Impl(DaemonControlDeps deps)
        : d(deps), undo(d.file_system), dxvk(d.file_system), steam(d.file_system, &d.reg), game_files(steam, dxvk) {}

    DaemonControlDeps d;
    WindowsSystemUndo undo;  // the same port Undo and GiveBackAll use; the start-up questions share it
    // The objects behind the Juegos / Ajustes / Configuración screens, built once here for the daemon.
    DxvkManager dxvk;
    SteamEngineOptimizer steam;
    OptimizeGameFiles game_files;
    std::unique_ptr<session::GameActions> games;
    std::unique_ptr<session::SettingsActions> settings;
    std::unique_ptr<session::ConfigActions> config_actions;
    std::unique_ptr<session::StartupRecovery> recovery;
    std::unique_ptr<session::ControlSurface> surface;  // declared last: it references everything above

    SystemGraphicsTweaksState tweaks;
    std::chrono::steady_clock::time_point tweaks_at{};
    bool tweaks_valid = false;
    uint32_t noisy_count = 0;
    std::chrono::steady_clock::time_point noisy_at{};
    bool noisy_valid = false;
    uint32_t isolated_count = 0;
    uint64_t purge_before_mb = 0, purge_after_mb = 0;
    uint32_t trimmed = 0;
    std::string last_status;
    bool refuse_shutdown = false;  // set by the shutdown hook when the order asked to leave everything active

    void Audit(const std::string& line) {
        if (ChangeJournal* j = GetActiveChangeJournal()) j->RecordAuditEvent("IPC", line, "");
    }
    const SystemGraphicsTweaksState& Tweaks(bool fresh = false) {
        const auto now = d.clock.Now();
        if (fresh || !tweaks_valid || now - tweaks_at >= kTweaksTtl) {
            tweaks = d.gfx.QuerySystemGraphicsTweaks();
            tweaks_at = now;
            tweaks_valid = true;
        }
        return tweaks;
    }
    uint32_t Noisy() {
        const auto now = d.clock.Now();
        if (!noisy_valid || now - noisy_at >= kNoisyTtl) {
            noisy_count = d.game_active ? 0 : static_cast<uint32_t>(ProcessDetector::FindBackgroundNoisyProcesses(d.active_game_pid).size());
            noisy_at = now;
            noisy_valid = true;
        }
        return noisy_count;
    }

    StatusSnapshot Status();
    SettingsScreenModel Settings();
    session::HistorySnapshot History(uint64_t since);
    void Purge();
    void Isolate();
    void RestoreAffinity();
    bool Undo(uint64_t id);
    void GiveBackAll();
};

StatusSnapshot DaemonControl::Impl::Status() {
    StatusSnapshot s;
    const auto& hw = d.hw;
    const auto& tw = Tweaks();
    // At rest the read stays RAM-only: the VRAM sample loads DXGI and the graphics driver (+4 MB private) and the daemon must stay
    // under its idle budget, so the window reads the GPU numbers itself (as it does system_info). While a game runs the loop already
    // samples VRAM every cycle, so the full sample costs nothing new.
    auto mem = d.game_active ? d.mem_mgr.SampleTelemetry() : d.mem_mgr.SampleHostTelemetry();
    s.is_elevated = d.priv.is_elevated;
    s.cpu_summary = hw.cpu_topology.brand_string.empty() ? "No se pudo leer" : hw.cpu_topology.brand_string;
    s.gpu_summary = hw.gpu_probe_ok && !hw.primary_gpu.description.empty() ? WideToUtf8(hw.primary_gpu.description) : "No se pudo leer";
    s.physical_cores = hw.cpu_topology.physical_cores;
    s.logical_processors = hw.cpu_topology.logical_processors;
    s.restrict_game_cpu_sets = d.config.restrict_game_cpu_sets;
    {
        auto ordered = hw.cpu_topology.all_cpu_sets;
        std::sort(ordered.begin(), ordered.end(), [](const CpuCoreSetInfo& x, const CpuCoreSetInfo& y) {
            return x.group != y.group ? x.group < y.group : x.logical_processor_index < y.logical_processor_index;
        });
        for (const auto& c : ordered) s.cpu_sets.push_back({c.cpu_set_id, c.core_index, c.group});
    }
    s.game_cpu_sets.assign(hw.cpu_topology.game_optimal_cpu_set_ids.begin(), hw.cpu_topology.game_optimal_cpu_set_ids.end());
    s.background_cpu_sets.assign(hw.cpu_topology.background_cpu_set_ids.begin(), hw.cpu_topology.background_cpu_set_ids.end());

    s.total_ram_mb = mem.total_physical_bytes / (1024 * 1024);
    s.free_ram_mb = mem.free_and_zero_bytes / (1024 * 1024);
    s.standby_ram_mb = mem.standby_bytes / (1024 * 1024);
    s.modified_ram_mb = mem.modified_bytes / (1024 * 1024);
    s.vram_local_used_mb = GpuUsageBytes(mem.vram) / (1024 * 1024);
    s.vram_local_budget_mb = mem.vram.local_budget_bytes / (1024 * 1024);
    s.last_purge_before_free_mb = purge_before_mb;
    s.last_purge_after_free_mb = purge_after_mb;
    s.last_trimmed_processes = trimmed;
    s.noisy_bg_processes_count = Noisy();
    s.isolated_bg_processes_count = std::max(isolated_count, d.cpu_orchestrator.GetIsolatedBackgroundCount());

    s.mpo_disabled = tw.mpo_disabled;
    s.mem_compression_enabled = tw.memory_compression_enabled;
    s.has_amd_driver = d.gfx.AmdDriver() != nullptr;
    s.has_power_mode = d.gfx.PowerMode() != nullptr;
    s.amd_shader_cache_forced = tw.amd_shader_cache_forced;
    s.mmcss_gaming_optimized = tw.mmcss_gaming_optimized;
    s.amd_dx11_uma_boost = tw.amd_dx11_uma_boost;
    s.win32_priority_separation = tw.win32_priority_separation;
    s.apu_gpu_priority_active = tw.apu_power_optimized;
    s.kernel_paging_shield_active = tw.kernel_paging_shield_active;
    s.amd_tessellation_max = tw.amd_tessellation_max > 0 ? tw.amd_tessellation_max : 16;
    s.amd_vram_override_active = tw.amd_vram_override_active;
    s.amd_vram_reported_mb = tw.amd_vram_reported_mb;
    std::string mmcss_cat, mmcss_sfio;
    uint32_t mmcss_clock = 0;
    d.gfx.Mmcss().QueryTaskTweaks(mmcss_cat, mmcss_sfio, mmcss_clock);
    s.mmcss_task_active = mmcss_cat == "High" && mmcss_clock == 10000;
    s.apu_shadows_active = true;

    s.game_active = d.game_active;
    s.game_is_foreground = false;  // the loop does not keep the window handle for the pipe; the GUI client reads its own foreground
    s.active_game_name = WideToUtf8(d.active_game_exe);
    s.active_game_api = d.active_game_api;
    s.active_game_pid = d.active_game_pid;
    s.ecoqos_processes_count = d.game_active ? d.cpu_orchestrator.GetThrottledBackgroundCount() : CountEcoQoSProcesses();
    s.io_priority_active = d.game_active;
    s.directflip_active = d.game_active ? false : CountDirectFlipConfiguredGames() > 0;
    s.daemon_private_ws_kb = MemoryManager::GetCurrentProcessPrivateWorkingSetBytes() / 1024;
    s.last_action_status = last_status;
    s.running_steam_app_id = SteamEngineOptimizer::GetRunningSteamAppId();
    for (const auto& sg : d.steam_games) {
        if (s.running_steam_app_id != 0 && sg.app_id == s.running_steam_app_id) {
            s.active_game_engine = SteamEngineOptimizer::EngineTypeToString(sg.engine);
            break;
        }
    }
    s.has_steam_games = !d.steam_games.empty();
    s.sandbox_violations = SandboxGuard::GetViolationCount();
    s.sandbox_guard_active = true;
    s.dxgi_pressure_ratio = d.mem_mgr.GetLastDxgiPressureRatio();
    s.dxgi_pressure_threshold = vf_rust_vram_pressure_threshold();
    s.uma_guard_interventions = d.mem_mgr.GetUmaGuardInterventionsCount();
    s.uma_guard_triggered_live = d.mem_mgr.IsUmaGuardCurrentlyTriggered();
    s.automatic = !d.safe_mode;
    s.uma_guard_enabled = d.policy.apply_uma_memory_guard && !d.safe_mode;
    s.startup.safe_mode = d.safe_mode;
    s.startup.config_warning = d.store.Report().Warning();
    recovery->Fill(s.startup);
    return s;
}

SettingsScreenModel DaemonControl::Impl::Settings() {
    SettingsScreenInputs in;
    in.device.vendor = d.hw.primary_gpu.vendor;
    in.device.connection = d.hw.primary_gpu.connection;
    in.device.driver_tweaks_allowed = !d.policy.block_driver_tweaks;
    in.tweaks = Tweaks(true);  // a read after a switch must show the new state
    in.memory_guard_active = d.policy.apply_uma_memory_guard && !d.safe_mode;
    in.auto_engine_presets = d.config.auto_engine_presets;
    const uint8_t advice = vf_rust_memory_compression_off_advice(d.hw.total_physical_ram_bytes / (1024ULL * 1024ULL), d.hw.ram_probe_ok);
    in.compression_advice = advice == 0   ? CompressionAdvice::Allowed
                            : advice == 1 ? CompressionAdvice::Discouraged
                                          : CompressionAdvice::Unknown;
    return BuildSettingsScreen(in);
}

session::HistorySnapshot DaemonControl::Impl::History(uint64_t since) {
    session::HistorySnapshot h;
    ChangeJournal* j = GetActiveChangeJournal();
    h.revision = j ? j->Revision() : 0;
    if (since != 0 && since == h.revision) {
        h.modified = false;
        return h;
    }
    h.model = j ? session::BuildHistoryScreen(j->Entries()) : session::BuildHistoryScreen({});
    return h;
}

void DaemonControl::Impl::Purge() {
    auto noisy = ProcessDetector::FindBackgroundNoisyProcesses(d.active_game_pid);
    auto rep = d.mem_mgr.ForcePurgeNow(noisy, false);
    purge_before_mb = rep.free_bytes_before / (1024 * 1024);
    purge_after_mb = rep.free_bytes_after / (1024 * 1024);
    trimmed = rep.trimmed_processes;
    last_status = rep.status_message;
    Audit("Purga de Standby List y recorte de WS ejecutada: " + rep.status_message);
}

void DaemonControl::Impl::Isolate() {
    auto noisy = ProcessDetector::FindBackgroundNoisyProcesses(d.active_game_pid);
    std::vector<ULONG> empty_game_sets;
    auto res = d.cpu_orchestrator.ApplyOptimizations(d.active_game_pid, 0, false, empty_game_sets,
                                                     d.hw.cpu_topology.background_cpu_set_ids, noisy, false);
    isolated_count = res.background_processes_isolated;
    last_status = DescribeBackgroundIsolation(res.background_processes_throttled, res.background_processes_isolated);
    Audit(last_status);
}

void DaemonControl::Impl::RestoreAffinity() {
    d.cpu_orchestrator.RestoreAll(false);
    isolated_count = 0;
    last_status = "Afinidad de procesos y CPU Sets restaurados a valores originales de Windows";
    Audit(last_status);
}

bool DaemonControl::Impl::Undo(uint64_t id) {
    ChangeJournal* j = GetActiveChangeJournal();
    if (!j) return false;
    WindowsSystemUndo undo(d.file_system);
    const auto res = session::UndoOneChange(*j, undo, id);
    tweaks_valid = false;
    last_status = res.message;
    Audit("Historial: " + res.message);
    return res.ok;
}

void DaemonControl::Impl::GiveBackAll() {
    RestoreReport rep{};
    if (ChangeJournal* j = GetActiveChangeJournal()) {
        WindowsSystemUndo undo(d.file_system);
        rep = session::RestoreAllRecordedChanges(*j, undo, false);
    }
    size_t reg_rev = 0, reg_tot = 0;
    settings->ResetAll(&reg_rev, &reg_tot);
    tweaks_valid = false;
    d.cpu_orchestrator.RestoreAll(false);
    isolated_count = 0;
    // Safe mode ends only when everything came back; a partial restore keeps it so the person can retry (as in the GUI).
    // --observe is never undone by a pipe order (security review F6 #3); only the safe mode of abnormal exits ends here.
    d.safe_mode = session::SafeModeAfterGiveBack(d.safe_mode, d.observe_only, session::RestoreAllSucceeded(rep, reg_rev, reg_tot));
    last_status = session::RestoreAllMessage(rep, reg_rev, reg_tot);
    Audit(last_status);
}

DaemonControl::DaemonControl(DaemonControlDeps deps) : impl_(std::make_unique<Impl>(deps)) {
    Impl& m = *impl_;
    auto audit = [&m](const std::string& line) { m.Audit(line); };
    m.games = std::make_unique<session::GameActions>(session::GameActionsDeps{
        m.game_files, m.d.config, m.d.store, m.d.steam_games, m.d.policy,
        []() {
            auto games = SteamEngineOptimizer::ScanSteamLibrary();
            SandboxGuard::ReloadSteamLibraryFolders();  // a library added in Steam becomes writable without a restart
            return games;
        },
        [](const SteamGameEntry& g) { return SteamEngineOptimizer::InspectGameDirectory(g.install_dir, g.app_id, g.name); },
        audit});
    m.settings = std::make_unique<session::SettingsActions>(session::SettingsActionsDeps{
        m.d.gfx, m.d.policy,
        [&m]() { return HardwareProfiler::BuildOptimizationPolicy(m.d.hw, m.d.mem_mgr.SampleTelemetry().vram.local_budget_bytes); },
        audit,
        [&m](bool turn_on) {
            m.d.config.auto_engine_presets = turn_on;
            std::string msg = turn_on ? "Preset de Unreal Engine encendido: se aplicará a los juegos que abras después"
                                      : "Preset de Unreal Engine apagado: los juegos que abras después no se tocan";
            std::string why;
            if (!m.d.store.Save(m.d.config, false, &why)) msg += " (no se guardó en config.json: " + why + ")";
            return msg;
        },
        [&m](bool gpu_priority) {
            m.d.config.apu_gpu_priority_at_start = gpu_priority;
            std::string why;
            return m.d.store.Save(m.d.config, false, &why) ? std::string() : why;
        }});
    m.config_actions = std::make_unique<session::ConfigActions>(m.d.config, m.d.store, m.d.steam_games, audit);

    session::ControlHooks hooks;
    hooks.audit = audit;
    hooks.purge_now = [&m] { m.Purge(); };
    hooks.isolate_background_now = [&m] { m.Isolate(); };
    hooks.restore_cpu_affinity = [&m] { m.RestoreAffinity(); };
    hooks.undo_one = [&m](uint64_t id) { return m.Undo(id); };
    hooks.give_back_all = [&m] { m.GiveBackAll(); };
    hooks.shutdown_daemon = [&m](bool revert_all) {
        if (!revert_all) { m.refuse_shutdown = true; return; }  // Handle turns this into Refused after the bucket and cooldown
        if (m.d.request_shutdown) m.d.request_shutdown();
    };
    // Like the in-process GUI at start-up (main.cpp) but only the baseline (entries and RegBackup records of the earlier session), ExecuteRestorePointOffer.
    m.recovery = std::make_unique<session::StartupRecovery>(
        session::StartupRecoveryDeps{[] { return GetActiveChangeJournal(); }, m.undo, [&m](const std::vector<RegBackupRef>& refs, size_t* reverted, size_t* total) { return m.d.reg.RestoreBackupRecords(refs, reverted, total); },
                                     [&m] { return m.d.reg.ListBackups(); },
                                     [&m](const std::string& line) { m.Audit(line); }},
        m.d.startup_baseline);
    hooks.resolve_pending_journal = [&m](ipc::JournalChoice c) {
        std::string msg;
        const bool ok = m.recovery->Resolve(c, &msg);
        if (ok) m.last_status = msg;
        m.tweaks_valid = false;
        return ok;
    };
    hooks.answer_restore_point_offer = [&m](bool accepted) {
        std::string msg;
        const bool ok = m.recovery->AnswerOffer(accepted, &msg);
        if (ok && !msg.empty()) m.last_status = msg;
        return ok;
    };

    hooks.active_game_exe = [&m] { return m.d.game_active ? WideToUtf8(m.d.active_game_exe) : std::string(); };

    session::ReadSources sources;
    sources.status = [&m] { return m.Status(); };
    sources.settings = [&m] { return m.Settings(); };
    sources.history = [&m](uint64_t since) { return m.History(since); };
    sources.config = [&m] { return session::BuildConfigScreen(m.d.config, m.d.game_active ? m.d.active_game_exe : std::wstring()); };
    sources.programs = [&m] { return session::BuildProgramsScreen(m.d.config); };
    sources.games = [&m] { return m.games->Poll(); };

    m.surface = std::make_unique<session::ControlSurface>(*m.settings, *m.config_actions, *m.games, m.d.config, m.d.clock,
                                                          std::move(hooks), std::move(sources));
}

DaemonControl::~DaemonControl() = default;

ipc::Response DaemonControl::Handle(const ipc::Request& request) {
    Impl& m = *impl_;
    using ipc::Op;
    const bool is_read = request.op == Op::GetStatus || request.op == Op::GetSettings || request.op == Op::GetHistory ||
                         request.op == Op::GetConfig || request.op == Op::GetPrograms || request.op == Op::GetGames;
    m.refuse_shutdown = false;
    ipc::Response r = m.surface->Handle(request);  // the same bucket, cooldown and audit for every order
    if (!is_read) m.tweaks_valid = false;          // a switch may have changed what GetStatus shows
    // "Leave everything active" is closing the GUI without sending anything: a stop that does not revert is refused.
    if (request.op == Op::ShutdownDaemon && r.ok && m.refuse_shutdown) {
        m.refuse_shutdown = false;
        m.Audit("ShutdownDaemon rechazado: dejar todo activo es cerrar la GUI sin enviar nada");
        r.ok = false;
        r.reason = ipc::Reject::Refused;
        r.body.clear();
    }
    return r;
}

void DaemonControl::SetPolicy(const ApuOptimizationPolicy& policy) {
    impl_->games->SetPolicy(policy);
    impl_->settings->SetPolicy(policy);
}

} // namespace vegaflow::app
