#pragma once
// Port: starts the daemon elevated (a UAC prompt) from the unelevated GUI, so session/remote_lifecycle can be tested with a fake.
// The real one is windows/daemon_launcher. One call is one attempt: nothing here retries.

namespace vegaflow::ports {

enum class LaunchOutcome {
    Started,   // the elevated process was created (it may still take seconds to open the pipe)
    Cancelled, // the person refused the UAC prompt
    Failed,    // anything else (the executable is missing, the shell refused)
};

class DaemonLauncher {
public:
    virtual ~DaemonLauncher() = default;
    // Blocks while the UAC prompt is open: call it from a worker thread, never from the window thread.
    virtual LaunchOutcome LaunchElevated() = 0;
};

} // namespace vegaflow::ports
