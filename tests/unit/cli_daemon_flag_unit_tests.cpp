// Unit test (F6.2): --daemon is a mode flag; combined with another mode (--gui, --monitor) it is a usage error, and
// without it nothing changes. Only the pure part is reachable here: cli.cpp (argv loop) is daemon-only code.

#include <string>

#include "app/cli.hpp"
#include "../test_support.hpp"

namespace vftest {

void Test173() {
    using vegaflow::app::CliOptions;
    using vegaflow::app::ModeFlagConflict;

    CliOptions none;                                   // no arguments: today's behavior, no error
    CliOptions daemon;  daemon.daemon_flag = true;
    CliOptions daemon_dry;  daemon_dry.daemon_flag = true;  daemon_dry.dry_run_flag = true;
    CliOptions daemon_gui;  daemon_gui.daemon_flag = true;  daemon_gui.gui_flag = true;
    CliOptions daemon_monitor;  daemon_monitor.daemon_flag = true;  daemon_monitor.monitor_flag = true;
    CliOptions gui_only;  gui_only.gui_flag = true;
    CliOptions monitor_gui;  monitor_gui.monitor_flag = true;  monitor_gui.gui_flag = true; // not our rule: unchanged

    const bool ok = !ModeFlagConflict(none) && !ModeFlagConflict(daemon) && !ModeFlagConflict(daemon_dry) &&
                    ModeFlagConflict(daemon_gui) && ModeFlagConflict(daemon_monitor) && !ModeFlagConflict(gui_only) &&
                    !ModeFlagConflict(monitor_gui) && !none.daemon_flag;
    RecordResult(ok, "Test 173: --daemon alone or with --dry-run is valid; with --gui or --monitor it is a usage error");
}

// F6.3c: --ipc belongs to the daemon (explicit or default mode) and to nothing else.
void Test181() {
    using vegaflow::app::CliOptions;
    using vegaflow::app::ModeFlagConflict;

    CliOptions ipc;  ipc.ipc_flag = true;                                   // the default mode, with the pipe
    CliOptions daemon_ipc;  daemon_ipc.daemon_flag = true;  daemon_ipc.ipc_flag = true;
    CliOptions ipc_gui;  ipc_gui.ipc_flag = true;  ipc_gui.gui_flag = true;
    CliOptions ipc_gui_observe = ipc_gui;  ipc_gui_observe.observe_flag = true;
    CliOptions ipc_gui_elevate = ipc_gui;  ipc_gui_elevate.elevate_flag = true;
    CliOptions daemon_gui_ipc = ipc_gui;  daemon_gui_ipc.daemon_flag = true;
    CliOptions ipc_monitor;  ipc_monitor.ipc_flag = true;  ipc_monitor.monitor_flag = true;
    CliOptions ipc_dry;  ipc_dry.ipc_flag = true;  ipc_dry.dry_run_flag = true;
    CliOptions ipc_once;  ipc_once.ipc_flag = true;  ipc_once.once_flag = true;
    CliOptions daemon_ipc_dry;  daemon_ipc_dry.daemon_flag = true;  daemon_ipc_dry.ipc_flag = true;  daemon_ipc_dry.dry_run_flag = true;
    CliOptions none;

    const bool ok = !ModeFlagConflict(ipc) && !ModeFlagConflict(daemon_ipc) && !ModeFlagConflict(ipc_gui) && ModeFlagConflict(ipc_gui_observe) && ModeFlagConflict(ipc_gui_elevate) && ModeFlagConflict(daemon_gui_ipc) &&
                    ModeFlagConflict(ipc_monitor) && ModeFlagConflict(ipc_dry) && ModeFlagConflict(ipc_once) &&
                    ModeFlagConflict(daemon_ipc_dry) && !none.ipc_flag;
    RecordResult(ok, "Test 181: --ipc is valid alone, with --daemon or with --gui (remote GUI); with --monitor, --dry-run or --once, or --gui --ipc plus --observe/--elevate/--daemon, it is a usage error");

    // An already elevated `--elevate` exits at once only when nothing else was asked; --ipc and --daemon ask for the daemon.
    CliOptions elevate;  elevate.elevate_flag = true;
    CliOptions elevate_ipc;  elevate_ipc.elevate_flag = true;  elevate_ipc.ipc_flag = true;
    CliOptions elevate_daemon;  elevate_daemon.elevate_flag = true;  elevate_daemon.daemon_flag = true;
    CliOptions elevate_status;  elevate_status.elevate_flag = true;  elevate_status.status_flag = true;
    RecordResult(vegaflow::app::NothingToRunAfterElevate(elevate) && !vegaflow::app::NothingToRunAfterElevate(elevate_ipc) &&
                     !vegaflow::app::NothingToRunAfterElevate(elevate_daemon) && !vegaflow::app::NothingToRunAfterElevate(elevate_status),
                 "Test 181b: --elevate --ipc (already elevated) still starts the daemon; bare --elevate has nothing to run");

    // F6.4b: plain --gui still relaunches through UAC when not elevated (today's behaviour, until F6.5); --gui --ipc never does.
    CliOptions gui;  gui.gui_flag = true;
    CliOptions daemon_default;  // no flags: the daemon
    const bool relaunch = vegaflow::app::ShouldRelaunchElevated(gui, false) && vegaflow::app::ShouldRelaunchElevated(daemon_default, false) &&
                          vegaflow::app::ShouldRelaunchElevated(ipc, false) && !vegaflow::app::ShouldRelaunchElevated(ipc_gui, false) &&
                          !vegaflow::app::ShouldRelaunchElevated(gui, true) && !vegaflow::app::ShouldRelaunchElevated(ipc_dry, false);
    RecordResult(relaunch && vegaflow::app::IsRemoteGui(ipc_gui) && !vegaflow::app::IsRemoteGui(gui) && !vegaflow::app::IsRemoteGui(ipc),
                 "Test 181c: plain --gui and the daemon relaunch with runas as before; --gui --ipc never elevates (it is the remote GUI)");
}

} // namespace vftest
