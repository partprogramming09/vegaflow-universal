#pragma once
// F6.4c/F2: starts this same executable elevated as the daemon: first through the installer's scheduled task `VegaFlow` (no prompt, only
// when the task runs THIS exe with `--daemon`), otherwise as `--daemon --ipc` through the shell's "runas" verb (one UAC prompt per call).

#include <string>

#include "ports/daemon_launcher.hpp"

struct ITaskDefinition;

namespace vegaflow {

// True when the first action of the task is an exec of `own_exe` with exactly `--daemon`.
bool IsOwnDaemonAction(ITaskDefinition* definition, const std::wstring& own_exe);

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
