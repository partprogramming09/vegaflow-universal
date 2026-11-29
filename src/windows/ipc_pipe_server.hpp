#pragma once
// F6.3b: the named-pipe server inside the elevated daemon. It accepts one client at a time, checks the client's token
// before using a single byte it sent, decodes frames with the protocol of model/ipc_protocol.hpp and hands each request
// to an IpcHandler from its own thread only. It moves bytes; the handler decides and changes the system.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <functional>
#include <memory>
#include <string>

#include "ports/ipc_handler.hpp"

namespace vegaflow {

struct IpcPipeServerOptions {
    std::wstring pipe_name;           // empty = PipeNameForSession(this process's session); tests inject their own
    DWORD frame_timeout_ms = 5000;    // the first frame after a connection, and the write of every answer
    DWORD idle_timeout_ms = 60000;    // waiting for the next frame of a connected client
    DWORD stop_wait_ms = 5000;        // how long Stop() waits for the thread (then CancelSynchronousIo and 1 s more)
    DWORD linger_ms = 2000;           // after a cut: how long to let the client read and close before disconnecting
    unsigned max_invalid_in_a_row = 3;
    std::function<void(const std::string&)> log; // reasons only (fixed words), never data from the client
};

class IpcPipeServer {
public:
    // It is called only from the server's thread, one request at a time. Stop() withdraws it before waiting, so no call
    // starts after Stop(); a call already running when Stop() gives up may still finish, so `handler` must outlive it.
    IpcPipeServer(IpcHandler& handler, IpcPipeServerOptions options = {});
    // The server shares ownership of `handler`: the thread keeps it alive for as long as it exists, so a Stop() that gave up
    // waiting can never leave it calling a destroyed handler (the owner may drop its own reference at once).
    IpcPipeServer(std::shared_ptr<IpcHandler> handler, IpcPipeServerOptions options = {});
    ~IpcPipeServer();
    IpcPipeServer(const IpcPipeServer&) = delete;
    IpcPipeServer& operator=(const IpcPipeServer&) = delete;

    // Creates the pipe and the thread. False with `error` set (fixed text) if it cannot, in particular when another
    // process already owns the name: that instance is never reused.
    bool Start(std::string* error = nullptr);
    // Idempotent. Cancels pending I/O and joins the thread within stop_wait_ms.
    void Stop();

    bool running() const;
    std::wstring pipe_name() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

} // namespace vegaflow
