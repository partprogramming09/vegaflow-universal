#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <iostream>
#include <optional>
#include <string>
#include <vector>

#include "detect/hardware_profiler.hpp"
#include "optimize/graphics/graphics_optimizer.hpp"
#include "optimize/memory_manager.hpp"
#include "optimize/cpu_orchestrator.hpp"
#include "app/app_state.hpp"
#include "app/cli.hpp"
#include "session/config.hpp"
#include "session/restore.hpp"
#include "session/startup_prompts.hpp"
#include "app/daemon_loop.hpp"
#include "app/gui_remote_mode.hpp"
#include "app/monitor.hpp"
#include "session/reports.hpp"
#include "app/report_commands.hpp"
#include "ports/text_convert.hpp"
#include "windows/change_journal.hpp"
#include "windows/command_line.hpp"
#include "windows/console_prompt.hpp"
#include "ports/config_location.hpp"
#include "windows/power.hpp"
#include "windows/registry.hpp"
#include "windows/safe_file_system.hpp"

using namespace vegaflow::app;

namespace {

// Single-instance names per role (F6.5). The daemon and the `--monitor` dashboard share this name and cannot run together.
// The pipe-client `--gui` has its own (kRemoteGuiInstanceMutex, taken in app/gui_remote_mode), so it runs next to the daemon.
constexpr const wchar_t* kDaemonInstanceMutex = L"Local\\VegaFlowUniversal_SingleInstance";

LONG WINAPI VegaFlowCrashHandler(EXCEPTION_POINTERS* /*ep*/) {
    vegaflow::SetActiveChangeJournal(nullptr);
    return EXCEPTION_EXECUTE_HANDLER;
}

// A startup question: nullopt when nobody can answer (hidden console, pipe, file) or nobody did in time, so an unattended start never waits.
std::optional<std::string> AskPerson(const std::string& prompt, bool once_run) {
    if (!vegaflow::session::CanAskPerson(vegaflow::ClassifyStdin(), once_run)) return std::nullopt;
    vegaflow::ConsoleKeyInput keys;
    auto answer = vegaflow::session::ReadLineWithDeadline(keys, vegaflow::SteadyClock::Instance(), std::cout, prompt, vegaflow::session::kStartupPromptTimeoutMs);
    if (!answer) std::cout << "[INFO] Sin respuesta a tiempo: no se cambia nada.\n";
    return answer;
}

struct JournalSessionGuard {
    vegaflow::ChangeJournal* journal = nullptr;
    bool end_clean = false;
    ~JournalSessionGuard() {
        vegaflow::SetActiveChangeJournal(nullptr);
        if (journal && end_clean) {
            journal->EndSessionClean();
        }
    }
};

} // anonymous namespace

int main(int argc, char* argv[]) {
    SetUnhandledExceptionFilter(VegaFlowCrashHandler);
    SetConsoleOutputCP(CP_UTF8);

    // The CRT hands argv over in the ANSI code page; the parser and Utf8ToWide expect UTF-8.
    std::vector<std::string> utf8_args = vegaflow::Utf8Args(GetCommandLineW());
    std::vector<char*> utf8_argv;
    for (auto& a : utf8_args) utf8_argv.push_back(a.data());
    if (!utf8_argv.empty()) {
        argc = static_cast<int>(utf8_argv.size());
        argv = utf8_argv.data();
    }

    CliOptions opts;
    if (const auto exit_code = ParseCommandLine(argc, argv, opts)) return *exit_code;
    if (const auto exit_code = RunOneShotCommand(opts, argc, argv)) return *exit_code;

    // --gui (also a start with no arguments) is the window as a client of the daemon's pipe: no config, hardware, journal or privileges of its own.
    if (opts.gui_flag) {
        vegaflow::ReleaseConsoleIfOwnedAlone(); // no black console behind the window on a double-click
        return RunGuiRemoteMode();
    }

    // The scheduled task gives the daemon a console of its own, visible on the desktop; a shared one (a terminal) stays. Stopping uses
    // the Global\VegaFlowStop event, not Ctrl+C, so nothing needs the console.
    if (opts.daemon_flag) vegaflow::ReleaseConsoleIfOwnedAlone();

    // One path, next to the executable; it is only read when no account without administrator rights could write it.
    vegaflow::SafeFileSystem config_fs;
    const std::wstring config_path = vegaflow::ConfigFilePath();
    ConfigStore config_store(config_fs, config_path, vegaflow::ConfigLocationTrusted(config_path));
    AppConfig config = config_store.Load();
    if (const std::string warning = config_store.Report().Warning(); !warning.empty()) {
        std::cerr << "[WARN] " << warning << "\n";
        LogNoticeToSessionLog(warning); // F3.3: a hidden daemon has no console
    }

    // --dry-run wins over every mode: the monitor would otherwise run the real cycle.
    if (opts.dry_run_flag) {
        ExecuteDryRun(config);
        return 0;
    }

    if (!opts.once_flag) {
        g_single_instance_mutex = CreateMutexW(nullptr, FALSE, kDaemonInstanceMutex);
        if (g_single_instance_mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
            // A second daemon or monitor says so and leaves; the window (--gui) is not an owner of this name.
            if (!opts.monitor_flag) {
                std::cout << "[INFO] VegaFlow daemon is already running. Exiting this second copy.\n";
            } else {
                std::cout << "[INFO] VegaFlow Universal is already running in the background (no window to show).\n";
            }
            CloseHandle(g_single_instance_mutex);
            g_single_instance_mutex = nullptr;
            return 0;
        }
    }

    using namespace vegaflow;
    PrivilegeStatus priv = PrivilegeManager::EnableRequiredPrivileges(false);
    SystemHardwareProfile hw = HardwareProfiler::DetectHardware();
    ApuOptimizationPolicy boot_policy = HardwareProfiler::BuildOptimizationPolicy(hw);

    SteadyClock journal_clock;
    FileChangeJournal journal(config_fs, journal_clock, JournalFilePath());
    WindowsSystemUndo system_undo(config_fs);
    journal.Load();
    StartupJournalEvaluation journal_eval = vegaflow::session::EvaluateStartupJournal(journal);

    if (journal_eval.corrupt) {
        std::cerr << "[WARN] Diario de cambios corrupto (" << journal_eval.corrupt_reason
                  << "). VegaFlow arrancó igualmente; usa --restore-registry para devolver valores.\n";
    } else if (journal_eval.previous_unclean_exit || journal_eval.unclosed_or_unreverted_count > 0) {
        std::string rec_notice = "Se detectó un cierre anterior no limpio (" +
                                 std::to_string(journal_eval.unclosed_or_unreverted_count) +
                                 " cambios sin cerrar en el diario).";
        std::cout << "[WARN] " << rec_notice << "\n";
        if (vegaflow::session::ShouldRevertPending(
                AskPerson("¿Devolver los cambios pendientes a como estaban? [S/n] (30 s): ", opts.once_flag))) {
            auto rep = vegaflow::session::RestoreAllRecordedChanges(journal, system_undo, opts.dry_run_flag);
            WindowsRegistryPort().RestoreAllBackups();
            std::cout << "[Restore] " << rep.summary_message << "\n";
            journal_eval = vegaflow::session::EvaluateStartupJournal(journal);
        } else {
            std::cout << "[INFO] Puedes recuperarlos luego con --restore-registry.\n";
        }
    }

    const bool safe_mode = opts.observe_flag || (!journal_eval.corrupt && journal_eval.safe_mode);
    const std::string safe_reason = opts.observe_flag ? "pedido con --observe: solo observar"
                                                      : "se detectaron 2 o más cierres anormales seguidos";
    JournalSessionGuard session_guard;
    // What an earlier session left, read before this run writes anything (the VRAM override below records into the journal
    // and RegBackup); RunDaemon hands it to the pipe GUI's start-up questions.
    vegaflow::session::StartupBaseline startup_baseline;
    if (!journal_eval.corrupt) {
        if (!safe_mode && !opts.dry_run_flag && vegaflow::session::ShouldOfferRestorePoint(journal)) {
            if (!opts.once_flag) {
                // No answer leaves the journal unmarked: the next attended start offers it again.
                if (const auto accepted = vegaflow::session::RestorePointAnswer(AskPerson(
                        "¿Crear un punto de restauración de Windows antes del primer cambio del registro? [s/N] (30 s): ", opts.once_flag))) {
                    std::string rp_msg;
                    vegaflow::session::ExecuteRestorePointOffer(
                        journal, system_undo, *accepted,
                        "VegaFlow Universal - Antes del primer cambio del registro", &rp_msg);
                    std::cout << "[RestorePoint] " << rp_msg << "\n";
                }
            }
        }

        startup_baseline = vegaflow::session::BeginSessionWithBaseline(
            journal, [] { return WindowsRegistryPort().ListBackups(); }, !safe_mode);
        SetActiveChangeJournal(&journal);
        session_guard.journal = &journal;
        session_guard.end_clean = true;
    }

    WindowsRegistryPort boot_reg;
    WindowsPowerPort boot_power;
    GraphicsOptimizer boot_opt(hw, boot_policy, boot_reg, &boot_power);
    // E2.2: opt-in in config.json (auto_vram_reporting); unmeasured, so never on its own.
    if (!safe_mode && priv.is_elevated && config.auto_vram_reporting && boot_policy.apply_uma_vram_reg_override && boot_opt.AmdDriver()) {
        boot_opt.AmdDriver()->ApplyVramReportingOverride(boot_policy.safe_vram_pool_mb, opts.dry_run_flag);
    }

    MemoryPurgeConfig mem_cfg = config.memory;
    mem_cfg.is_uma_architecture = (hw.primary_gpu.mem_arch == MemoryArchitecture::UMA_Integrated);
    MemoryManager mem_mgr(mem_cfg);
    mem_mgr.SetTargetLuid(hw.primary_gpu.luid);
    CpuOrchestrator cpu_orchestrator;

    if (opts.monitor_flag) {
        RunMonitorDashboard(config, hw, cpu_orchestrator, mem_mgr, opts.once_flag, safe_mode, safe_reason);
        if (g_single_instance_mutex) {
            CloseHandle(g_single_instance_mutex);
            g_single_instance_mutex = nullptr;
        }
        return 0;
    }

    return RunDaemon(config, config_store, hw, cpu_orchestrator, mem_mgr, priv, opts.once_flag, DaemonServesPipe(opts), safe_mode, safe_reason, opts.observe_flag, std::move(startup_baseline));
}
