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
    CliOptions ipc_monitor;  ipc_monitor.ipc_flag = true;  ipc_monitor.monitor_flag = true;
    CliOptions ipc_dry;  ipc_dry.ipc_flag = true;  ipc_dry.dry_run_flag = true;
    CliOptions ipc_once;  ipc_once.ipc_flag = true;  ipc_once.once_flag = true;
    CliOptions daemon_ipc_dry;  daemon_ipc_dry.daemon_flag = true;  daemon_ipc_dry.ipc_flag = true;  daemon_ipc_dry.dry_run_flag = true;
    CliOptions none;

    const bool ok = !ModeFlagConflict(ipc) && !ModeFlagConflict(daemon_ipc) && ModeFlagConflict(ipc_gui) &&
                    ModeFlagConflict(ipc_monitor) && ModeFlagConflict(ipc_dry) && ModeFlagConflict(ipc_once) &&
                    ModeFlagConflict(daemon_ipc_dry) && !none.ipc_flag;
    RecordResult(ok, "Test 181: --ipc is valid alone or with --daemon; with --gui, --monitor, --dry-run or --once it is a usage error");
}

} // namespace vftest
