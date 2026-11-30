// Unit test (F6.2): --daemon is a mode flag; combined with another mode (--gui, --monitor) it is a usage error, and
// without it nothing changes. Only the pure part is reachable here: cli.cpp (argv loop) is daemon-only code.

#include <cstdio>
#include <string>

#include "app/cli.hpp"
#include "app/idle_vram_rule.hpp"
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
    CliOptions monitor_gui;  monitor_gui.monitor_flag = true;  monitor_gui.gui_flag = true; // F6.5: --gui is the pipe client, no monitor
    CliOptions monitor_gui_local = monitor_gui;  monitor_gui_local.gui_local_flag = true;     // the old window cannot run as the monitor either

    const bool ok = !ModeFlagConflict(none) && !ModeFlagConflict(daemon) && !ModeFlagConflict(daemon_dry) &&
                    ModeFlagConflict(daemon_gui) && ModeFlagConflict(daemon_monitor) && !ModeFlagConflict(gui_only) &&
                    ModeFlagConflict(monitor_gui) && ModeFlagConflict(monitor_gui_local) && !none.daemon_flag;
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

    // F6.5: plain --gui never elevates (it is the remote GUI); the daemon and --gui-local relaunch with runas as before.
    CliOptions gui;  gui.gui_flag = true;
    CliOptions gui_local;  gui_local.gui_flag = true;  gui_local.gui_local_flag = true;
    CliOptions daemon_default;  // no flags: the daemon
    const bool relaunch = !vegaflow::app::ShouldRelaunchElevated(gui, false) && vegaflow::app::ShouldRelaunchElevated(gui_local, false) && vegaflow::app::ShouldRelaunchElevated(daemon_default, false) &&
                          vegaflow::app::ShouldRelaunchElevated(ipc, false) && !vegaflow::app::ShouldRelaunchElevated(ipc_gui, false) &&
                          !vegaflow::app::ShouldRelaunchElevated(gui_local, true) && !vegaflow::app::ShouldRelaunchElevated(ipc_dry, false);
    RecordResult(relaunch && vegaflow::app::IsRemoteGui(ipc_gui) && vegaflow::app::IsRemoteGui(gui) && !vegaflow::app::IsRemoteGui(gui_local) && !vegaflow::app::IsRemoteGui(ipc),
                 "Test 181c: the daemon and --gui-local relaunch with runas; plain --gui and --gui --ipc never elevate (remote GUI)");
}

// F6.5: --gui is the remote GUI, --gui-local the old window, --daemon serves the pipe by default, --no-ipc turns it off.
void Test202() {
    using vegaflow::app::CliOptions;
    using vegaflow::app::DaemonServesPipe;
    using vegaflow::app::IsRemoteGui;
    using vegaflow::app::ModeFlagConflict;
    using vegaflow::app::ShouldRelaunchElevated;

    auto make = [](auto fn) { CliOptions o; fn(o); return o; };
    const CliOptions none;
    const CliOptions gui = make([](CliOptions& o) { o.gui_flag = true; });
    const CliOptions gui_ipc = make([](CliOptions& o) { o.gui_flag = true; o.ipc_flag = true; }); // old scripts: same as --gui
    const CliOptions local = make([](CliOptions& o) { o.gui_flag = true; o.gui_local_flag = true; });
    const CliOptions daemon = make([](CliOptions& o) { o.daemon_flag = true; });
    const CliOptions daemon_no_ipc = make([](CliOptions& o) { o.daemon_flag = true; o.no_ipc_flag = true; });
    const CliOptions daemon_once = make([](CliOptions& o) { o.daemon_flag = true; o.once_flag = true; });
    const CliOptions daemon_dry = make([](CliOptions& o) { o.daemon_flag = true; o.dry_run_flag = true; });
    const CliOptions daemon_observe = make([](CliOptions& o) { o.daemon_flag = true; o.observe_flag = true; });
    const CliOptions ipc_alone = make([](CliOptions& o) { o.ipc_flag = true; });
    const CliOptions no_ipc_alone = make([](CliOptions& o) { o.no_ipc_flag = true; });

    // Who is the remote GUI, who serves the pipe.
    RecordResult(IsRemoteGui(gui) && IsRemoteGui(gui_ipc) && !IsRemoteGui(local) && !IsRemoteGui(daemon) && !IsRemoteGui(none),
                 "Test 202a: --gui (with or without the no-op --ipc) is the remote GUI; --gui-local and the daemon are not");
    RecordResult(DaemonServesPipe(daemon) && DaemonServesPipe(daemon_observe) && DaemonServesPipe(ipc_alone) && !DaemonServesPipe(daemon_no_ipc) &&
                     !DaemonServesPipe(daemon_once) && !DaemonServesPipe(daemon_dry) && !DaemonServesPipe(none) && !DaemonServesPipe(no_ipc_alone) &&
                     !DaemonServesPipe(gui) && !DaemonServesPipe(local),
                 "Test 202b: --daemon serves the pipe by default; --no-ipc, --once, --dry-run, no flags (as before) and the windows do not");

    // Valid combinations.
    const bool valid = !ModeFlagConflict(gui) && !ModeFlagConflict(gui_ipc) && !ModeFlagConflict(local) && !ModeFlagConflict(daemon) &&
                       !ModeFlagConflict(daemon_no_ipc) && !ModeFlagConflict(daemon_once) && !ModeFlagConflict(daemon_dry) &&
                       !ModeFlagConflict(daemon_observe) && !ModeFlagConflict(no_ipc_alone) && !ModeFlagConflict(ipc_alone) &&
                       !ModeFlagConflict(make([](CliOptions& o) { o.gui_flag = true; o.gui_local_flag = true; o.observe_flag = true; })) &&
                       !ModeFlagConflict(make([](CliOptions& o) { o.gui_flag = true; o.gui_local_flag = true; o.elevate_flag = true; })) &&
                       !ModeFlagConflict(make([](CliOptions& o) { o.gui_flag = true; o.gui_local_flag = true; o.dry_run_flag = true; }));
    RecordResult(valid, "Test 202c: --gui, --gui --ipc, --gui-local (with --observe/--elevate/--dry-run), --daemon (with --no-ipc/--once/--dry-run/--observe), --ipc and --no-ipc alone are valid");

    // Conflicts.
    auto with = [&](CliOptions base, auto fn) { fn(base); return ModeFlagConflict(base) != nullptr; };
    const bool conflicts =
        with(gui, [](CliOptions& o) { o.observe_flag = true; }) && with(gui, [](CliOptions& o) { o.elevate_flag = true; }) &&
        with(gui, [](CliOptions& o) { o.dry_run_flag = true; }) && with(gui, [](CliOptions& o) { o.once_flag = true; }) &&
        with(gui, [](CliOptions& o) { o.monitor_flag = true; }) && with(gui, [](CliOptions& o) { o.no_ipc_flag = true; }) &&
        with(gui, [](CliOptions& o) { o.daemon_flag = true; }) && with(local, [](CliOptions& o) { o.daemon_flag = true; }) &&
        with(local, [](CliOptions& o) { o.ipc_flag = true; }) && with(local, [](CliOptions& o) { o.no_ipc_flag = true; }) &&
        with(daemon, [](CliOptions& o) { o.ipc_flag = true; o.no_ipc_flag = true; }) && with(daemon, [](CliOptions& o) { o.monitor_flag = true; }) &&
        with(no_ipc_alone, [](CliOptions& o) { o.monitor_flag = true; }) && with(daemon, [](CliOptions& o) { o.ipc_flag = true; o.once_flag = true; });
    RecordResult(conflicts, "Test 202d: --gui with --observe/--elevate/--dry-run/--once/--monitor/--no-ipc/--daemon, --gui-local with --daemon/--ipc/--no-ipc, --ipc with --no-ipc, are usage errors");

    // Elevation: only the daemon and the old window relaunch; --status, --dry-run and an elevated process never do.
    const bool relaunch = ShouldRelaunchElevated(daemon, false) && ShouldRelaunchElevated(none, false) && ShouldRelaunchElevated(local, false) &&
                          !ShouldRelaunchElevated(gui, false) && !ShouldRelaunchElevated(gui_ipc, false) && !ShouldRelaunchElevated(daemon_dry, false) &&
                          !ShouldRelaunchElevated(daemon, true) && !ShouldRelaunchElevated(local, true);
    RecordResult(relaunch, "Test 202e: --daemon, no flags and --gui-local relaunch through UAC; --gui, --dry-run and an elevated process do not");
    CliOptions elevate_no_ipc;  elevate_no_ipc.elevate_flag = true;  elevate_no_ipc.no_ipc_flag = true;
    RecordResult(!vegaflow::app::NothingToRunAfterElevate(elevate_no_ipc), "Test 202f: --elevate --no-ipc (already elevated) still starts the daemon");
}

// F6 last-fix: --gui with --gui-local, --gui-local with --monitor/--once, and --gui with a one-shot command are usage errors.
void Test204() {
    using vegaflow::app::CliOptions;
    using vegaflow::app::ModeFlagConflict;
    auto make = [](auto fn) { CliOptions o; fn(o); return o; };
    const CliOptions gui = make([](CliOptions& o) { o.gui_flag = true; o.gui_plain_flag = true; });
    const CliOptions local = make([](CliOptions& o) { o.gui_flag = true; o.gui_local_flag = true; });
    struct Row { const char* name; CliOptions opts; bool conflict; };
    const Row rows[] = {
        {"--gui", gui, false},
        {"--gui-local", local, false},
        {"--gui --gui-local (either order)", make([](CliOptions& o) { o.gui_flag = true; o.gui_plain_flag = true; o.gui_local_flag = true; }), true},
        {"--gui-local --monitor", make([](CliOptions& o) { o.gui_flag = true; o.gui_local_flag = true; o.monitor_flag = true; }), true},
        {"--gui-local --once", make([](CliOptions& o) { o.gui_flag = true; o.gui_local_flag = true; o.once_flag = true; }), true},
        {"--gui --mpo-disable", make([](CliOptions& o) { o = CliOptions(); o.gui_flag = true; o.gui_plain_flag = true; o.mpo_disable_flag = true; }), true},
        {"--gui --status", make([](CliOptions& o) { o.gui_flag = true; o.gui_plain_flag = true; o.status_flag = true; }), true},
        {"--gui --purge-now", make([](CliOptions& o) { o.gui_flag = true; o.gui_plain_flag = true; o.purge_now_flag = true; }), true},
        {"--gui --dxvk-remove X", make([](CliOptions& o) { o.gui_flag = true; o.gui_plain_flag = true; o.dxvk_remove_path = "X"; }), true},
        {"--gui-local --mpo-disable (elevated one-shot as before)", make([](CliOptions& o) { o.gui_flag = true; o.gui_local_flag = true; o.mpo_disable_flag = true; }), false},
        {"--mpo-disable alone", make([](CliOptions& o) { o.mpo_disable_flag = true; }), false},
    };
    bool ok = true;
    for (const Row& r : rows) {
        if ((ModeFlagConflict(r.opts) != nullptr) != r.conflict) { ok = false; std::fprintf(stderr, "  Test 204 row failed: %s\n", r.name); }
    }
    RecordResult(ok, "Test 204: --gui + --gui-local, --gui-local + --monitor/--once and --gui + a one-shot command are usage errors; the rest stays valid");
}

// F6 last-fix: the window's idle VRAM read is not reused for another adapter (luid 0 before the hardware read ends, then the real one).
void Test205() {
    using vegaflow::app::IdleVramNeedsRead;
    using std::chrono::milliseconds;
    struct Row { const char* name; bool have; uint64_t sampled, luid; int age_ms; bool read; };
    const Row rows[] = {
        {"no sample yet", false, 0, 7, 0, true},
        {"same adapter, fresh", true, 7, 7, 500, false},
        {"same adapter, 2 s old", true, 7, 7, 2000, true},
        {"luid 0 cached, real luid arrives at once", true, 0, 7, 100, true},
        {"luid 0 cached and still 0, fresh", true, 0, 0, 100, false},
        {"adapter changed back", true, 7, 0, 100, true},
    };
    bool ok = true;
    for (const Row& r : rows) {
        if (IdleVramNeedsRead(r.have, r.sampled, r.luid, milliseconds(r.age_ms)) != r.read) { ok = false; std::fprintf(stderr, "  Test 205 row failed: %s\n", r.name); }
    }
    RecordResult(ok, "Test 205: idle VRAM sample is re-read when none, adapter changed or 2 s old; reused otherwise");
}

} // namespace vftest
