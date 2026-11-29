#include "windows/ipc_pipe_server.hpp"

#include <sddl.h>

#include <atomic>
#include <cstring>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <vector>

#include "model/ipc_protocol.hpp"
#include "windows/ipc_pipe_security.hpp"
#include "windows/unique_handle.hpp"

namespace vegaflow {

namespace {

constexpr size_t kMaxFrame = ipc::kHeaderBytes + ipc::kMaxPayloadBytes;
constexpr DWORD kPipeBuffer = static_cast<DWORD>(ipc::kMaxResponsePayloadBytes + ipc::kHeaderBytes);

enum class WaitResult { Done, Timeout, Stopped, Failed };

} // namespace

struct IpcPipeServer::Impl {
    std::mutex handler_mutex;
    IpcHandler* handler; // nulled by Stop() before it waits; guarded by handler_mutex
    std::shared_ptr<IpcHandler> owned; // optional shared ownership of *handler; never reset by Stop(), dies with the last thread
    IpcPipeServerOptions options;
    std::wstring name;
    DaemonFacts daemon;
    UniqueHandle pipe;
    UniqueHandle stop_event;
    UniqueHandle io_event;
    UniqueHandle thread;
    std::atomic<bool> started{false};
    std::atomic<bool> finished{false};
    bool stopping = false; // guarded by the single caller of Start/Stop

    Impl(IpcHandler& h, IpcPipeServerOptions o) : handler(&h), options(std::move(o)) {}
    Impl(std::shared_ptr<IpcHandler> h, IpcPipeServerOptions o) : handler(h.get()), owned(std::move(h)), options(std::move(o)) {}

    // A throwing callback must not take the elevated daemon down.
    void Log(const char* text) const {
        try {
            if (options.log) options.log(text);
        } catch (...) {
        }
    }

    // Waits for the overlapped operation; on timeout or stop it cancels it and drains it so `ov` is free again.
    WaitResult Wait(OVERLAPPED& ov, DWORD timeout_ms, DWORD* transferred, DWORD* error) {
        *error = ERROR_SUCCESS;
        const HANDLE handles[2] = {io_event.get(), stop_event.get()};
        const DWORD w = WaitForMultipleObjects(2, handles, FALSE, timeout_ms);
        WaitResult result = WaitResult::Done;
        if (w == WAIT_OBJECT_0 + 1) result = WaitResult::Stopped;
        else if (w == WAIT_TIMEOUT) result = WaitResult::Timeout;
        else if (w != WAIT_OBJECT_0) result = WaitResult::Failed;
        if (result != WaitResult::Done) {
            CancelIoEx(pipe.get(), &ov);
            GetOverlappedResult(pipe.get(), &ov, transferred, TRUE);
            return result;
        }
        if (!GetOverlappedResult(pipe.get(), &ov, transferred, FALSE)) *error = GetLastError();
        return WaitResult::Done;
    }

    // ConnectNamedPipe on the one instance. Done = a client is connected.
    WaitResult Connect() {
        OVERLAPPED ov{};
        ov.hEvent = io_event.get();
        ResetEvent(io_event.get());
        if (ConnectNamedPipe(pipe.get(), &ov)) return WaitResult::Done;
        const DWORD err = GetLastError();
        if (err == ERROR_PIPE_CONNECTED) return WaitResult::Done;
        if (err != ERROR_IO_PENDING) return WaitResult::Failed;
        DWORD n = 0, e = 0;
        const WaitResult r = Wait(ov, INFINITE, &n, &e);
        if (r == WaitResult::Done && e != ERROR_SUCCESS) return WaitResult::Failed;
        return r;
    }

    enum class Read { Frame, Closed, TooBig, Timeout, Stopped, Failed };

    Read ReadFrame(std::vector<uint8_t>& buf, DWORD timeout_ms) {
        buf.assign(kMaxFrame, 0);
        OVERLAPPED ov{};
        ov.hEvent = io_event.get();
        ResetEvent(io_event.get());
        DWORD got = 0, err = ERROR_SUCCESS;
        if (!ReadFile(pipe.get(), buf.data(), static_cast<DWORD>(buf.size()), nullptr, &ov)) {
            err = GetLastError();
            if (err == ERROR_IO_PENDING) {
                const WaitResult r = Wait(ov, timeout_ms, &got, &err);
                if (r == WaitResult::Timeout) return Read::Timeout;
                if (r == WaitResult::Stopped) return Read::Stopped;
                if (r == WaitResult::Failed) return Read::Failed;
            }
        } else if (!GetOverlappedResult(pipe.get(), &ov, &got, TRUE)) {
            err = GetLastError();
        }
        if (err == ERROR_MORE_DATA) return Read::TooBig;
        if (err != ERROR_SUCCESS) return err == ERROR_BROKEN_PIPE || err == ERROR_PIPE_NOT_CONNECTED ? Read::Closed : Read::Failed;
        buf.resize(got);
        return Read::Frame;
    }

    bool WriteFrame(const std::vector<uint8_t>& bytes) {
        OVERLAPPED ov{};
        ov.hEvent = io_event.get();
        ResetEvent(io_event.get());
        DWORD done = 0, err = ERROR_SUCCESS;
        if (!WriteFile(pipe.get(), bytes.data(), static_cast<DWORD>(bytes.size()), nullptr, &ov)) {
            if (GetLastError() != ERROR_IO_PENDING) return false;
            if (Wait(ov, options.frame_timeout_ms, &done, &err) != WaitResult::Done || err != ERROR_SUCCESS) return false;
        } else if (!GetOverlappedResult(pipe.get(), &ov, &done, TRUE)) {
            return false;
        }
        return done == bytes.size();
    }

    // The token check of the connected client. Impersonation exists only to open the token and is dropped at once.
    // Windows refuses to impersonate a pipe client before the server has read from the pipe (ERROR_CANNOT_IMPERSONATE),
    // so the first frame is read into memory first; it is neither decoded nor answered unless this check passes.
    bool ClientPasses() {
        if (!ImpersonateNamedPipeClient(pipe.get())) {
            Log("deny: cannot impersonate");
            return false;
        }
        // Reverts on every path out of this scope, also on an exception; the explicit call below reports a failure.
        struct RevertGuard {
            bool active = true;
            bool Revert() {
                if (!active) return true;
                active = false;
                return RevertToSelf() != FALSE;
            }
            ~RevertGuard() { Revert(); }
        } guard;
        UniqueHandle token;
        // OpenAsSelf: the client may connect at identification level, which is all this needs.
        const BOOL opened = OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, token.put());
        if (!guard.Revert()) {
            // A thread that cannot revert must not go on serving: stop everything.
            Log("fatal: cannot revert impersonation");
            SetEvent(stop_event.get());
            return false;
        }
        if (!opened || !token) {
            Log("deny: cannot open client token");
            return false;
        }
        const auto facts = ReadClientFacts(token.get());
        if (!facts) {
            Log("deny: cannot read client token");
            return false;
        }
        const char* why = ClientDenyReason(*facts, daemon);
        if (why[0] != '\0') {
            Log((std::string("deny: ") + why).c_str());
            return false;
        }
        return true;
    }

    ipc::Response Answer(const ipc::Request& request) {
        ipc::Response rsp;
        try {
            IpcHandler* h = nullptr;
            std::shared_ptr<IpcHandler> keep; // holds the handler alive for the whole call, even if Stop() gave up
            {
                std::lock_guard<std::mutex> lock(handler_mutex);
                h = handler;
                keep = owned;
            }
            if (!h) throw std::runtime_error("stopped"); // refused below
            rsp = h->Handle(request);
        } catch (...) {
            rsp = {};
            rsp.ok = false;
            rsp.reason = ipc::Reject::Refused;
        }
        rsp.request_id = request.request_id;
        rsp.op = request.op;
        return rsp;
    }

    static uint32_t HeaderRequestId(const std::vector<uint8_t>& frame) {
        if (frame.size() < ipc::kHeaderBytes) return 0;
        uint32_t id = 0;
        for (int i = 0; i < 4; ++i) id |= static_cast<uint32_t>(frame[8 + i]) << (8 * i);
        return id;
    }

    // Serves the connected client until it leaves, errs, is cut or the server stops. Returns after a DisconnectNamedPipe-worthy end.
    // Returns true if the peer is already gone (or the server stops), false if the server cut the connection.
    bool Serve() {
        std::vector<uint8_t> frame;
        bool first = true;
        unsigned invalid = 0;
        while (true) {
            const Read r = ReadFrame(frame, first ? options.frame_timeout_ms : options.idle_timeout_ms);
            if (r == Read::Closed || r == Read::Stopped) return true;
            if (r == Read::TooBig) { Log("cut: frame too large"); return false; }
            if (r == Read::Timeout) { Log(first ? "cut: no frame in time" : "cut: idle"); return false; }
            if (r == Read::Failed) { Log("cut: read failed"); return false; }
            if (first) {
                first = false;
                if (!ClientPasses()) return true; // no answer, nothing to wait for
            }
            std::optional<std::vector<uint8_t>> out;
            const ipc::DecodeRequestResult decoded = ipc::DecodeRequest(frame.data(), frame.size());
            if (decoded.reason == ipc::Reject::None) {
                invalid = 0;
                out = ipc::EncodeResponse(Answer(decoded.request));
                if (!out) {
                    ipc::Response refused;
                    refused.request_id = decoded.request.request_id;
                    refused.op = decoded.request.op;
                    refused.ok = false;
                    refused.reason = ipc::Reject::Refused;
                    out = ipc::EncodeResponse(refused);
                }
            } else {
                if (++invalid >= options.max_invalid_in_a_row) { Log("cut: too many invalid frames"); return false; }
                ipc::Response rejected;
                rejected.request_id = HeaderRequestId(frame);
                rejected.ok = false;
                rejected.reason = decoded.reason;
                out = ipc::EncodeResponse(rejected);
            }
            if (!out || !WriteFrame(*out)) { Log("cut: write failed"); return true; }
        }
    }

    void Run() {
        while (WaitForSingleObject(stop_event.get(), 0) == WAIT_TIMEOUT) {
            const WaitResult c = Connect();
            if (c == WaitResult::Stopped) break;
            if (c != WaitResult::Done) {
                Log("accept failed");
                if (WaitForSingleObject(stop_event.get(), 100) != WAIT_TIMEOUT) break; // never spin
                DisconnectNamedPipe(pipe.get());
                continue;
            }
            if (!Serve()) {
                // We cut it: give the client a short, bounded time to read what was written and close (a read that
                // ends in ERROR_BROKEN_PIPE) before disconnecting; then disconnect anyway. Never a blocking flush.
                std::vector<uint8_t> ignored;
                ReadFrame(ignored, options.linger_ms);
            }
            DisconnectNamedPipe(pipe.get());
        }
        finished = true;
    }

    // The thread owns one heap-allocated shared_ptr, so the state outlives a server that gave up waiting.
    static DWORD WINAPI ThreadMain(LPVOID p) {
        std::unique_ptr<std::shared_ptr<Impl>> self(static_cast<std::shared_ptr<Impl>*>(p));
        try {
            (*self)->Run();
        } catch (...) {
            (*self)->finished = true;
        }
        return 0;
    }
};

IpcPipeServer::IpcPipeServer(IpcHandler& handler, IpcPipeServerOptions options)
    : impl_(std::make_shared<Impl>(handler, std::move(options))) {}

IpcPipeServer::IpcPipeServer(std::shared_ptr<IpcHandler> handler, IpcPipeServerOptions options)
    : impl_(std::make_shared<Impl>(std::move(handler), std::move(options))) {}

IpcPipeServer::~IpcPipeServer() { Stop(); }

bool IpcPipeServer::running() const { return impl_->started && !impl_->finished; }
std::wstring IpcPipeServer::pipe_name() const { return impl_->name; }

bool IpcPipeServer::Start(std::string* error) {
    if (impl_->started) {
        if (error) *error = "already started"; // the live handles are not touched
        return false;
    }
    auto fail = [&](const char* text) {
        if (error) *error = text;
        impl_->pipe.reset();
        impl_->stop_event.reset();
        impl_->io_event.reset();
        return false;
    };
    Impl& s = *impl_;

    const auto daemon = ReadDaemonFacts();
    if (!daemon) return fail("cannot read the daemon's token");
    s.daemon = *daemon;
    s.name = s.options.pipe_name.empty() ? PipeNameForSession(s.daemon.session_id) : s.options.pipe_name;

    const std::string sddl = BuildPipeSddl(s.daemon.user_sid);
    if (sddl.empty()) return fail("bad user SID");
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorA(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr))
        return fail("cannot build the pipe security descriptor");
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = sd;
    sa.bInheritHandle = FALSE;

    s.pipe.reset(CreateNamedPipeW(s.name.c_str(),
                                  PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                  PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                                  1, kPipeBuffer, kPipeBuffer, 0, &sa));
    const DWORD create_error = GetLastError();
    LocalFree(sd);
    if (!s.pipe) {
        return fail(create_error == ERROR_ACCESS_DENIED || create_error == ERROR_PIPE_BUSY
                        ? "the pipe name is already taken by another process"
                        : "cannot create the pipe");
    }

    s.stop_event.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    s.io_event.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!s.stop_event || !s.io_event) return fail("cannot create events");

    auto arg = std::make_unique<std::shared_ptr<Impl>>(impl_);
    s.thread.reset(CreateThread(nullptr, 0, Impl::ThreadMain, arg.get(), 0, nullptr));
    if (!s.thread) return fail("cannot create the thread");
    arg.release(); // the thread owns it now
    s.started = true;
    return true;
}

void IpcPipeServer::Stop() {
    Impl& s = *impl_;
    if (!s.started || s.stopping) return;
    s.stopping = true;
    {
        // From here on the server thread can no longer reach the handler: a request that arrives answers Refused.
        std::lock_guard<std::mutex> lock(s.handler_mutex);
        s.handler = nullptr;
    }
    SetEvent(s.stop_event.get());
    if (WaitForSingleObject(s.thread.get(), s.options.stop_wait_ms) != WAIT_OBJECT_0) {
        s.Log("stop: thread did not end in time, cancelling its I/O");
        CancelSynchronousIo(s.thread.get());
        if (WaitForSingleObject(s.thread.get(), 1000) != WAIT_OBJECT_0) {
            // Stuck inside a handler call that began before Stop(): the thread keeps the state alive (the Impl, with the
            // shared handler and every handle) and this object lets go of its reference. The thread's HANDLE stays owned
            // by the Impl and is closed when the thread drops the last reference: no leak. No new call reaches the handler.
            s.Log("stop: thread still running, detached");
            return;
        }
    }
    s.thread.reset();
    s.pipe.reset();
    s.io_event.reset();
    s.stop_event.reset();
}

} // namespace vegaflow
