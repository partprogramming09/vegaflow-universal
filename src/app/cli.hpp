#pragma once
// Command line: option parsing and the one-shot commands that run and exit.

#include <optional>
#include <string>

namespace vegaflow::app {

struct CliOptions {
    bool status_flag = false;
    bool dry_run_flag = false;
    bool observe_flag = false; // --observe: open without any automatic change (same as safe mode); for looking at the GUI
    bool once_flag = false;
    bool elevate_flag = false;
    bool purge_now_flag = false;
    bool mpo_disable_flag = false;
    bool mpo_restore_flag = false;
    bool shader_cache_force_flag = false;
    bool shader_cache_default_flag = false;
    bool mem_compression_off_flag = false;
    bool mem_compression_on_flag = false;
    bool apu_gpu_priority_flag = false;
    bool apu_balanced_flag = false;
    bool vram_override_flag = false;
    bool vram_restore_flag = false;
    bool restore_registry_flag = false;
    bool recover_flag = false;
    bool create_restore_point_flag = false;
    bool monitor_flag = false;
    bool gui_flag = false;
    bool daemon_flag = false; // --daemon: the default mode said out loud (RunDaemon); scheduled tasks start with it
    bool ipc_flag = false;    // --ipc: accepted for old scripts. With --daemon the pipe is already served; with --gui it changes nothing
    bool no_ipc_flag = false; // --no-ipc: the daemon does not serve the GUI<->daemon pipe (F6.5); only valid in daemon mode
    bool gui_plain_flag = false; // --gui / -g given explicitly (gui_flag alone cannot tell it from --gui-local, which also sets gui_flag)
    bool gui_local_flag = false; // --gui-local: the old in-process, elevated window (debugging); also sets gui_flag
    bool system_info_flag = false;
    std::string dxvk_remove_path;
};

/// F6.5: `--gui` is the window as a client of the daemon's pipe (unelevated, no hardware access of its own).
/// `--gui-local` is the old in-process window (administrator, applies changes itself): kept for debugging.
inline bool IsRemoteGui(const CliOptions& opts) { return opts.gui_flag && !opts.gui_local_flag; }

/// Whether the daemon serves the GUI<->daemon pipe: with an explicit --daemon (or --ipc), unless --no-ipc; never in a one-shot or
/// simulated run (--once, --dry-run) nor in the window or monitor modes. With no flags at all it does not: the process relaunches
/// as --gui-local (RunOneShotCommand), the old window. Pure, so the unit tests reach it.
inline bool DaemonServesPipe(const CliOptions& opts) {
    if (opts.gui_flag || opts.monitor_flag || opts.no_ipc_flag) return false;
    if (opts.ipc_flag) return true; // an explicit --ipc with --once/--dry-run is a usage error (ModeFlagConflict)
    return opts.daemon_flag && !opts.once_flag && !opts.dry_run_flag;
}

/// True when the command line asks for a command that does its work and exits (RunOneShotCommand), not for a long-running mode.
inline bool HasOneShotCommand(const CliOptions& o) {
    return o.status_flag || o.system_info_flag || o.purge_now_flag || o.mpo_disable_flag || o.mpo_restore_flag || o.shader_cache_force_flag ||
           o.shader_cache_default_flag || o.mem_compression_off_flag || o.mem_compression_on_flag || o.apu_gpu_priority_flag ||
           o.apu_balanced_flag || o.vram_override_flag || o.vram_restore_flag || o.restore_registry_flag || o.recover_flag ||
           o.create_restore_point_flag || !o.dxvk_remove_path.empty();
}

/// Usage error for a combination of mode flags, or nullptr when there is none. Pure, so the unit tests reach it
/// (cli.cpp is daemon-only code and is not linked into the test suite).
inline const char* ModeFlagConflict(const CliOptions& opts) {
    if (opts.daemon_flag && opts.gui_flag) return "--daemon cannot be combined with --gui";
    if (opts.daemon_flag && opts.monitor_flag) return "--daemon cannot be combined with --monitor";
    if (opts.ipc_flag && opts.no_ipc_flag) return "--ipc cannot be combined with --no-ipc";
    if (opts.gui_plain_flag && opts.gui_local_flag) return "--gui cannot be combined with --gui-local (pick the daemon's window or the old local one)";
    if (opts.gui_local_flag && opts.monitor_flag) return "--gui-local cannot be combined with --monitor";
    if (opts.gui_local_flag && opts.once_flag) return "--gui-local cannot be combined with --once";
    if (opts.gui_local_flag && opts.ipc_flag) return "--gui-local cannot be combined with --ipc";
    if (opts.gui_local_flag && opts.no_ipc_flag) return "--gui-local cannot be combined with --no-ipc";
    // F6.5: --gui is the pipe client; it asks the daemon for everything, so these make no sense with it.
    if (IsRemoteGui(opts)) {
        if (opts.observe_flag) return "--observe cannot be combined with --gui (the daemon decides; use --gui-local --observe)";
        if (opts.elevate_flag) return "--elevate cannot be combined with --gui (the GUI never elevates; use --gui-local)";
        if (opts.monitor_flag) return "--monitor cannot be combined with --gui";
        if (opts.dry_run_flag) return "--dry-run cannot be combined with --gui (the daemon decides; use --gui-local --dry-run)";
        if (opts.once_flag) return "--once cannot be combined with --gui";
        if (opts.no_ipc_flag) return "--no-ipc cannot be combined with --gui";
        if (HasOneShotCommand(opts)) return "--gui cannot be combined with a one-shot command (--status, --mpo-disable, ...); run the command without --gui";
    }
    if (opts.no_ipc_flag && opts.monitor_flag) return "--no-ipc cannot be combined with --monitor";
    if (opts.ipc_flag && opts.monitor_flag) return "--ipc cannot be combined with --monitor";
    if (opts.ipc_flag && opts.dry_run_flag) return "--ipc cannot be combined with --dry-run";
    if (opts.ipc_flag && opts.once_flag) return "--ipc cannot be combined with --once";
    return nullptr;
}

/// Whether RunOneShotCommand relaunches this process through UAC (runas): not for a simulated run, a status report or the
/// remote GUI, which must never elevate. Pure, so the unit tests reach it.
inline bool ShouldRelaunchElevated(const CliOptions& opts, bool already_elevated) {
    return !opts.dry_run_flag && !opts.status_flag && !already_elevated && !IsRemoteGui(opts);
}

/// True when the process is already elevated and the command line asked for nothing else to run (a bare --elevate). Pure, so
/// the unit tests reach it; --daemon and --ipc ask for the daemon, so they are not "nothing".
inline bool NothingToRunAfterElevate(const CliOptions& opts) {
    return !opts.gui_flag && !opts.daemon_flag && !opts.ipc_flag && !opts.no_ipc_flag && !opts.status_flag && !opts.purge_now_flag && !opts.monitor_flag &&
           !opts.mpo_disable_flag && !opts.mpo_restore_flag && !opts.shader_cache_force_flag && !opts.shader_cache_default_flag &&
           !opts.mem_compression_off_flag && !opts.mem_compression_on_flag && !opts.apu_gpu_priority_flag && !opts.apu_balanced_flag &&
           !opts.vram_override_flag && !opts.vram_restore_flag && !opts.restore_registry_flag && !opts.recover_flag &&
           !opts.create_restore_point_flag && !opts.once_flag && !opts.dry_run_flag && !opts.observe_flag && opts.dxvk_remove_path.empty();
}

/// Parses argv into `opts`. Returns an exit code if the process must exit right away (e.g. --help).
std::optional<int> ParseCommandLine(int argc, char* argv[], CliOptions& opts);

/// Runs the commands that do their work and exit (--system-info, --status, --purge-now, --mpo-*, ...).
/// Returns the exit code if one ran, or std::nullopt when the daemon must keep starting.
std::optional<int> RunOneShotCommand(const CliOptions& opts, int argc, char* argv[]);

} // namespace vegaflow::app
