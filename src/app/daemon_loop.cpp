#include "app/daemon_loop.hpp"

#include <windows.h>

#include <cstdint>
#include <iostream>
#include <memory>
#include <string>

#include "windows/privileges.hpp"
#include "detect/hardware_profiler.hpp"
#include "optimize/graphics/graphics_optimizer.hpp"
#include "optimize/memory_manager.hpp"
#include "optimize/cpu_orchestrator.hpp"
#include "optimize/steam/steam_engine_optimizer.hpp"
#include "app/app_state.hpp"
#include "session/config.hpp"
#include "session/reports.hpp"
#include "windows/power.hpp"
#include "windows/power_mode.hpp"
#include "windows/thermal_counters.hpp"
#include "model/power_mode.hpp"
#include "windows/registry.hpp"
#include "windows/safe_file_system.hpp"
#include "app/run_cycle.hpp"
#include "ports/text_convert.hpp"
#include "windows/event_sources.hpp"
#include "session/wake_loop.hpp"
#include "app/daemon_control.hpp"
#include "session/startup_recovery.hpp"
#include "windows/change_journal.hpp"
#include "session/command_mailbox.hpp"
#include "windows/ipc_pipe_server.hpp"

namespace vegaflow::app {

int RunDaemon(
    AppConfig& config,
    ConfigStore& config_store,
    vegaflow::SystemHardwareProfile& hw,
    vegaflow::CpuOrchestrator& cpu_orchestrator,
    vegaflow::MemoryManager& mem_mgr,
    const vegaflow::PrivilegeStatus& priv,
    bool once_mode,
    bool ipc,
    bool safe_mode,
    const std::string& safe_reason,
    bool observe_only,
    session::StartupBaseline startup_baseline) {
    using namespace vegaflow;
    // Built once from the boot profile, the same way each optimizer used to rebuild it on every call.
    ApuOptimizationPolicy policy = HardwareProfiler::BuildOptimizationPolicy(hw);
    SafeFileSystem file_system; // the real FileSystem port (SandboxGuard)
    WindowsRegistryPort reg;
    WindowsPowerPort power;
    GraphicsOptimizer gfx(hw, policy, reg, &power);

    bool game_active = false;
    uint32_t active_game_pid = 0;
    std::wstring active_game_exe;
    std::string active_game_api;
    HWND active_game_hwnd = nullptr;

    if (safe_mode) {
        std::cout << "[WARN] MODO SEGURO ACTIVO (" << safe_reason << "): "
                  << "Arrancando sin aplicar ajustes del sistema. Usa --restore-registry si necesitas revertir.\n";
    }
    // Safe mode applies nothing: the plan says so, and the opt-ins in config.json follow it.
    const session::StartupTweaks startup = session::PlanStartupTweaks(safe_mode, config);
    if (startup.migrate_prefs) gfx.DxgiFlip().MigrateLegacyPreferences(false);
    if (startup.game_dvr_off) gfx.Display().SetGameDvrCaptureDisabled(true, false);
    if (startup.power_profile && gfx.PowerMode()) {
        gfx.PowerMode()->SetApuLaptopPowerProfile(true, policy, false);
    }
    if (startup.apu_gpu_priority && gfx.PowerMode()) {
        gfx.SetApuPowerMode(ApuPowerMode::GpuPrioritySustained, policy, false);
    }

    // The ONE way back, shared by --once and the daemon's cleanup; what it puts back is decided by session::PlanShutdownReverts.
    auto apply_reverts = [&](bool ipc_active) {
        const session::ShutdownReverts plan = session::PlanShutdownReverts(safe_mode, game_active, ipc_active);
        if (plan.session_report) {
            SaveSessionReportToFile(WideToUtf8(active_game_exe), active_game_api, active_game_pid, EffectivePowerModeNow(), CurrentHeatReport(), "logs/session_reports.log");
        }
        if (plan.cpu_affinity) cpu_orchestrator.RestoreAll(false);
        if (plan.priority_separation) gfx.KernelScheduler().SetDynamicPrioritySeparation(0x02, false);
        if (plan.system_tweaks) {
            if (gfx.PowerMode()) gfx.PowerMode()->RestoreIfApplied(policy, false);
            gfx.Display().RestoreGameDvrCapture(false);
            // Restores the registry (GameDVR, AMD driver, MPO, MMCSS, priority, paging) to its state before VegaFlow.
            const bool registry_restored = gfx.RestoreAllRegistryBackups();
            std::cout << "[INFO] Registry values restored to their original state: " << (registry_restored ? "yes" : "partially or not (see --restore-registry)") << "\n";
        }
    };

    if (once_mode) {
        if (!safe_mode) {
            RunSingleIteration(
                config, file_system, hw, cpu_orchestrator, mem_mgr,
                game_active, active_game_pid, active_game_exe, active_game_api, active_game_hwnd);
        }
        apply_reverts(false);  // safe mode plans nothing, so it still changes nothing
        return 0;
    }

    // Continuous Daemon Mode: wakes on events (E2.4); a timer is only a heartbeat
    auto steam_games = SteamEngineOptimizer::ScanSteamLibrary();
    SyncSteamGamesToCustomExes(steam_games, config);

    // Named so an elevated script can request a clean shutdown (RestoreAll) without a console.
    g_stop_event = CreateEventW(nullptr, TRUE, FALSE, L"Global\\VegaFlowStop");
    if (!g_stop_event) {
        // Without SeCreateGlobalPrivilege (not elevated) the Global name is refused; Ctrl+C still needs a handle to wake the wait.
        std::cerr << "[WARN] Could not create Global\\VegaFlowStop (error " << GetLastError()
                  << "): an external stop script will not work; Ctrl+C still does.\n";
        g_stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    }
    if (!SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE)) {
        std::cerr << "[WARN] Failed to set console control handler.\n";
    }

    // F6.3c: with --ipc the pipe thread leaves requests in a mailbox and rings this auto-reset event; the loop thread runs them.
    // Without --ipc (or without elevation) nothing of the IPC is created.
    const bool ipc_enabled = ipc && priv.is_elevated;
    if (ipc && !priv.is_elevated) {
        std::cerr << "[WARN] --ipc needs Administrator privileges: the daemon continues without the pipe.\n";
    }
    HANDLE command_event = ipc_enabled ? CreateEventW(nullptr, FALSE, FALSE, nullptr) : nullptr;
    // The mailbox keeps a callback that rings this event, and a pipe thread let go at shutdown may still hold the mailbox: the handle is
    // closed by whoever drops the LAST copy of this owner (this function or the mailbox's callback), never while a callback can ring it.
    const std::shared_ptr<void> command_event_owner(command_event, [](void* h) { if (h) CloseHandle(static_cast<HANDLE>(h)); });
    if (ipc_enabled && !command_event) {
        std::cerr << "[WARN] Could not create the command event (error " << GetLastError() << "): the daemon continues without the pipe.\n";
    }

    // Effective power mode: its callback only stores a number; the loop logs a change on its next turn (no wake-up of its own).
    EffectivePowerModeWatch power_watch;
    int logged_power_mode = -1;

    // E2.4: created on this thread, which is the one that waits (the hook and the message window need its queue).
    WindowsEventSource event_source(g_stop_event, command_event);

    std::cout << "================================================================================\n";
    std::cout << "            VEGAFLOW DAEMON INITIALIZED                                    \n";
    if (event_source.EventsActive()) {
        std::cout << "  Wake-up       : events (idle safety net " << session::kIdleSafetyNetMs / 1000 << " s, "
                  << config.poll_interval_ms << " ms while a game runs)\n";
    } else {
        std::cout << "  Poll Interval : " << session::kPollFallbackMs << " ms (events unavailable)\n";
    }
    std::cout << "  Architecture  : " << HardwareProfiler::MemArchToString(hw.primary_gpu.mem_arch) << "\n";
    if (!priv.is_elevated) {
        std::cout << "  [WARN] Running without Administrator privileges: Standby List purge requires Admin.\n";
        std::cout << "         Run with --elevate to grant full access.\n";
    }
    DWORD session_id = 0;
    if (ProcessIdToSessionId(GetCurrentProcessId(), &session_id)) {
        if (const char* warn = session::NoDesktopWarning(session_id)) std::cout << "  " << warn << "\n";
    }
    std::cout << "  Press Ctrl+C to terminate cleanly.\n";
    std::cout << "================================================================================\n";

    // Declared after everything ControlSurface references (config, hw, mem_mgr, cpu_orchestrator, gfx, file_system, reg, the
    // game state above), so they are destroyed first, in reverse order: server, mailbox, control.
    std::unique_ptr<DaemonControl> control;
    std::shared_ptr<session::CommandMailbox> mailbox; // shared with the pipe server: it outlives a thread Stop() gave up on
    std::unique_ptr<IpcPipeServer> pipe_server;
    // Stops every way in: no new request is taken and the pipe thread is gone before the loop reverts anything.
    // Close first so a pipe thread waiting for its answer returns at once and Stop() can join it.
    auto stop_ipc = [&] {
        if (mailbox) mailbox->Close();
        if (pipe_server) pipe_server->Stop();
    };
    session::WakeLoopHooks hooks;
    hooks.should_stop = [] { return !g_running.load(); };
    hooks.game_active = [&] { return game_active; };
    hooks.log = [](const std::string& m) { std::cerr << m << "\n"; };
    hooks.iterate = [&](const session::WakeSet& wake, bool check_adapters) {
        if (const int mode = LastEffectivePowerMode(); mode != -1 && mode != logged_power_mode) {
            logged_power_mode = mode;
            std::cout << "[POWER] Modo de energ\u00eda efectivo: " << EffectivePowerModeText(mode) << "\n";
        }
        if (safe_mode) return;
        const uint64_t prev_sig = hw.adapter_signature;
        const uint8_t prev_pref = hw.user_gpu_pref;
        RunSingleIteration(
            config, file_system, hw, cpu_orchestrator, mem_mgr,
            game_active, active_game_pid, active_game_exe, active_game_api, active_game_hwnd,
            nullptr, nullptr, nullptr, check_adapters);
        // The iteration re-reads the hardware when the adapters change, and a power-source change recomputes the
        // static policy; the tweaks and telemetry follow it.
        if (session::ShouldRebindPolicy(wake.power, prev_sig, hw.adapter_signature, prev_pref, hw.user_gpu_pref)) {
            policy = HardwareProfiler::BuildOptimizationPolicy(hw);
            gfx.Rebind(hw, policy);
            mem_mgr.SetTargetLuid(hw.primary_gpu.luid);
            if (control) control->SetPolicy(policy);
        }
    };
    if (command_event) {
        DaemonControlDeps deps{config, config_store, hw, cpu_orchestrator, mem_mgr, gfx, file_system, reg, policy,
                               steam_games, game_active, active_game_pid, active_game_exe, active_game_api, safe_mode, priv,
                               SteadyClock::Instance(),
                               [] { g_running.store(false); if (g_stop_event) SetEvent(g_stop_event); },
                               startup_baseline, observe_only};
        control = std::make_unique<DaemonControl>(deps);
        mailbox = std::make_shared<session::CommandMailbox>([command_event, command_event_owner] { SetEvent(command_event); });
        IpcPipeServerOptions options;
        options.log = [](const std::string& m) { std::cerr << "[IPC] " << m << "\n"; };
        pipe_server = std::make_unique<IpcPipeServer>(mailbox, options);
        std::string error;
        if (pipe_server->Start(&error)) {
            hooks.drain_commands = [&] { mailbox->Drain(*control); };
            std::cout << "  IPC pipe      : serving the 28 orders (--ipc)\n";
        } else {
            // Name taken or the pipe could not be created: the daemon is useful without it.
            std::cerr << "[WARN] IPC pipe could not start (" << error << "): the daemon continues without --ipc.\n";
            pipe_server.reset();
            mailbox.reset();
            control.reset();
        }
    }
    hooks.cleanup = [&] {
    // With the pipe up, its orders may have changed state at any time (game or not, --observe or not): revert it all.
    const bool ipc_active = control != nullptr;
    stop_ipc();
    std::cout << "\n[INFO] Shutdown signal received. Cleaning up resources...\n";
    apply_reverts(ipc_active);
    };

    session::RunWakeLoop(event_source, SteadyClock::Instance(), config.poll_interval_ms, hooks);
    // A stop nobody asked for (wait failed) must not look like a clean shutdown.
    if (g_running.load() && (!g_stop_event || WaitForSingleObject(g_stop_event, 0) != WAIT_OBJECT_0)) {
        std::cerr << "[WARN] The wait loop ended without a stop request (the wait itself failed, error " << GetLastError() << ").\n";
    }

    // The cleanup hook already stopped the pipe; now the objects go, then the event they rang.
    stop_ipc();
    pipe_server.reset();
    mailbox.reset();
    control.reset();
    command_event = nullptr; // the handle itself closes with the last owner (see command_event_owner)
    if (g_stop_event) {
        CloseHandle(g_stop_event);
        g_stop_event = nullptr;
    }
    if (g_single_instance_mutex) {
        CloseHandle(g_single_instance_mutex);
        g_single_instance_mutex = nullptr;
    }

    std::cout << "[INFO] VegaFlow Daemon terminated cleanly.\n";
    return 0;
}

} // namespace vegaflow::app
