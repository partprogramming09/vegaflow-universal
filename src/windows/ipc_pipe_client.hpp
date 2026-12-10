#pragma once
// F6.4a: the named-pipe CLIENT of the GUI (not elevated) towards the elevated daemon. It connects to the session's pipe with
// exactly the access the server grants (kPipeClientAccess), proves WHO is at the other end before it sends a single byte
// (the owner of the pipe process must be elevated, run as the same user and be the same .exe as this process: a
// squatter that created the name first fails that), then moves one request and one response at a time with deadlines.
//
// THREADS: one request at a time per client (an internal mutex serializes callers). Use it from a transport thread, never
// from the window thread: Request() and EnsureConnected() block for up to the deadline they are given.
// RECONNECTION: any failure to connect, and any Broken/Timeout on an open connection, closes it and starts the back-off of
// ipc_pipe_client_policy (250 ms ... 5 s). A later call waits for the back-off only if that fits in its own deadline;
// otherwise it returns the last error at once. A successful connection starts the back-off over.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "model/ipc_protocol.hpp"
#include "windows/ipc_pipe_client_policy.hpp"

namespace vegaflow {

// Closed set of failures.
enum class IpcClientError {
    NotRunning,       // the pipe does not exist (daemon not started)
    Busy,             // the pipe exists but its only instance stayed taken until the deadline
    AccessDenied,     // Windows refused the open: never retried inside the call
    ServerNotTrusted, // the process behind the pipe is not our daemon; nothing was sent
    Timeout,          // no answer (or no way to write) before the deadline; the connection is dropped
    BadReply,         // answer of another request, malformed, too big; the connection is dropped
    Broken,           // the pipe broke or another system error; the connection is dropped
};
const char* IpcClientErrorName(IpcClientError error);

struct IpcStatus {
    bool ok = true;
    IpcClientError error = IpcClientError::Broken; // meaningful only when !ok
    std::string detail;                            // fixed words, never data from the server
    explicit operator bool() const { return ok; }
};

struct IpcResponseResult : IpcStatus {
    ipc::Response response; // meaningful only when ok
};

struct IpcPipeClientOptions {
    std::wstring pipe_name;                 // empty = PipeNameForSession(this process's session); tests inject their own
    std::function<uint64_t()> clock;        // milliseconds, monotonic; empty = GetTickCount64 (drives the back-off only)
    // Tests only: edits the facts read about the server before the trust rule sees them (to play a squatter).
    std::function<void(ipcclient::ServerFacts&)> server_facts_hook;
};

class IpcPipeClient {
public:
    static constexpr DWORD kDefaultTimeoutMs = 5000;

    explicit IpcPipeClient(IpcPipeClientOptions options = {});
    ~IpcPipeClient();
    IpcPipeClient(const IpcPipeClient&) = delete;
    IpcPipeClient& operator=(const IpcPipeClient&) = delete;

    // Connects and verifies the server if not connected, within timeout_ms. Does not send anything.
    IpcStatus EnsureConnected(DWORD timeout_ms = kDefaultTimeoutMs);
    // Sends `request` (with this client's own, growing request id; the caller's id is ignored) and waits for the matching
    // answer. Connects first if needed. The whole call, connection included, takes at most about timeout_ms.
    IpcResponseResult Request(const ipc::Request& request, DWORD timeout_ms = kDefaultTimeoutMs);
    bool connected() const;
    // Wakes every wait of this client (the reconnect back-off, WaitNamedPipe, a read or write in flight), now and from then on:
    // each returns within ~50 ms with ok=false, error Broken and detail "cancelled" (no new enum: the protocol stays as is).
    // Safe from any thread, takes NO mutex, idempotent. There is no reset: a cancelled client stays cancelled; destroy it.
    // The caller must keep the client alive until Cancel() has returned.
    void Cancel();
    // Idempotent; waits for a request in flight on another thread (bounded by its deadline).
    void Close();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace vegaflow
