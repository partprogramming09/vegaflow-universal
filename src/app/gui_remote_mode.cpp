#include "app/gui_remote_mode.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "app/doctor_probe.hpp"
#include "ports/text_convert.hpp"
#include "session/doctor.hpp"
#include "session/remote_cache.hpp"
#include "session/welcome.hpp"
#include "ui/app_identity.hpp"
#include "ui/gui_window.hpp"
#include "windows/event_sources.hpp"
#include "windows/ipc_pipe_client.hpp"
#include "windows/safe_file_system.hpp"

namespace vegaflow::app {

namespace {

using session::remote::LinkFailure;
using session::remote::OrderBuild;
using session::remote::RemoteCache;
using session::remote::Snap;

constexpr DWORD kReadTimeoutMs = 3000;
constexpr DWORD kWriteTimeoutMs = 8000; // a purge or a restore may take a while inside the daemon loop
constexpr auto kIdleTick = std::chrono::milliseconds(100);

uint64_t NowMs() { return GetTickCount64(); }

LinkFailure ToFailure(IpcClientError e) {
    switch (e) {
        case IpcClientError::NotRunning: return LinkFailure::NotRunning;
        case IpcClientError::Busy: return LinkFailure::Busy;
        case IpcClientError::AccessDenied: return LinkFailure::AccessDenied;
        case IpcClientError::ServerNotTrusted: return LinkFailure::ServerNotTrusted;
        case IpcClientError::Timeout: return LinkFailure::Timeout;
        case IpcClientError::BadReply: return LinkFailure::BadReply;
        case IpcClientError::Broken: return LinkFailure::Broken;
    }
    return LinkFailure::Broken;
}

std::optional<Snap> SnapOf(ipc::Op op) {
    for (size_t i = 0; i < session::remote::kSnapCount; ++i) {
        if (session::remote::ReadOp(static_cast<Snap>(i)) == op) return static_cast<Snap>(i);
    }
    return std::nullopt;
}

// The ONLY owner of the IpcPipeClient: one thread, one request at a time.
class Transport {
public:
    explicit Transport(RemoteCache& cache) : cache_(cache), thread_([this] { Run(); }) {}
    ~Transport() {
        {
            std::lock_guard<std::mutex> l(m_);
            stop_ = true;
        }
        cv_.notify_all();
        client_.Close(); // bounded by the deadline of a request in flight
        thread_.join();
    }
    void Wake() { cv_.notify_all(); }

private:
    void Run() {
        for (;;) {
            if (Stopping()) return;
            if (auto order = cache_.NextOrder()) {
                SendOrder(*order);
                continue;
            }
            if (auto read = cache_.NextRead(NowMs())) {
                SendRead(*read);
                continue;
            }
            std::unique_lock<std::mutex> l(m_);
            cv_.wait_for(l, kIdleTick, [this] { return stop_; });
        }
    }
    bool Stopping() {
        std::lock_guard<std::mutex> l(m_);
        return stop_;
    }
    void SendOrder(const ipc::Request& req) {
        const IpcResponseResult res = client_.Request(req, kWriteTimeoutMs);
        const uint64_t now = NowMs();
        if (res.ok) {
            cache_.OnLinkUp(now);
            cache_.OnOrderAnswered(req, res.response, now);
        } else {
            cache_.OnOrderFailed(req, ToFailure(res.error), now); // before OnLinkDown: it keeps the sentence in the bar
            cache_.OnLinkDown(ToFailure(res.error), now);
        }
    }
    void SendRead(const ipc::Request& req) {
        const auto snap = SnapOf(req.op);
        const IpcResponseResult res = client_.Request(req, kReadTimeoutMs);
        const uint64_t now = NowMs();
        if (!res.ok) {
            if (snap) cache_.OnReadFailed(*snap);
            cache_.OnLinkDown(ToFailure(res.error), now);
            return;
        }
        cache_.OnLinkUp(now);
        if (!snap) return;
        if (res.response.ok) cache_.StoreRead(*snap, res.response.body, now);
        else cache_.OnReadFailed(*snap);
    }

    RemoteCache& cache_;
    IpcPipeClient client_;
    std::mutex m_;
    std::condition_variable cv_;
    bool stop_ = false;
    std::thread thread_; // last: starts when everything above exists
};

// StatusSnapshot -> GuiDashboardData, field by field. NOT carried by the snapshot, so left at the GuiDashboardData default:
// active_game_path (a machine path, deliberately not sent) and system_info (the Equipo/Requisitos screens' free text; not one
// of the six reads). is_elevated is the DAEMON's elevation: the window itself is never elevated.
GuiDashboardData ToDashboard(const StatusSnapshot& s) {
    GuiDashboardData d;
    d.is_elevated = s.is_elevated;
    d.cpu_summary = s.cpu_summary;
    d.gpu_summary = s.gpu_summary;
    d.physical_cores = s.physical_cores;
    d.logical_processors = s.logical_processors;
    for (const auto& c : s.cpu_sets) d.cpu_sets.push_back({c.id, c.core, c.group});
    d.game_cpu_sets = s.game_cpu_sets;
    d.background_cpu_sets = s.background_cpu_sets;
    d.total_ram_mb = s.total_ram_mb;
    d.free_ram_mb = s.free_ram_mb;
    d.standby_ram_mb = s.standby_ram_mb;
    d.modified_ram_mb = s.modified_ram_mb;
    d.vram_local_used_mb = s.vram_local_used_mb;
    d.vram_local_budget_mb = s.vram_local_budget_mb;
    d.last_purge_before_free_mb = s.last_purge_before_free_mb;
    d.last_purge_after_free_mb = s.last_purge_after_free_mb;
    d.last_trimmed_processes = s.last_trimmed_processes;
    d.noisy_bg_processes_count = s.noisy_bg_processes_count;
    d.isolated_bg_processes_count = s.isolated_bg_processes_count;
    d.mpo_disabled = s.mpo_disabled;
    d.mem_compression_enabled = s.mem_compression_enabled;
    d.has_amd_driver = s.has_amd_driver;
    d.has_power_mode = s.has_power_mode;
    d.amd_shader_cache_forced = s.amd_shader_cache_forced;
    d.game_active = s.game_active;
    d.game_is_foreground = s.game_is_foreground;
    d.active_game_name = s.active_game_name;
    d.active_game_api = s.active_game_api;
    d.active_game_pid = s.active_game_pid;
    d.ecoqos_processes_count = s.ecoqos_processes_count;
    d.io_priority_active = s.io_priority_active;
    d.directflip_active = s.directflip_active;
    d.daemon_private_ws_kb = s.daemon_private_ws_kb;
    d.last_action_status = s.last_action_status;
    d.running_steam_app_id = s.running_steam_app_id;
    d.active_game_engine = s.active_game_engine;
    d.has_steam_games = s.has_steam_games;
    d.restrict_game_cpu_sets = s.restrict_game_cpu_sets;
    d.mmcss_gaming_optimized = s.mmcss_gaming_optimized;
    d.amd_dx11_uma_boost = s.amd_dx11_uma_boost;
    d.win32_priority_separation = s.win32_priority_separation;
    d.apu_gpu_priority_active = s.apu_gpu_priority_active;
    d.kernel_paging_shield_active = s.kernel_paging_shield_active;
    d.amd_tessellation_max = s.amd_tessellation_max;
    d.mmcss_task_active = s.mmcss_task_active;
    d.apu_shadows_active = s.apu_shadows_active;
    d.amd_vram_override_active = s.amd_vram_override_active;
    d.amd_vram_reported_mb = s.amd_vram_reported_mb;
    d.sandbox_violations = s.sandbox_violations;
    d.sandbox_guard_active = s.sandbox_guard_active;
    d.dxgi_pressure_ratio = s.dxgi_pressure_ratio;
    d.dxgi_pressure_threshold = s.dxgi_pressure_threshold;
    d.uma_guard_interventions = s.uma_guard_interventions;
    d.uma_guard_triggered_live = s.uma_guard_triggered_live;
    d.automatic = s.automatic;
    d.uma_guard_enabled = s.uma_guard_enabled;
    return d;
}

// %LOCALAPPDATA%\VegaFlow\welcome.seen: the GUI's own preferences live where this account can write. Empty when unknown.
std::wstring WelcomeMarkPath() {
    wchar_t buf[MAX_PATH] = {};
    const DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return {};
    return std::wstring(buf) + L"\\VegaFlow\\welcome.seen";
}

} // namespace

int RunGuiRemoteMode() {
    HANDLE mutex = CreateMutexW(nullptr, FALSE, kRemoteGuiInstanceMutex);
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND existing = FindWindowW(ui::kWindowClass, nullptr)) {
            PostMessageW(existing, RegisterWindowMessageW(ui::kRestoreWindowMessage), 0, 0);
            SetForegroundWindow(existing);
        }
        std::cout << "[INFO] VegaFlow GUI is already running. Focusing existing window.\n";
        CloseHandle(mutex);
        return 0;
    }

    RemoteCache cache;
    int exit_code = 0;
    {
        Transport transport(cache);
        auto submit = [&](const OrderBuild& order) {
            const std::string text = cache.Submit(order, NowMs()).text;
            transport.Wake();
            return text;
        };
        auto toggle = [&](ipc::SettingId id) {
            if (!cache.HasStatus()) return submit(OrderBuild{std::nullopt, session::remote::kNoConnection});
            return submit(session::remote::BuildToggleFromStatus(id, cache.Status()));
        };
        auto action_of = [](int a, ipc::Action* out) {
            if (a < 0 || a >= ipc::kActionCount) return false;
            *out = static_cast<ipc::Action>(a);
            return true;
        };
        auto exception = [&](const std::string& exe, int action, bool remove) {
            ipc::Action a = ipc::Action::DoNotTouch;
            if (!action_of(action, &a)) return submit(OrderBuild{std::nullopt, "Esa acción no se puede pedir desde la ventana"});
            return submit(session::remote::BuildException(exe, a, remove));
        };
        namespace R = session::remote;

        GuiCallbacks cb;
        cb.on_PollTelemetry = [&]() -> GuiDashboardData {
            const uint64_t now = NowMs();
            cache.NoteUiPoll(Snap::Status, now);
            transport.Wake();
            GuiDashboardData d = cache.HasStatus() ? ToDashboard(cache.Status()) : GuiDashboardData{};
            if (!cache.HasStatus()) d.cpu_summary = d.gpu_summary = "Sin datos: el daemon no está activo";
            d.last_action_status = cache.StatusLine(now);
            return d;
        };
        cb.on_NoteStatus = [&](const std::string& s) { cache.Note(s, NowMs()); };

        // System orders (each answers at once; the real result arrives through the status bar).
        cb.on_PurgeNow = [&] { return submit(R::BuildNoArgs(ipc::Op::PurgeMemory)); };
        cb.on_IsolateBackgroundNow = [&] { return submit(R::BuildNoArgs(ipc::Op::IsolateBackground)); };
        cb.on_RestoreCpuAffinity = [&] { return submit(R::BuildNoArgs(ipc::Op::RestoreAffinity)); };
        cb.on_RestoreAllDefaults = [&] { return submit(R::BuildNoArgs(ipc::Op::GiveBackAll)); };
        cb.on_ToggleMpo = [&] { return toggle(ipc::SettingId::MpoDisabled); };
        cb.on_ToggleMemCompression = [&] { return toggle(ipc::SettingId::MemoryCompressionOff); };
        cb.on_ToggleShaderCache = [&] { return toggle(ipc::SettingId::AmdDriverProfile); };
        cb.on_ToggleVramOverride = [&] { return toggle(ipc::SettingId::VramReporting); };
        cb.on_ToggleMmcssGaming = [&] { return toggle(ipc::SettingId::MmcssGaming); };
        cb.on_ToggleApuPowerMode = [&] { return toggle(ipc::SettingId::PowerProfile); };

        // Ajustes: the daemon built the rows; the inputs callback only marks the screen as open.
        cb.on_PollSettings = [&]() -> SettingsScreenInputs {
            cache.NoteUiPoll(Snap::Settings, NowMs());
            return SettingsScreenInputs{};
        };
        cb.on_PollSettingsModel = [&] { return cache.Settings(); };
        cb.on_SetSetting = [&](const std::string& id, bool on) { return submit(R::BuildSetSetting(id, on)); };

        cb.on_PollHistory = [&] {
            cache.NoteUiPoll(Snap::History, NowMs());
            return cache.History();
        };
        cb.on_UndoChange = [&](uint64_t id) { return submit(R::BuildUndoOne(id)); };

        cb.on_PollConfig = [&] {
            cache.NoteUiPoll(Snap::Config, NowMs());
            return cache.Config();
        };
        cb.on_SetConfigNumber = [&](const std::string& id, const std::string& text) { return submit(R::BuildConfigNumber(id, text)); };
        cb.on_SetConfigToggle = [&](const std::string& id, bool on) { return submit(R::BuildConfigToggle(id, on)); };
        cb.on_ResetConfig = [&] { return submit(R::BuildNoArgs(ipc::Op::FactoryResetConfig)); };

        cb.on_PollPrograms = [&] {
            cache.NoteUiPoll(Snap::Programs, NowMs());
            return cache.Programs();
        };
        cb.on_SetCategoryAction = [&](const std::string& id, int action) { return submit(R::BuildCategoryAction(id, action)); };
        cb.on_AddException = [&](const std::string& exe) { return exception(exe, 0, false); };
        cb.on_SetExceptionAction = [&](const std::string& exe, int action) { return exception(exe, action, false); };
        cb.on_RemoveException = [&](const std::string& exe) { return exception(exe, 0, true); };
        cb.on_AddManualGame = [&](const std::string& exe) { return submit(R::BuildManualGame(exe, false)); };
        cb.on_RemoveManualGame = [&](const std::string& exe) { return submit(R::BuildManualGame(exe, true)); };

        cb.on_PollGames = [&] {
            cache.NoteUiPoll(Snap::Games, NowMs());
            return cache.Games();
        };
        cb.on_RescanSteamLibrary = [&] { return submit(R::BuildGameOrder(ipc::Op::RescanGames, 0)); };
        cb.on_ApplyGameEnginePreset = [&](uint32_t id) { return submit(R::BuildGameOrder(ipc::Op::ApplyEnginePreset, id)); };
        cb.on_RestoreGameEngineConfig = [&](uint32_t id) { return submit(R::BuildGameOrder(ipc::Op::RestoreGame, id)); };
        cb.on_ExcludeGame = [&](uint32_t id) { return submit(R::BuildGameOrder(ipc::Op::ExcludeGame, id)); };
        cb.on_IncludeGame = [&](uint32_t id) { return submit(R::BuildGameOrder(ipc::Op::IncludeGame, id)); };
        cb.on_ToggleGameDxvk = [&](uint32_t id) { return submit(R::BuildGameOrder(ipc::Op::RemoveDxvk, id)); };

        // Local only: nothing here needs the daemon or administrator rights.
        SafeFileSystem file_system;
        const std::wstring welcome_mark = WelcomeMarkPath();
        cb.on_ShouldShowWelcome = [&] { return !welcome_mark.empty() && session::ShouldShowWelcome(file_system, welcome_mark); };
        cb.on_MarkWelcomeSeen = [&] {
            if (!welcome_mark.empty()) session::MarkWelcomeSeen(file_system, welcome_mark);
        };
        cb.on_RunDoctor = [] {
            WindowsDoctorProbe probe;
            return session::ReadDoctorReport(ui::kVersion, probe).text;
        };
        WindowsEventSource wake_source(nullptr);
        cb.on_AttachWake = [&](HWND hwnd, UINT msg) {
            if (!wake_source.EventsActive()) return false;
            wake_source.NotifyWindow(hwnd, msg);
            return true;
        };

        exit_code = GuiWindow::RunGuiLoop(cb);
    } // the transport thread stops here, before the cache and the callbacks it never touches go away

    if (mutex) CloseHandle(mutex);
    return exit_code;
}

} // namespace vegaflow::app
