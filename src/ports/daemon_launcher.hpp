#pragma once
// Port: starts the daemon elevated from the unelevated GUI, so session/remote_lifecycle can be tested with a fake.
// The real one is windows/daemon_launcher: the installer's scheduled task first (no prompt), the UAC "runas" otherwise.
// One call is one attempt: nothing here retries.

namespace vegaflow::ports {

enum class LaunchOutcome {
    Started,   // the elevated process was created or the scheduled task was triggered (it may still take seconds to open the pipe)
    Cancelled, // the person refused the UAC prompt
    Failed,    // anything else (the executable is missing, the shell refused)
};

class DaemonLauncher {
public:
    virtual ~DaemonLauncher() = default;
    // Blocks while a UAC prompt is open: call it from a worker thread, never from the window thread.
    virtual LaunchOutcome Launch() = 0;
};

} // namespace vegaflow::ports
