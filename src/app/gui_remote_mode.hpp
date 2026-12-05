#pragma once
// F6.4b: `--gui --ipc`: the GUI as a CLIENT of the daemon's named pipe, not elevated, with no hardware or registry access of
// its own. Since A2 this is the only window: `--gui`, and also a start with no arguments (double-click).
//
// THREADS: the window thread (this function's caller) never waits for the pipe. One transport thread, started here, is the only
// caller of IpcPipeClient. They meet in a session::remote::RemoteCache: the window reads its snapshots and queues orders (each
// callback answers at once with "Enviado…" or "Sin conexión con el daemon"); the transport thread sends the orders, reads the
// snapshots on the cache's schedule and writes the answers back, which reach the status bar through the same text channel.
// Local-only callbacks (AttachWake, NoteStatus, doctor, welcome) stay in the window process; the welcome mark lives in
// %LOCALAPPDATA%\VegaFlow\ because config\ is for administrators only.

namespace vegaflow::app {

// Name of this role's single-instance mutex: not the daemon's (Local\VegaFlowUniversal_SingleInstance).
inline constexpr const wchar_t* kRemoteGuiInstanceMutex = L"Local\\VegaFlowGui_SingleInstance";

// Returns the process exit code. Takes its own single-instance mutex and, if another remote GUI runs, focuses its window.
int RunGuiRemoteMode();

} // namespace vegaflow::app
