#include "windows/ipc_pipe_client.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>

#include <atomic>
#include <mutex>
#include <optional>
#include <vector>

#include "windows/ipc_pipe_security.hpp"
#include "windows/unique_handle.hpp"

namespace vegaflow {

const char* IpcClientErrorName(IpcClientError error) {
    switch (error) {
        case IpcClientError::NotRunning: return "NotRunning";
        case IpcClientError::Busy: return "Busy";
        case IpcClientError::AccessDenied: return "AccessDenied";
        case IpcClientError::ServerNotTrusted: return "ServerNotTrusted";
        case IpcClientError::Timeout: return "Timeout";
        case IpcClientError::BadReply: return "BadReply";
        case IpcClientError::Broken: return "Broken";
    }
    return "Broken";
}

namespace {

constexpr size_t kReadBuffer = ipc::kHeaderBytes + ipc::kMaxResponsePayloadBytes;

IpcStatus Failure(IpcClientError error, const char* detail) {
    IpcStatus s;
    s.ok = false;
    s.error = error;
    s.detail = detail;
    return s;
}

uint64_t RealNow() { return GetTickCount64(); }
DWORD Remaining(uint64_t deadline) {
    const uint64_t now = RealNow();
    return deadline > now ? static_cast<DWORD>(deadline - now) : 0;
}

std::wstring ImagePathOf(HANDLE process) {
    std::wstring path(32768, L'\0');
    DWORD len = static_cast<DWORD>(path.size());
    if (!QueryFullProcessImageNameW(process, 0, path.data(), &len)) return L"";
    path.resize(len);
    return path;
}

bool TokenIsElevated(HANDLE token, bool* elevated) {
    TOKEN_ELEVATION e{};
    DWORD len = 0;
    if (!GetTokenInformation(token, TokenElevation, &e, sizeof(e), &len)) return false;
    *elevated = e.TokenIsElevated != 0;
    return true;
}

std::optional<ipcclient::ClientFacts> ReadOwnFacts() {
    UniqueHandle token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, token.put())) return std::nullopt;
    auto sid = TokenUserSidText(token.get());
    if (!sid) return std::nullopt;
    return ipcclient::ClientFacts{*sid, ImagePathOf(GetCurrentProcess())};
}

// Who owns the other end: its token (user, elevation) and its image. Nothing here comes from bytes the server sent.
std::optional<ipcclient::ServerFacts> ReadServerFacts(HANDLE pipe) {
    ULONG pid = 0;
    if (!GetNamedPipeServerProcessId(pipe, &pid) || pid == 0) return std::nullopt;
    UniqueHandle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!process) return std::nullopt;
    UniqueHandle token;
    ipcclient::ServerFacts facts;
    if (!OpenProcessToken(process.get(), TOKEN_QUERY, token.put())) {
        if (GetLastError() != ERROR_ACCESS_DENIED) return std::nullopt;
        // Plan B: a Medium process cannot open the token of a High one. The owner of the pipe object stands in for it.
        PSID owner = nullptr;
        PSECURITY_DESCRIPTOR sd = nullptr;
        if (GetSecurityInfo(pipe, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr, nullptr, nullptr, &sd) != ERROR_SUCCESS)
            return std::nullopt;
        LPSTR text = nullptr;
        const BOOL converted = owner && ConvertSidToStringSidA(owner, &text);
        if (converted) {
            facts.user_sid = text;
            LocalFree(text);
        }
        LocalFree(sd);
        if (!converted) return std::nullopt;
        facts.owner_only = true;
        facts.image_path = ImagePathOf(process.get());
        return facts;
    }
    auto sid = TokenUserSidText(token.get());
    if (!sid || !TokenIsElevated(token.get(), &facts.elevated)) return std::nullopt;
    facts.user_sid = *sid;
    facts.image_path = ImagePathOf(process.get());
    return facts;
}

enum class Io { Done, Timeout, Failed };

// Finishes an overlapped read or write that was just started. On timeout it cancels and drains, so `ov` is free again.
Io Finish(HANDLE pipe, HANDLE event, OVERLAPPED& ov, BOOL started, uint64_t deadline, DWORD* n, DWORD* err) {
    *err = ERROR_SUCCESS;
    *n = 0;
    if (!started) {
        *err = GetLastError();
        if (*err != ERROR_IO_PENDING) return *err == ERROR_MORE_DATA ? Io::Done : Io::Failed;
        if (WaitForSingleObject(event, Remaining(deadline)) != WAIT_OBJECT_0) {
            CancelIoEx(pipe, &ov);
            GetOverlappedResult(pipe, &ov, n, TRUE);
            return Io::Timeout;
        }
    }
    *err = ERROR_SUCCESS;
    if (!GetOverlappedResult(pipe, &ov, n, FALSE)) *err = GetLastError();
    if (*err != ERROR_SUCCESS && *err != ERROR_MORE_DATA) return Io::Failed;
    return Io::Done;
}

} // namespace

struct IpcPipeClient::Impl {
    IpcPipeClientOptions options;
    std::wstring name;
    std::mutex mutex; // one request at a time; also guards everything below
    UniqueHandle pipe;
    UniqueHandle event;
    ipcclient::BackoffPolicy backoff;
    IpcStatus last_failure;
    uint32_t next_id = 0;
    std::atomic<bool> is_connected{false};

    uint64_t Now() const { return options.clock ? options.clock() : GetTickCount64(); }

    void Drop() {
        pipe.reset();
        event.reset();
        is_connected = false;
    }

    // Closes the connection and starts the back-off.
    IpcStatus Fail(IpcStatus status) {
        Drop();
        backoff.OnFailure(Now());
        last_failure = status;
        return status;
    }

    // Opens the pipe, then proves who owns it. Nothing is written before this returns ok.
    IpcStatus ConnectOnce(uint64_t deadline) {
        UniqueHandle h;
        for (;;) {
            h.reset(CreateFileW(name.c_str(), kPipeClientAccess, 0, nullptr, OPEN_EXISTING,
                                FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr));
            if (h) break;
            const DWORD err = GetLastError();
            if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) return Failure(IpcClientError::NotRunning, "pipe does not exist");
            if (err == ERROR_ACCESS_DENIED) return Failure(IpcClientError::AccessDenied, "access denied");
            if (err != ERROR_PIPE_BUSY) return Failure(IpcClientError::Broken, "open failed");
            const DWORD left = Remaining(deadline);
            if (left == 0) return Failure(IpcClientError::Busy, "pipe busy");
            if (!WaitNamedPipeW(name.c_str(), left)) {
                const DWORD wait_err = GetLastError();
                if (wait_err == ERROR_SEM_TIMEOUT) return Failure(IpcClientError::Busy, "pipe busy");
                if (wait_err == ERROR_FILE_NOT_FOUND) return Failure(IpcClientError::NotRunning, "pipe does not exist");
                return Failure(IpcClientError::Broken, "wait for pipe failed");
            }
        }
        DWORD mode = PIPE_READMODE_MESSAGE;
        if (!SetNamedPipeHandleState(h.get(), &mode, nullptr, nullptr)) return Failure(IpcClientError::Broken, "cannot set message mode");

        const auto own = ReadOwnFacts();
        auto server = ReadServerFacts(h.get());
        if (!own) return Failure(IpcClientError::ServerNotTrusted, "cannot read own facts");
        if (!server) return Failure(IpcClientError::ServerNotTrusted, "cannot read the server's facts");
        if (options.server_facts_hook) options.server_facts_hook(*server);
        const char* why = ipcclient::ServerDistrustReason(*server, *own);
        if (why[0] != '\0') {
            IpcStatus s = Failure(IpcClientError::ServerNotTrusted, "server not trusted");
            s.detail += ": ";
            s.detail += why;
            return s; // `h` closes here: not a byte was written
        }

        UniqueHandle ev(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!ev) return Failure(IpcClientError::Broken, "cannot create event");
        pipe = std::move(h);
        event = std::move(ev);
        is_connected = true;
        return IpcStatus{};
    }

    IpcStatus EnsureLocked(uint64_t deadline) {
        if (pipe) return IpcStatus{};
        const uint64_t now = Now();
        if (!backoff.MayAttempt(now)) {
            const uint64_t wait = backoff.WaitMs(now);
            if (wait > Remaining(deadline)) return last_failure.ok ? Failure(IpcClientError::Broken, "reconnect pending") : last_failure;
            Sleep(static_cast<DWORD>(wait));
        }
        IpcStatus st = ConnectOnce(deadline);
        if (st.ok) {
            backoff.OnSuccess();
            last_failure = IpcStatus{};
            return st;
        }
        return Fail(st);
    }
};

IpcPipeClient::IpcPipeClient(IpcPipeClientOptions options) : impl_(std::make_unique<Impl>()) {
    impl_->options = std::move(options);
    if (impl_->options.pipe_name.empty()) {
        DWORD session = 0;
        ProcessIdToSessionId(GetCurrentProcessId(), &session);
        impl_->name = PipeNameForSession(session);
    } else {
        impl_->name = impl_->options.pipe_name;
    }
}

IpcPipeClient::~IpcPipeClient() { Close(); }

bool IpcPipeClient::connected() const { return impl_->is_connected; }

void IpcPipeClient::Close() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->Drop();
    impl_->backoff.OnSuccess(); // a deliberate close is not a failure: the next call connects at once
}

IpcStatus IpcPipeClient::EnsureConnected(DWORD timeout_ms) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->EnsureLocked(RealNow() + timeout_ms);
}

IpcResponseResult IpcPipeClient::Request(const ipc::Request& request, DWORD timeout_ms) {
    Impl& s = *impl_;
    std::lock_guard<std::mutex> lock(s.mutex);
    const uint64_t deadline = RealNow() + timeout_ms;
    IpcResponseResult out;
    auto fail = [&](IpcStatus st) {
        out.ok = false;
        out.error = st.error;
        out.detail = std::move(st.detail);
        return out;
    };

    ipc::Request own = request;
    if (++s.next_id == 0) s.next_id = 1; // never 0, also after the u32 wraps
    own.request_id = s.next_id;
    const auto frame = ipc::EncodeRequest(own);
    if (!frame) return fail(Failure(IpcClientError::BadReply, "request cannot be encoded")); // nothing sent, connection untouched

    const IpcStatus connected = s.EnsureLocked(deadline);
    if (!connected.ok) return fail(connected);

    OVERLAPPED ov{};
    ov.hEvent = s.event.get();
    ResetEvent(s.event.get());
    DWORD n = 0, err = 0;
    const BOOL wrote = WriteFile(s.pipe.get(), frame->data(), static_cast<DWORD>(frame->size()), nullptr, &ov);
    Io io = Finish(s.pipe.get(), s.event.get(), ov, wrote, deadline, &n, &err);
    if (io == Io::Timeout) return fail(s.Fail(Failure(IpcClientError::Timeout, "write timed out")));
    if (io == Io::Failed || n != frame->size()) return fail(s.Fail(Failure(IpcClientError::Broken, "write failed")));

    std::vector<uint8_t> buf(kReadBuffer);
    ov = OVERLAPPED{};
    ov.hEvent = s.event.get();
    ResetEvent(s.event.get());
    const BOOL read = ReadFile(s.pipe.get(), buf.data(), static_cast<DWORD>(buf.size()), nullptr, &ov);
    io = Finish(s.pipe.get(), s.event.get(), ov, read, deadline, &n, &err);
    if (io == Io::Timeout) return fail(s.Fail(Failure(IpcClientError::Timeout, "no answer in time")));
    if (io == Io::Failed) return fail(s.Fail(Failure(IpcClientError::Broken, "read failed")));
    if (err == ERROR_MORE_DATA) return fail(s.Fail(Failure(IpcClientError::BadReply, "reply too big")));
    buf.resize(n);

    const ipc::DecodeResponseResult decoded = ipc::DecodeResponse(buf.data(), buf.size());
    if (decoded.reason != ipc::Reject::None) return fail(s.Fail(Failure(IpcClientError::BadReply, "malformed reply")));
    if (decoded.response.request_id != own.request_id) return fail(s.Fail(Failure(IpcClientError::BadReply, "reply to another request")));
    if (decoded.response.op != own.op) return fail(s.Fail(Failure(IpcClientError::BadReply, "reply to another order")));
    out.ok = true;
    out.response = decoded.response;
    return out;
}

} // namespace vegaflow
