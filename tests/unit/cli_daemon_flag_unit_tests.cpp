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

} // namespace vftest
