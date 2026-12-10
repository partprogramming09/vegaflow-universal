#pragma once
// F6.4c/F2: starts this same executable elevated as the daemon: first through the installer's scheduled task `VegaFlow` (no prompt, only
// when the task runs THIS exe with `--daemon`), otherwise as `--daemon --ipc` through the shell's "runas" verb (one UAC prompt per call).

#include "ports/daemon_launcher.hpp"

namespace vegaflow {

class WindowsDaemonLauncher final : public ports::DaemonLauncher {
public:
    // dry_run: reports Started without creating any process (the project rule for anything that changes the system).
    explicit WindowsDaemonLauncher(bool dry_run = false) : dry_run_(dry_run) {}
    // Task first; any failure there falls through to ShellExecuteExW(verb "runas"), once. ERROR_CANCELLED (the person said no in the
    // UAC prompt) is Cancelled, any other failure Failed.
    ports::LaunchOutcome Launch() override;

private:
    bool dry_run_ = false;
};

} // namespace vegaflow
