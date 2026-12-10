// Integration test (F6.4a, Windows): the IPC pipe client against a real IpcPipeServer (fake handler) and against a
// hand-made fake server for the cases a real server never produces (wrong id, silence, a squatter). Every pipe gets a
// name of its own so a running daemon's pipe is never touched.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "model/ipc_protocol.hpp"
#include "windows/ipc_pipe_client.hpp"
#include "windows/ipc_pipe_security.hpp"
#include "windows/ipc_pipe_server.hpp"
#include "windows/unique_handle.hpp"
#include "../test_support.hpp"

namespace vftest {

namespace {

using vegaflow::IpcClientError;
using vegaflow::IpcHandler;
using vegaflow::IpcPipeClient;
using vegaflow::IpcPipeClientOptions;
using vegaflow::IpcPipeServer;
using vegaflow::IpcPipeServerOptions;
using vegaflow::UniqueHandle;
using Bytes = std::vector<uint8_t>;
namespace ipc = vegaflow::ipc;

class FakeHandler : public IpcHandler {
public:
    ipc::Response Handle(const ipc::Request& request) override {
        {
            std::lock_guard<std::mutex> lock(mutex);
            ids.push_back(request.request_id);
        }
        ipc::Response rsp;
        rsp.request_id = request.request_id;
        rsp.op = request.op;
        if (ipc::IsRead(request.op)) rsp.body = {1, 2, 3};
        return rsp;
    }
    size_t calls() {
        std::lock_guard<std::mutex> lock(mutex);
        return ids.size();
    }
    std::mutex mutex;
    std::vector<uint32_t> ids;
};

std::wstring UniqueName(const wchar_t* tag) {
    static std::atomic<int> n{0};
    return L"\\\\.\\pipe\\VegaFlow-ipc-test-" + std::to_wstring(GetCurrentProcessId()) + L"-c-" + tag + L"-" + std::to_wstring(++n);
}

ipc::Request Status() {
    ipc::Request r;
    r.op = ipc::Op::GetStatus;
    r.payload = ipc::Empty{};
    return r;
}

bool ProcessIsElevated() {
    UniqueHandle token;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, token.put())) return false;
    TOKEN_ELEVATION e{};
    DWORD len = 0;
    return GetTokenInformation(token.get(), TokenElevation, &e, sizeof(e), &len) && e.TokenIsElevated;
}

// The test process may run without elevation (the daemon always runs elevated): then the real trust rule would, rightly,
// refuse our own in-process servers, so a not-elevated runner plays "elevated" through the test hook. The trust rule
// itself is covered by Test 182 and by the squatter cases below.
IpcPipeClientOptions ClientOptions(const std::wstring& name) {
    IpcPipeClientOptions o;
    o.pipe_name = name;
    if (!ProcessIsElevated()) o.server_facts_hook = [](vegaflow::ipcclient::ServerFacts& f) { f.elevated = true; };
    return o;
}

enum class Mode { Echo, WrongId, WrongOp, Silent, Drop, Garbage };

// A one-instance blocking pipe server with the real pipe's descriptor, serving one scripted behaviour per connection.
// It records how many bytes each connection delivered, to prove a client sent nothing.
class FakeServer {
public:
    FakeServer(const std::wstring& name, std::vector<Mode> script, const char* sddl_override = nullptr) : script_(std::move(script)) {
        const auto daemon = vegaflow::ReadDaemonFacts();
        const std::string sddl = sddl_override ? sddl_override : vegaflow::BuildPipeSddl(daemon ? daemon->user_sid : "");
        PSECURITY_DESCRIPTOR sd = nullptr;
        if (sddl.empty() || !ConvertStringSecurityDescriptorToSecurityDescriptorA(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) return;
        SECURITY_ATTRIBUTES sa{sizeof(sa), sd, FALSE};
        const DWORD buffer = static_cast<DWORD>(ipc::kMaxResponsePayloadBytes + ipc::kHeaderBytes);
        pipe_.reset(CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                     PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, buffer, buffer, 0, &sa));
        LocalFree(sd);
        if (!pipe_) return;
        thread_ = std::thread([this] { Run(); });
    }
    ~FakeServer() {
        stop_ = true;
        if (!thread_.joinable()) return;
        // The thread may sit in a blocking connect or read (or not have reached it yet): cancel until it has ended.
        while (!done_) {
            CancelSynchronousIo(reinterpret_cast<HANDLE>(thread_.native_handle()));
            Sleep(10);
        }
        thread_.join();
    }
    bool ok() const { return static_cast<bool>(pipe_); }
    size_t connections() const { return connections_; }
    size_t bytes_received() const { return bytes_; }

private:
    void Run() {
        RunScript();
        done_ = true;
    }
    void RunScript() {
        for (Mode mode : script_) {
            if (stop_) return;
            if (!ConnectNamedPipe(pipe_.get(), nullptr) && GetLastError() != ERROR_PIPE_CONNECTED) return;
            ++connections_;
            Bytes buf(ipc::kHeaderBytes + ipc::kMaxPayloadBytes + 16);
            DWORD n = 0;
            if (ReadFile(pipe_.get(), buf.data(), static_cast<DWORD>(buf.size()), &n, nullptr)) {
                bytes_ += n;
                Serve(mode, Bytes(buf.begin(), buf.begin() + n));
            }
            // Wait for the client to leave (it closes after an error), then free the instance.
            Bytes more(64);
            DWORD m = 0;
            while (!stop_ && mode != Mode::Drop && ReadFile(pipe_.get(), more.data(), static_cast<DWORD>(more.size()), &m, nullptr)) bytes_ += m;
            DisconnectNamedPipe(pipe_.get());
        }
        // Keep the name alive for the rest of the test (clients that come late see a busy pipe, not a missing one).
        while (!stop_) Sleep(10);
    }
    void Serve(Mode mode, const Bytes& frame) {
        const auto decoded = ipc::DecodeRequest(frame.data(), frame.size());
        if (decoded.reason != ipc::Reject::None) return;
        ipc::Response rsp;
        rsp.request_id = decoded.request.request_id;
        rsp.op = decoded.request.op;
        if (ipc::IsRead(rsp.op)) rsp.body = {7};
        Bytes out;
        switch (mode) {
            case Mode::Echo: out = *ipc::EncodeResponse(rsp); break;
            case Mode::WrongId: rsp.request_id += 1; out = *ipc::EncodeResponse(rsp); break;
            case Mode::WrongOp: rsp.op = ipc::Op::PurgeMemory; rsp.body.clear(); out = *ipc::EncodeResponse(rsp); break;
            case Mode::Garbage: out = Bytes(40, 0xAB); break;
            case Mode::Silent: return;
            case Mode::Drop: DisconnectNamedPipe(pipe_.get()); return;
        }
        DWORD w = 0;
        WriteFile(pipe_.get(), out.data(), static_cast<DWORD>(out.size()), &w, nullptr);
    }
    std::vector<Mode> script_;
    UniqueHandle pipe_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> done_{false};
    std::atomic<size_t> connections_{0};
    std::atomic<size_t> bytes_{0};
};

DWORD HandleCount() {
    DWORD n = 0;
    GetProcessHandleCount(GetCurrentProcess(), &n);
    return n;
}

} // namespace

void Test183() {
    std::vector<std::string> failures;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) failures.push_back(what);
    };
    auto err_is = [](const vegaflow::IpcStatus& s, IpcClientError e) { return !s.ok && s.error == e; };

    // 1. Round trip against the real server; ids grow and are never 0; the caller's own id is ignored; Close is idempotent.
    {
        FakeHandler handler;
        IpcPipeServerOptions so;
        so.pipe_name = UniqueName(L"basic");
        IpcPipeServer server(handler, so);
        std::string e;
        const bool started = server.Start(&e);
        check(started, "basic: Start " + e);
        if (started) {
            IpcPipeClient client(ClientOptions(so.pipe_name));
            check(!client.connected(), "not connected before the first call");
            ipc::Request req = Status();
            req.request_id = 777; // ignored
            const auto a = client.Request(req);
            check(a.ok && a.response.ok && a.response.op == ipc::Op::GetStatus && a.response.body == Bytes({1, 2, 3}), "round trip body " + a.detail);
            check(client.connected(), "connected after the first call");
            const auto b = client.Request(Status());
            check(b.ok && b.response.request_id > a.response.request_id && a.response.request_id != 0, "ids grow, never 0");
            check(handler.ids.size() == 2 && handler.ids[0] != 777 && handler.ids[0] < handler.ids[1], "server saw the client's own ids");
            ipc::Request write;
            write.op = ipc::Op::PurgeMemory;
            write.payload = ipc::Empty{};
            const auto w = client.Request(write);
            check(w.ok && w.response.ok && w.response.body.empty(), "a write order round-trips");
            check(client.EnsureConnected(200).ok, "EnsureConnected on a live connection");
            client.Close();
            client.Close();
            check(!client.connected(), "Close drops the connection");
            const auto c = client.Request(Status());
            check(c.ok, "reconnects after Close at once: " + c.detail);
        }
    }

    // 2. The pipe does not exist -> NotRunning at once; then it appears and the client connects (after the back-off).
    {
        const std::wstring name = UniqueName(L"absent");
        IpcPipeClient client(ClientOptions(name));
        const DWORD t0 = GetTickCount();
        const auto r = client.Request(Status(), 3000);
        check(!r.ok && r.error == IpcClientError::NotRunning, "absent pipe -> NotRunning");
        check(GetTickCount() - t0 < 1000, "NotRunning does not wait for the deadline");
        // A call that cannot wait out the back-off returns the last error without trying.
        const auto again = client.EnsureConnected(10);
        check(err_is(again, IpcClientError::NotRunning), "inside the back-off the last error returns at once");

        FakeHandler handler;
        IpcPipeServerOptions so;
        so.pipe_name = name;
        IpcPipeServer server(handler, so);
        std::string e;
        if (server.Start(&e)) {
            const auto ok = client.Request(Status(), 3000);
            check(ok.ok, "client finds the daemon once it starts: " + ok.detail);
        } else {
            check(false, "absent: Start " + e);
        }
    }

    // 3. The only instance is taken by another client -> Busy after the deadline; when it leaves, the client connects.
    {
        FakeHandler handler;
        IpcPipeServerOptions so;
        so.pipe_name = UniqueName(L"busy");
        so.frame_timeout_ms = 20000; // the holder stays connected
        IpcPipeServer server(handler, so);
        std::string e;
        if (server.Start(&e)) {
            UniqueHandle holder(CreateFileW(so.pipe_name.c_str(), vegaflow::kPipeClientAccess, 0, nullptr, OPEN_EXISTING,
                                            FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr));
            check(static_cast<bool>(holder), "busy: the holder connects");
            IpcPipeClient client(ClientOptions(so.pipe_name));
            const DWORD t0 = GetTickCount();
            const auto r = client.Request(Status(), 500);
            const DWORD took = GetTickCount() - t0;
            check(!r.ok && r.error == IpcClientError::Busy, "taken pipe -> Busy: " + r.detail);
            check(took >= 400 && took < 2000, "Busy comes at the deadline, not before or long after (" + std::to_string(took) + " ms)");
            holder.reset();
            const auto after = client.Request(Status(), 5000);
            check(after.ok, "client connects once the holder left: " + after.detail);
        } else {
            check(false, "busy: Start " + e);
        }
    }

    // 4. Access denied: a pipe whose descriptor does not admit us. Never retried inside the call.
    {
        const std::wstring name = UniqueName(L"denied");
        FakeServer fake(name, {Mode::Echo}, "O:BAD:P(A;;GA;;;SY)");
        check(fake.ok(), "denied: fake server starts");
        if (fake.ok()) {
            IpcPipeClient client(ClientOptions(name));
            const DWORD t0 = GetTickCount();
            const auto r = client.Request(Status(), 3000);
            check(!r.ok && r.error == IpcClientError::AccessDenied, "closed descriptor -> AccessDenied: " + r.detail);
            check(GetTickCount() - t0 < 1000, "AccessDenied is immediate");
            check(fake.connections() == 0, "AccessDenied: the server never saw us");
        }
    }

    // 5. The answer is for another request, for another order, or garbage -> BadReply and the connection is dropped.
    for (Mode mode : {Mode::WrongId, Mode::WrongOp, Mode::Garbage}) {
        const char* what = mode == Mode::WrongId ? "wrong id" : mode == Mode::WrongOp ? "wrong op" : "garbage";
        const std::wstring name = UniqueName(L"badreply");
        FakeServer fake(name, {mode, Mode::Echo});
        check(fake.ok(), std::string(what) + ": fake server starts");
        if (!fake.ok()) continue;
        IpcPipeClient client(ClientOptions(name));
        const auto r = client.Request(Status(), 3000);
        check(!r.ok && r.error == IpcClientError::BadReply, std::string(what) + " -> BadReply: " + r.detail);
        check(!client.connected(), std::string(what) + ": connection dropped");
        const auto next = client.Request(Status(), 3000);
        check(next.ok, std::string(what) + ": next call reconnects: " + next.detail);
    }

    // 6. A server that never answers -> Timeout within the deadline; the next call reconnects.
    {
        const std::wstring name = UniqueName(L"silent");
        FakeServer fake(name, {Mode::Silent, Mode::Echo});
        check(fake.ok(), "silent: fake server starts");
        if (fake.ok()) {
            IpcPipeClient client(ClientOptions(name));
            const DWORD t0 = GetTickCount();
            const auto r = client.Request(Status(), 400);
            const DWORD took = GetTickCount() - t0;
            check(!r.ok && r.error == IpcClientError::Timeout, "silence -> Timeout: " + r.detail);
            check(took >= 350 && took < 1500, "Timeout at the deadline (" + std::to_string(took) + " ms)");
            check(!client.connected(), "Timeout drops the connection");
            const auto next = client.Request(Status(), 3000);
            check(next.ok && next.response.body == Bytes({7}), "next call reconnects after a Timeout: " + next.detail);
        }
    }

    // 7. The server goes away in the middle -> Broken; a new one on the same name is found again.
    {
        FakeHandler handler;
        IpcPipeServerOptions so;
        so.pipe_name = UniqueName(L"crash");
        auto server = std::make_unique<IpcPipeServer>(handler, so);
        std::string e;
        if (server->Start(&e)) {
            IpcPipeClient client(ClientOptions(so.pipe_name));
            check(client.Request(Status()).ok, "crash: first call works");
            server.reset(); // the daemon dies with the client connected
            const auto broken = client.Request(Status(), 2000);
            check(!broken.ok && broken.error == IpcClientError::Broken, "server gone -> Broken: " + broken.detail);
            check(!client.connected(), "Broken drops the connection");
            auto server2 = std::make_unique<IpcPipeServer>(handler, so);
            if (server2->Start(&e)) {
                const auto back = client.Request(Status(), 3000);
                check(back.ok, "client reconnects when the daemon is back: " + back.detail);
            } else {
                check(false, "crash: restart " + e);
            }
        } else {
            check(false, "crash: Start " + e);
        }
    }

    // 8. A squatter: the process behind the pipe is not our daemon -> ServerNotTrusted and not one byte sent.
    {
        struct Case { const char* name; std::function<void(vegaflow::ipcclient::ServerFacts&)> hook; const char* reason; };
        const std::vector<Case> cases = {
            {"other image", [](vegaflow::ipcclient::ServerFacts& f) { f.elevated = true; f.image_path = L"C:\\Users\\x\\evil.exe"; }, "image"},
            {"other user", [](vegaflow::ipcclient::ServerFacts& f) { f.elevated = true; f.user_sid = "S-1-5-21-1-2-3-9999"; }, "user"},
            {"not elevated", [](vegaflow::ipcclient::ServerFacts& f) { f.elevated = false; }, "not-elevated"},
            {"no image path", [](vegaflow::ipcclient::ServerFacts& f) { f.elevated = true; f.image_path.clear(); }, "empty-image"},
        };
        for (const Case& c : cases) {
            const std::wstring name = UniqueName(L"squat");
            FakeServer fake(name, {Mode::Echo});
            check(fake.ok(), std::string(c.name) + ": fake server starts");
            if (!fake.ok()) continue;
            IpcPipeClientOptions o;
            o.pipe_name = name;
            o.server_facts_hook = c.hook;
            IpcPipeClient client(std::move(o));
            const auto r = client.Request(Status(), 2000);
            check(!r.ok && r.error == IpcClientError::ServerNotTrusted, std::string(c.name) + " -> ServerNotTrusted: " + r.detail);
            check(r.detail.find(c.reason) != std::string::npos, std::string(c.name) + ": reason " + c.reason + " in '" + r.detail + "'");
            check(!client.connected(), std::string(c.name) + ": not connected");
            Sleep(100); // let the fake server see the client leave
            check(fake.bytes_received() == 0, std::string(c.name) + ": not one byte reached the server");
        }
        // The real rule, with no hook, on a real server: it only passes if this process runs elevated (as the daemon does).
        FakeHandler handler;
        IpcPipeServerOptions so;
        so.pipe_name = UniqueName(L"real-rule");
        IpcPipeServer server(handler, so);
        std::string e;
        if (server.Start(&e)) {
            IpcPipeClientOptions o;
            o.pipe_name = so.pipe_name;
            IpcPipeClient client(std::move(o));
            const auto r = client.Request(Status(), 3000);
            if (ProcessIsElevated()) check(r.ok, "the real trust rule accepts a same-process elevated server: " + r.detail);
            else check(!r.ok && r.error == IpcClientError::ServerNotTrusted && handler.calls() == 0, "not elevated: the real rule refuses and nothing is sent");
        }
    }

    // 9. 100 connections in a row leak no handles.
    {
        FakeHandler handler;
        IpcPipeServerOptions so;
        so.pipe_name = UniqueName(L"leak");
        IpcPipeServer server(handler, so);
        std::string e;
        if (server.Start(&e)) {
            int failed = 0;
            for (int i = 0; i < 2; ++i) { IpcPipeClient c(ClientOptions(so.pipe_name)); if (!c.Request(Status(), 3000).ok) ++failed; }
            const DWORD before = HandleCount();
            for (int i = 0; i < 100; ++i) {
                IpcPipeClient c(ClientOptions(so.pipe_name));
                if (!c.Request(Status(), 3000).ok) ++failed;
            }
            const DWORD after = HandleCount();
            check(failed == 0, "100 connections: " + std::to_string(failed) + " failed");
            check(after <= before + 2, "no handle leak: " + std::to_string(before) + " -> " + std::to_string(after));
            // Failed connections leak nothing either (squatter refused 50 times).
            const DWORD before2 = HandleCount();
            for (int i = 0; i < 50; ++i) {
                IpcPipeClientOptions o;
                o.pipe_name = so.pipe_name;
                o.server_facts_hook = [](vegaflow::ipcclient::ServerFacts& f) { f.image_path = L"C:\\evil.exe"; };
                IpcPipeClient c(std::move(o));
                if (c.Request(Status(), 3000).ok) ++failed;
            }
            check(failed == 0, "refused connections never succeed");
            check(HandleCount() <= before2 + 2, "no handle leak on refused connections");
        } else {
            check(false, "leak: Start " + e);
        }
    }

    // 10. Cancel() wakes the back-off wait and a read that never gets an answer, within the bound, from another thread.
    {
        const std::wstring name = UniqueName(L"cancel-backoff");
        std::atomic<uint64_t> fake_now{1000};
        IpcPipeClientOptions o = ClientOptions(name);
        o.clock = [&fake_now] { return fake_now.load(); };
        IpcPipeClient client(std::move(o));
        for (int i = 0; i < 4; ++i) { // 4 failures: the back-off grows to 2 s; the clock jumps past each wait
            fake_now += 10000;
            client.Request(Status(), 3000);
        }
        std::thread canceller([&client] { Sleep(100); client.Cancel(); });
        const DWORD t0 = GetTickCount();
        const auto r = client.Request(Status(), 5000); // the clock is frozen: it would sleep ~2 s of back-off
        const DWORD took = GetTickCount() - t0;
        canceller.join();
        check(!r.ok && r.error == IpcClientError::Broken && r.detail == "cancelled", "cancel in back-off -> Broken/cancelled: " + r.detail);
        check(took < 1000, "cancel wakes the back-off (" + std::to_string(took) + " ms)");
        const DWORD t1 = GetTickCount();
        const auto again = client.Request(Status(), 5000);
        check(!again.ok && again.detail == "cancelled" && GetTickCount() - t1 < 1000, "a cancelled client stays cancelled");
        client.Cancel(); // idempotent
    }
    {
        const std::wstring name = UniqueName(L"cancel-silent");
        FakeServer fake(name, {Mode::Silent});
        check(fake.ok(), "cancel-silent: fake server starts");
        if (fake.ok()) {
            IpcPipeClient client(ClientOptions(name));
            std::thread canceller([&client] { Sleep(300); client.Cancel(); });
            const DWORD t0 = GetTickCount();
            const auto r = client.Request(Status(), 5000);
            const DWORD took = GetTickCount() - t0;
            canceller.join();
            check(!r.ok && r.error == IpcClientError::Broken && r.detail == "cancelled", "cancel on a silent server -> Broken/cancelled: " + r.detail);
            check(took < 1000, "cancel wakes the read (" + std::to_string(took) + " ms)");
            check(!client.connected(), "cancel drops the connection");
        }
    }

    std::string joined;
    for (const auto& f : failures) joined += f + "; ";
    RecordResult(failures.empty(), "Test 183: IPC pipe client (connect, verify the server, round trip, deadlines, reconnection)", joined);
}

} // namespace vftest
