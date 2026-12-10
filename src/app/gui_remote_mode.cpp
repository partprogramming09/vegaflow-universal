#include "app/gui_remote_mode.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "app/doctor_probe.hpp"
#include "app/idle_vram_rule.hpp"
#include "ports/text_convert.hpp"
#include "session/doctor.hpp"
#include "app/system_reads.hpp"
#include "session/gui_prefs.hpp"
#include "session/remote_cache.hpp"
#include "session/remote_dashboard.hpp"
#include "session/remote_lifecycle.hpp"
#include "session/system_info.hpp"
#include "session/welcome.hpp"
#include "ui/app_identity.hpp"
#include "ui/gui_window.hpp"
#include "windows/daemon_launcher.hpp"
#include "windows/event_sources.hpp"
#include "windows/ipc_pipe_client.hpp"
#include "windows/safe_file_system.hpp"

namespace vegaflow::app {

namespace {

using session::remote::LinkFailure;
using session::remote::OrderBuild;
using session::remote::RemoteCache;
using session::remote::Snap;
using session::remote::SnapOf;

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

// Everything the transport thread touches lives here, behind a shared_ptr that the thread itself holds: if the window closes while a
// request is still waiting for its deadline, the thread is let go (detached) and keeps this alive on its own; nothing of the window
// (callbacks, UI state) is reachable from it.
struct TransportShared {
    RemoteCache cache;
    IpcPipeClient client; // the ONLY owner of the client: one thread, one request at a time
    std::mutex m;
    std::condition_variable cv;           // only "the thread ended" (done); the idle wait is `idle`
    session::remote::IdleWait idle;       // Wake() from the window / Stop() from the destructor end the transport's idle wait
    bool stop = false;
    bool done = false;
    std::atomic<bool> busy{false}; // the transport thread holds an order it has taken and not answered yet
};

void TransportRun(const std::shared_ptr<TransportShared>& sh) {
    auto stopping = [&] {
        std::lock_guard<std::mutex> l(sh->m);
        return sh->stop;
    };
    // The pace of the write orders (see OrderPacer) and the one order that got LimitReached and is asked again once, later.
    session::remote::OrderPacer pacer;
    session::remote::LimitRetryHold retry;
    auto finish_order = [&](const ipc::Request& req, const ipc::Response& rsp) {
        const uint64_t now = NowMs();
        sh->cache.OnLinkUp(now);
        sh->cache.OnOrderAnswered(req, rsp, now);
    };
    // Waits (in short steps, so a stop is heard) until `op` may leave; false when the transport was told to stop meanwhile.
    auto wait_for_pace = [&](ipc::Op op) {
        for (;;) {
            if (stopping()) return false;
            const uint64_t delay = pacer.DelayMs(op, NowMs());
            if (delay == 0) return true;
            sh->idle.Wait(std::chrono::milliseconds(std::min<uint64_t>(delay, 20)));
        }
    };
    auto send_order = [&](const ipc::Request& req, bool retried) {
        if (!wait_for_pace(req.op)) { // closing: the order was taken but never sent
            sh->cache.OnOrderFailed(req, LinkFailure::NotRunning, NowMs());
            return;
        }
        const IpcResponseResult res = sh->client.Request(req, kWriteTimeoutMs);
        const uint64_t now = NowMs();
        pacer.OnSent(req.op, now);
        if (res.ok) {
            if (session::remote::OrderPacer::ShouldRetry(res.response, retried)) {
                retry.Hold(req, res.response, now + session::remote::kLimitRetryMs); // not answered yet: its in-flight bit stays
                return;
            }
            finish_order(req, res.response);
        } else {
            // One step: the "may have been applied" text (outranks the banner) and the link loss, never one without the other.
            sh->cache.OnOrderLost(req, ToFailure(res.error), now);
        }
    };
    auto send_read = [&](const ipc::Request& req) {
        const auto snap = SnapOf(req.op);
        const IpcResponseResult res = sh->client.Request(req, kReadTimeoutMs);
        const uint64_t now = NowMs();
        if (!res.ok) {
            if (snap) sh->cache.OnReadFailed(*snap, session::remote::ReadFailure::NoAnswer, now);
            sh->cache.OnLinkDown(ToFailure(res.error), now);
            return;
        }
        sh->cache.OnLinkUp(now);
        if (!snap) return;
        // A refused read (Refused, LimitReached...) waits before it is asked again; a body that does not decode is retried by StoreRead itself.
        if (res.response.ok) sh->cache.StoreRead(*snap, res.response.body, now);
        else sh->cache.OnReadFailed(*snap, session::remote::ReadFailure::Refused, now);
    };
    while (!stopping()) {
        sh->busy = true; // set BEFORE taking the order: a closing window that sees "queue empty, not busy" has nothing in flight
        if (auto again = retry.TakeDue(NowMs())) {
            send_order(again->req, true);
            sh->busy = retry.Pending();
            continue;
        }
        // While a retry waits, no other order leaves the queue (it would overwrite the held one).
        if (retry.CanTakeOrder()) if (auto order = sh->cache.NextOrder()) {
            send_order(*order, false);
            sh->busy = retry.Pending(); // a retry waiting for its turn is still an order in flight
            continue;
        }
        sh->busy = retry.Pending();
        if (auto read = sh->cache.NextRead(NowMs())) {
            send_read(*read);
            continue;
        }
        sh->idle.Wait(kIdleTick);
    }
    if (auto held = retry.Drain()) finish_order(held->req, held->last); // closing with a retry pending: answered with what the daemon said
    std::lock_guard<std::mutex> l(sh->m);
    sh->done = true;
    sh->cv.notify_all();
}

class Transport {
public:
    explicit Transport(std::shared_ptr<TransportShared> sh) : sh_(std::move(sh)) {
        std::shared_ptr<TransportShared> mine = sh_;
        thread_ = std::thread([mine] { TransportRun(mine); });
    }
    // The window thread never waits for the pipe: ask the thread to stop, give it kShutdownJoinMs, then let it go.
    ~Transport() {
        {
            std::lock_guard<std::mutex> l(sh_->m);
            sh_->stop = true;
        }
        sh_->client.Cancel(); // wakes a back-off or pipe wait, so the thread ends and the join below does not turn into a detach
        sh_->idle.Stop();
        sh_->cv.notify_all();
        std::unique_lock<std::mutex> l(sh_->m);
        const auto start = std::chrono::steady_clock::now();
        for (;;) {
            const uint64_t waited = already_waited_ms_ + static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
            const auto step = session::remote::ShutdownAction(sh_->done, waited);
            if (step == session::remote::ShutdownStep::Join) { l.unlock(); thread_.join(); return; }
            if (step == session::remote::ShutdownStep::Detach) { l.unlock(); thread_.detach(); return; }
            sh_->cv.wait_for(l, std::chrono::milliseconds(20));
        }
    }
    void Wake() { sh_->idle.Wake(); }
    // Orders still waiting to leave or unanswered: what a closing window drains for a moment.
    size_t OrdersLeft() const { return sh_->cache.QueuedOrders() + (sh_->busy ? 1u : 0u); }
    // The time a close already spent draining counts against the same bound the destructor keeps.
    void SetAlreadyWaited(uint64_t ms) { already_waited_ms_ = ms; }

private:
    std::shared_ptr<TransportShared> sh_;
    std::thread thread_;
    uint64_t already_waited_ms_ = 0;
};

// The daemon-start state is shared by the window thread (reads it every tick, clicks) and the one short-lived launcher thread
// (reports the UAC answer); the launcher thread owns this through a shared_ptr and touches nothing of the window.
struct LaunchShared {
    std::mutex m;
    session::remote::DaemonLifecycle lifecycle;
};

// The machine's own facts (Equipo, Requisitos): static, readable without administrator rights (the same read as --system-info,
// which runs before any elevation), so the window reads them itself once instead of asking the daemon. A thread, because the read
// takes a while; the window shows the empty snapshot until it ends, and never waits for it.
struct LocalInfo {
    std::mutex m;
    SystemInfoSnapshot info;
    bool ready = false;
    uint64_t gpu_luid = 0;  // the adapter the daemon reads too (hw.primary_gpu.luid); set with `ready`
};

// VRAM numbers the daemon does not send at rest (it keeps DXGI out of its own memory): read here, at most every 2 s, window thread only.
struct IdleVram {
    MemoryManager mem;
    std::chrono::steady_clock::time_point at{};
    uint64_t used_mb = 0, budget_mb = 0;
    uint64_t sampled_luid = 0;
    void Read(uint64_t luid, uint64_t& used, uint64_t& budget) {
        const auto now = std::chrono::steady_clock::now();
        if (IdleVramNeedsRead(at.time_since_epoch().count() != 0, sampled_luid, luid,
                              std::chrono::duration_cast<std::chrono::milliseconds>(now - at))) {
            sampled_luid = luid;
            mem.SetTargetLuid(luid);
            const auto vram = mem.SampleTelemetry().vram;
            used_mb = GpuUsageBytes(vram) / (1024 * 1024);
            budget_mb = vram.local_budget_bytes / (1024 * 1024);
            at = now;
        }
        used = used_mb;
        budget = budget_mb;
    }
};

void ReadLocalInfo(const std::shared_ptr<LocalInfo>& li) {
    WindowsSystemReads reads;
    SystemInfoSnapshot snap = SystemInfo::Gather(reads, true);
    const uint64_t luid = reads.DetectHardware(false).primary_gpu.luid;
    std::lock_guard<std::mutex> l(li->m);
    li->gpu_luid = luid;
    li->info = std::move(snap);
    li->ready = true;
}

SystemInfoSnapshot LocalSystemInfo(LocalInfo& li) {
    std::lock_guard<std::mutex> l(li.m);
    return li.ready ? li.info : SystemInfoSnapshot{};
}

// StatusSnapshot -> GuiDashboardData, field by field. system_info comes from this process (LocalInfo), read once at start, so its live
// memory numbers are those of that moment. NOT available, left at the default: active_game_path (a machine path the daemon deliberately
// does not send; the window has no reliable way to know it without the daemon's process access). is_elevated is the DAEMON's elevation: the window itself is never elevated.
GuiDashboardData ToDashboard(const StatusSnapshot& s, LocalInfo& li, IdleVram& idle_vram) {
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
    // The daemon sent no GPU numbers when no game runs: DashboardVram reads them in this process only then.
    const session::remote::VramMb vram = session::remote::DashboardVram(s, [&] {
        uint64_t luid = 0;
        { std::lock_guard<std::mutex> l(li.m); luid = li.gpu_luid; }
        session::remote::VramMb v;
        idle_vram.Read(luid, v.used_mb, v.budget_mb);
        return v;
    });
    d.vram_local_used_mb = vram.used_mb;
    d.vram_local_budget_mb = vram.budget_mb;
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
    d.system_info = LocalSystemInfo(li);
    return d;
}

// %LOCALAPPDATA%\VegaFlow\<name>: the GUI's own preferences live where this account can write. Empty when unknown.
std::wstring LocalPrefPath(const wchar_t* name) {
    wchar_t buf[MAX_PATH] = {};
    const DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return {};
    return session::remote::JoinLocalPref(buf, name); // trailing backslashes of the variable would make a "\\" the guard refuses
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

    auto shared = std::make_shared<TransportShared>();
    RemoteCache& cache = shared->cache;
    auto launch = std::make_shared<LaunchShared>();
    auto local_info = std::make_shared<LocalInfo>();
    std::thread([local_info] { ReadLocalInfo(local_info); }).detach(); // never waited for: it owns only its shared state
    int exit_code = 0;
    {
        Transport transport(shared);
        auto submit = [&](const OrderBuild& order) {
            const std::string text = cache.Submit(order, NowMs()).text;
            transport.Wake();
            return text;
        };
        // The six old toggles: SetSetting with the value computed from a fresh status inside the cache (no data = nothing sent).
        auto toggle = [&](ipc::SettingId id) {
            const std::string text = cache.SubmitToggle(id, NowMs()).text;
            transport.Wake();
            return text;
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
        SafeFileSystem file_system;
        const std::wstring prefs_path = LocalPrefPath(L"gui_prefs");
        R::StartupNoticeTracker notices;
        bool link_was_up = true;  // the status carries no daemon instance id: a link that fell and came back is taken as a new daemon

        // One launch attempt on a short-lived thread (a UAC prompt blocks); the answer goes back to the lifecycle. The caller has
        // already called BeginActivate (a click) or ShouldAutoActivate (the window's own attempt on opening).
        auto start_launch = [launch] {
            std::thread([launch] {
                WindowsDaemonLauncher launcher;
                const ports::LaunchOutcome outcome = launcher.Launch();
                std::lock_guard<std::mutex> l(launch->m);
                launch->lifecycle.OnLaunchResult(outcome, NowMs());
            }).detach();
        };
        // The close orders and their bounded drain (shared by the window's close and the late shutdown after it).
        auto send_close_orders = [&](session::CloseMode mode) {
            for (const OrderBuild& order : R::CloseOrders(mode)) cache.Submit(order, NowMs());
            transport.Wake();
            // The orders get at most kCloseDrainMs to leave; a daemon that does not answer never holds the window longer.
            const auto start = std::chrono::steady_clock::now();
            uint64_t waited = 0;
            while (R::DrainAction(transport.OrdersLeft(), waited) == R::DrainStep::Wait) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                waited = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
            }
            transport.SetAlreadyWaited(waited);
        };
        std::optional<session::CloseMode> pending_late_shutdown; // a close gave up on a UAC launch that was still open
        IdleVram idle_vram;
        GuiCallbacks cb;
        cb.on_PollTelemetry = [&]() -> GuiDashboardData {
            const uint64_t now = NowMs();
            cache.NoteUiPoll(Snap::Status, now);
            transport.Wake();
            // ONE take of the status: HasStatus() + Status() are two locks and the answer can change between them.
            const std::optional<StatusSnapshot> known = cache.StatusIfKnown();
            GuiDashboardData d = known ? ToDashboard(*known, *local_info, idle_vram) : GuiDashboardData{};
            if (!known) {
                d.cpu_summary = d.gpu_summary = "Sin datos: el daemon no está activo";
                d.system_info = LocalSystemInfo(*local_info); // Equipo / Requisitos are the machine's own facts: no daemon needed
            }
            d.last_action_status = cache.StatusLine(now);
            bool auto_launch = false;
            {
                std::lock_guard<std::mutex> l(launch->m);
                launch->lifecycle.Observe(cache.LinkUp(), cache.LinkDownReason(), now);
                if (!cache.LinkUp()) link_was_up = false;
                else if (!link_was_up) { link_was_up = true; notices.Reset(); }
                // The window opened without a daemon: one automatic attempt (task first, UAC only as fallback). --observe cannot
                // reach this window (the CLI rejects --gui --observe), so observe_only is always false here.
                auto_launch = launch->lifecycle.ShouldAutoActivate(false);
                d.daemon_action_label = launch->lifecycle.ButtonLabel();
                const std::string message = launch->lifecycle.Message();
                // The banner already says "no está activo"; the states after a click say more (activating, cancelled, no answer).
                if (!cache.LinkUp() && !message.empty() && message != R::kDaemonInactive) d.last_action_status = message;
            }
            if (auto_launch) start_launch();
            return d;
        };
        cb.on_NoteStatus = [&](const std::string& s) { cache.Note(s, NowMs()); };

        cb.on_ActivateDaemon = [&, start_launch]() -> std::string {
            {
                std::lock_guard<std::mutex> l(launch->m);
                if (!launch->lifecycle.BeginActivate()) return R::kDaemonLaunching;
            }
            start_launch();
            return R::kDaemonLaunching;
        };
        cb.on_RemoteCloseQuery = [&] {
            bool launching = false;
            {
                std::lock_guard<std::mutex> l(launch->m);
                launching = launch->lifecycle.State() == R::DaemonState::Launching;
            }
            return R::DecideClose(cache.LinkUp(), launching, session::LoadGuiPrefs(file_system, prefs_path));
        };
        cb.on_RemoteCloseRun = [&](session::CloseMode mode, bool remember) {
            if (remember) {
                session::GuiPrefs prefs;
                prefs.close = mode;
                if (!session::SaveGuiPrefs(file_system, prefs_path, prefs)) cache.Note("No se pudo guardar la preferencia", NowMs());
            }
            // Submit queues nothing while the link is down: a close that found the daemon still launching waits (bounded) for the
            // pipe first, so the shutdown can leave. If it never connects the window closes anyway.
            if (mode != session::CloseMode::Keep) {
                const auto t0 = std::chrono::steady_clock::now();
                uint64_t up_wait = 0;
                R::LaunchWaitStep step;
                while ((step = R::CloseLaunchWait(cache.LinkUp(), up_wait)) == R::LaunchWaitStep::Wait) {
                    transport.Wake();
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    up_wait = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
                }
                if (step == R::LaunchWaitStep::GiveUp) {
                    pending_late_shutdown = mode; // sent after the window is gone, if the daemon still connects (see below)
                    return;
                }
            }
            send_close_orders(mode);
        };
        cb.on_TakeStartupNotice = [&]() -> std::optional<R::StartupNotice> {
            if (!cache.LinkUp() || !cache.HasStatus()) return std::nullopt;
            return notices.Next(cache.Status().startup);
        };
        cb.on_AnswerStartupNotice = [&](const R::NoticeChoice& choice) -> std::string {
            if (!choice.order) return {};
            return submit(OrderBuild{choice.order, {}});
        };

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

        // Ajustes: the screen is built HERE from the inputs the daemon read (GPU, tweaks, advice); the window adds its own
        // "experimental" choice, kept in memory and in %LOCALAPPDATA%\VegaFlow\experimental.on.
        cb.on_PollSettings = [&]() -> SettingsScreenInputs {
            cache.NoteUiPoll(Snap::Settings, NowMs());
            transport.Wake();
            return cache.Settings().inputs;
        };
        cb.on_SetSetting = [&](const std::string& id, bool on) { return submit(R::BuildSetSetting(id, on)); };

        cb.on_PollHistory = [&] {
            cache.NoteUiPoll(Snap::History, NowMs());
            transport.Wake();
            return cache.History();
        };
        cb.on_UndoChange = [&](uint64_t id) { return submit(R::BuildUndoOne(id)); };

        cb.on_PollConfig = [&] {
            cache.NoteUiPoll(Snap::Config, NowMs());
            transport.Wake();
            return cache.Config();
        };
        cb.on_SetConfigNumber = [&](const std::string& id, const std::string& text) {
            if (id == session::kGameResolutionRowId) {
                const auto st = cache.Status();  // the order names the game the window shows; the daemon refuses any other
                return submit(R::BuildGameResolution(st.active_game_name, text));
            }
            return submit(R::BuildConfigNumber(id, text));
        };
        cb.on_SetConfigToggle = [&](const std::string& id, bool on) { return submit(R::BuildConfigToggle(id, on)); };
        cb.on_ResetConfig = [&] { return submit(R::BuildNoArgs(ipc::Op::FactoryResetConfig)); };

        cb.on_PollPrograms = [&] {
            cache.NoteUiPoll(Snap::Programs, NowMs());
            transport.Wake();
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
            transport.Wake();
            return cache.Games();
        };
        cb.on_RescanSteamLibrary = [&] { return submit(R::BuildNoArgs(ipc::Op::RescanGames)); };
        cb.on_ApplyGameEnginePreset = [&](uint32_t id) { return submit(R::BuildGameOrder(ipc::Op::ApplyEnginePreset, id)); };
        cb.on_RestoreGameEngineConfig = [&](uint32_t id) { return submit(R::BuildGameOrder(ipc::Op::RestoreGame, id)); };
        cb.on_ExcludeGame = [&](uint32_t id) { return submit(R::BuildGameOrder(ipc::Op::ExcludeGame, id)); };
        cb.on_IncludeGame = [&](uint32_t id) { return submit(R::BuildGameOrder(ipc::Op::IncludeGame, id)); };
        cb.on_ToggleGameDxvk = [&](uint32_t id) { return submit(R::BuildGameOrder(ipc::Op::RemoveDxvk, id)); };

        // Local only: nothing here needs the daemon or administrator rights.
        const std::wstring welcome_mark = LocalPrefPath(L"welcome.seen");
        const std::wstring experimental_mark = LocalPrefPath(L"experimental.on");
        cb.on_ShouldShowWelcome = [&] { return !welcome_mark.empty() && session::ShouldShowWelcome(file_system, welcome_mark); };
        cb.on_MarkWelcomeSeen = [&] {
            if (!welcome_mark.empty()) session::MarkWelcomeSeen(file_system, welcome_mark);
        };
        cb.on_RunDoctor = [] {
            WindowsDoctorProbe probe;
            return session::ReadDoctorReport(ui::kVersion, probe).text;
        };
        cb.on_LoadShowExperimental = [&] { return R::LoadExperimentalMark(file_system, experimental_mark); };
        cb.on_SaveShowExperimental = [&](bool on) {
            if (experimental_mark.empty()) return;
            if (on) file_system.Write(experimental_mark, R::kExperimentalMarkContent);
            else file_system.Remove(experimental_mark);
        };
        WindowsEventSource wake_source(nullptr);
        cb.on_AttachWake = [&](HWND hwnd, UINT msg) {
            if (!wake_source.EventsActive()) return false;
            wake_source.NotifyWindow(hwnd, msg);
            return true;
        };

        exit_code = GuiWindow::RunGuiLoop(cb);

        // The window is gone but a close left a launch in flight (UAC slower than kCloseLaunchWaitMs): keep the process (and the
        // single-instance mutex below, so no second GUI starts and is left without a daemon) until that daemon connects, then send
        // the shutdown it was owed. A refused or failed UAC, or a daemon that never answers, just exits.
        if (pending_late_shutdown) {
            auto phase_start = std::chrono::steady_clock::now();
            bool was_started = false;
            for (;;) {
                R::DaemonState state;
                bool started;
                {
                    std::lock_guard<std::mutex> l(launch->m);
                    state = launch->lifecycle.State();
                    started = launch->lifecycle.LaunchStarted();
                }
                if (started && !was_started) { was_started = true; phase_start = std::chrono::steady_clock::now(); }
                const auto waited = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - phase_start).count());
                const R::LateShutdownStep step = R::LateShutdown(state, started, cache.LinkUp(), waited);
                if (step == R::LateShutdownStep::Send) { send_close_orders(*pending_late_shutdown); break; }
                if (step == R::LateShutdownStep::Quit) break;
                transport.Wake();
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
        }
    } // the transport thread is stopped here (bounded wait, then let go); it keeps only its own shared state

    if (mutex) CloseHandle(mutex);
    return exit_code;
}

} // namespace vegaflow::app
