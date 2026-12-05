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

    const bool ok = !ModeFlagConflict(none) && !ModeFlagConflict(daemon) && !ModeFlagConflict(daemon_dry) &&
                    ModeFlagConflict(daemon_gui) && ModeFlagConflict(daemon_monitor) && !ModeFlagConflict(gui_only) &&
                    ModeFlagConflict(monitor_gui) && !none.daemon_flag;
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

    // F6.5: --gui never elevates (it is the pipe client); the daemon relaunches with runas as before.
    CliOptions gui;  gui.gui_flag = true;
    CliOptions daemon_default;  // no mode flags: the daemon
    const bool relaunch = !vegaflow::app::ShouldRelaunchElevated(gui, false) && vegaflow::app::ShouldRelaunchElevated(daemon_default, false) &&
                          vegaflow::app::ShouldRelaunchElevated(ipc, false) && !vegaflow::app::ShouldRelaunchElevated(ipc_gui, false) &&
                          !vegaflow::app::ShouldRelaunchElevated(ipc_dry, false);
    RecordResult(relaunch, "Test 181c: the daemon relaunches with runas; --gui and --gui --ipc never elevate (pipe client)");
}

// F6.5: --gui is the pipe client, --daemon serves the pipe by default, --no-ipc turns it off.
void Test202() {
    using vegaflow::app::CliOptions;
    using vegaflow::app::DaemonServesPipe;
    using vegaflow::app::ModeFlagConflict;
    using vegaflow::app::ShouldRelaunchElevated;

    auto make = [](auto fn) { CliOptions o; fn(o); return o; };
    const CliOptions none;
    const CliOptions gui = make([](CliOptions& o) { o.gui_flag = true; });
    const CliOptions gui_ipc = make([](CliOptions& o) { o.gui_flag = true; o.ipc_flag = true; }); // old scripts: same as --gui
    const CliOptions daemon = make([](CliOptions& o) { o.daemon_flag = true; });
    const CliOptions daemon_no_ipc = make([](CliOptions& o) { o.daemon_flag = true; o.no_ipc_flag = true; });
    const CliOptions daemon_once = make([](CliOptions& o) { o.daemon_flag = true; o.once_flag = true; });
    const CliOptions daemon_dry = make([](CliOptions& o) { o.daemon_flag = true; o.dry_run_flag = true; });
    const CliOptions daemon_observe = make([](CliOptions& o) { o.daemon_flag = true; o.observe_flag = true; });
    const CliOptions ipc_alone = make([](CliOptions& o) { o.ipc_flag = true; });
    const CliOptions no_ipc_alone = make([](CliOptions& o) { o.no_ipc_flag = true; });

    // Who is the window, who serves the pipe.
    RecordResult(gui.gui_flag && gui_ipc.gui_flag && !daemon.gui_flag && !none.gui_flag,
                 "Test 202a: --gui (with or without the no-op --ipc) is the window; the daemon and no flags are not");
    RecordResult(DaemonServesPipe(daemon) && DaemonServesPipe(daemon_observe) && DaemonServesPipe(ipc_alone) && !DaemonServesPipe(daemon_no_ipc) &&
                     !DaemonServesPipe(daemon_once) && !DaemonServesPipe(daemon_dry) && !DaemonServesPipe(none) && !DaemonServesPipe(no_ipc_alone) &&
                     !DaemonServesPipe(gui),
                 "Test 202b: --daemon serves the pipe by default; --no-ipc, --once, --dry-run, no flags (as before) and the windows do not");

    // Valid combinations.
    const bool valid = !ModeFlagConflict(gui) && !ModeFlagConflict(gui_ipc) && !ModeFlagConflict(daemon) &&
                       !ModeFlagConflict(daemon_no_ipc) && !ModeFlagConflict(daemon_once) && !ModeFlagConflict(daemon_dry) &&
                       !ModeFlagConflict(daemon_observe) && !ModeFlagConflict(no_ipc_alone) && !ModeFlagConflict(ipc_alone);
    RecordResult(valid, "Test 202c: --gui, --gui --ipc, --daemon (with --no-ipc/--once/--dry-run/--observe), --ipc and --no-ipc alone are valid");

    // Conflicts.
    auto with = [&](CliOptions base, auto fn) { fn(base); return ModeFlagConflict(base) != nullptr; };
    const bool conflicts =
        with(gui, [](CliOptions& o) { o.observe_flag = true; }) && with(gui, [](CliOptions& o) { o.elevate_flag = true; }) &&
        with(gui, [](CliOptions& o) { o.dry_run_flag = true; }) && with(gui, [](CliOptions& o) { o.once_flag = true; }) &&
        with(gui, [](CliOptions& o) { o.monitor_flag = true; }) && with(gui, [](CliOptions& o) { o.no_ipc_flag = true; }) &&
        with(gui, [](CliOptions& o) { o.daemon_flag = true; }) &&
        with(daemon, [](CliOptions& o) { o.ipc_flag = true; o.no_ipc_flag = true; }) && with(daemon, [](CliOptions& o) { o.monitor_flag = true; }) &&
        with(no_ipc_alone, [](CliOptions& o) { o.monitor_flag = true; }) && with(daemon, [](CliOptions& o) { o.ipc_flag = true; o.once_flag = true; });
    RecordResult(conflicts, "Test 202d: --gui with --observe/--elevate/--dry-run/--once/--monitor/--no-ipc/--daemon, --ipc with --no-ipc, are usage errors");

    // Elevation: only the daemon relaunches; --gui, --status, --dry-run and an elevated process never do.
    const bool relaunch = ShouldRelaunchElevated(daemon, false) && ShouldRelaunchElevated(none, false) &&
                          !ShouldRelaunchElevated(gui, false) && !ShouldRelaunchElevated(gui_ipc, false) && !ShouldRelaunchElevated(daemon_dry, false) &&
                          !ShouldRelaunchElevated(daemon, true);
    RecordResult(relaunch, "Test 202e: --daemon and a bare options struct relaunch through UAC; --gui, --dry-run and an elevated process do not");
    CliOptions elevate_no_ipc;  elevate_no_ipc.elevate_flag = true;  elevate_no_ipc.no_ipc_flag = true;
    RecordResult(!vegaflow::app::NothingToRunAfterElevate(elevate_no_ipc), "Test 202f: --elevate --no-ipc (already elevated) still starts the daemon");
}

// F6 last-fix: --gui with a one-shot command is a usage error.
void Test204() {
    using vegaflow::app::CliOptions;
    using vegaflow::app::ModeFlagConflict;
    auto make = [](auto fn) { CliOptions o; fn(o); return o; };
    const CliOptions gui = make([](CliOptions& o) { o.gui_flag = true; });
    struct Row { const char* name; CliOptions opts; bool conflict; };
    const Row rows[] = {
        {"--gui", gui, false},
        {"--gui --mpo-disable", make([](CliOptions& o) { o = CliOptions(); o.gui_flag = true; o.mpo_disable_flag = true; }), true},
        {"--gui --status", make([](CliOptions& o) { o.gui_flag = true; o.status_flag = true; }), true},
        {"--gui --purge-now", make([](CliOptions& o) { o.gui_flag = true; o.purge_now_flag = true; }), true},
        {"--gui --dxvk-remove X", make([](CliOptions& o) { o.gui_flag = true; o.dxvk_remove_path = "X"; }), true},
        {"--mpo-disable alone", make([](CliOptions& o) { o.mpo_disable_flag = true; }), false},
    };
    bool ok = true;
    for (const Row& r : rows) {
        if ((ModeFlagConflict(r.opts) != nullptr) != r.conflict) { ok = false; std::fprintf(stderr, "  Test 204 row failed: %s\n", r.name); }
    }
    RecordResult(ok, "Test 204: --gui + a one-shot command is a usage error; --gui alone and a one-shot command alone stay valid");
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

// A2: a start with no arguments (double-click) is --gui: the window, never elevated, no pipe served, no conflict; with arguments nothing changes.
void Test213() {
    using vegaflow::app::ApplyBareStartDefault;
    using vegaflow::app::CliOptions;
    using vegaflow::app::DaemonServesPipe;
    using vegaflow::app::HasOneShotCommand;
    using vegaflow::app::ModeFlagConflict;
    using vegaflow::app::NothingToRunAfterElevate;
    using vegaflow::app::ShouldRelaunchElevated;

    CliOptions bare;  ApplyBareStartDefault(bare, 1);
    // The same answers whether or not the process is already elevated.
    const bool as_gui = bare.gui_flag && !ModeFlagConflict(bare) && !HasOneShotCommand(bare) && !DaemonServesPipe(bare) &&
                        !ShouldRelaunchElevated(bare, false) && !ShouldRelaunchElevated(bare, true);
    RecordResult(as_gui, "Test 213a: no arguments equals --gui: window flag set, no conflict, no pipe served, never relaunched through UAC (elevated or not)");

    // With any argument the default does not apply: each of these keeps today's meaning.
    struct Row { const char* name; CliOptions opts; };
    auto make = [](auto fn) { CliOptions o; fn(o); return o; };
    const Row rows[] = {
        {"--daemon", make([](CliOptions& o) { o.daemon_flag = true; })},
        {"--monitor", make([](CliOptions& o) { o.monitor_flag = true; })},
        {"--once", make([](CliOptions& o) { o.once_flag = true; })},
        {"--dry-run", make([](CliOptions& o) { o.dry_run_flag = true; })},
        {"--elevate", make([](CliOptions& o) { o.elevate_flag = true; })},
        {"--status", make([](CliOptions& o) { o.status_flag = true; })},
    };
    bool ok = true;
    for (const Row& r : rows) {
        CliOptions o = r.opts;
        ApplyBareStartDefault(o, 2);
        if (o.gui_flag) { ok = false; std::fprintf(stderr, "  Test 213b row failed: %s\n", r.name); }
    }
    CliOptions daemon = rows[0].opts;
    ApplyBareStartDefault(daemon, 2);
    ok = ok && DaemonServesPipe(daemon) && ShouldRelaunchElevated(daemon, false);
    RecordResult(ok, "Test 213b: with any argument (--daemon, --monitor, --once, --dry-run, --elevate, --status) the bare-start default does not apply");

    // A bare --elevate still relaunches and, once elevated, has nothing to run (it does not turn into the window).
    CliOptions elevate = rows[4].opts;
    ApplyBareStartDefault(elevate, 2);
    RecordResult(ShouldRelaunchElevated(elevate, false) && NothingToRunAfterElevate(elevate) && !elevate.gui_flag,
                 "Test 213c: --elevate alone still relaunches through UAC and has nothing to run once elevated");
}

// A2: the usage-error texts for --gui no longer point at an option that does not exist.
void Test214() {
    using vegaflow::app::CliOptions;
    using vegaflow::app::ModeFlagConflict;
    auto text = [](auto fn) { CliOptions o; o.gui_flag = true; fn(o); const char* c = ModeFlagConflict(o); return std::string(c ? c : ""); };
    const std::string texts[] = {
        text([](CliOptions& o) { o.observe_flag = true; }),
        text([](CliOptions& o) { o.elevate_flag = true; }),
        text([](CliOptions& o) { o.dry_run_flag = true; }),
        text([](CliOptions& o) { o.status_flag = true; }),
    };
    bool ok = true;
    for (const std::string& t : texts) {
        if (t.empty() || t.find("local") != std::string::npos) { ok = false; std::fprintf(stderr, "  Test 214 text failed: '%s'\n", t.c_str()); }
    }
    RecordResult(ok, "Test 214: every --gui usage error is reported and none points at a retired window option");
}

} // namespace vftest
