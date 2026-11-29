// Integration test (F6.3b, Windows): the IPC pipe server on a real named pipe, with a client in the same process.
// The pipe gets a name of its own so a running daemon's pipe is never touched.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <aclapi.h>
#include <sddl.h>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "model/ipc_protocol.hpp"
#include "windows/ipc_pipe_security.hpp"
#include "windows/ipc_pipe_server.hpp"
#include "windows/unique_handle.hpp"
#include "../test_support.hpp"

namespace vftest {

namespace {

using vegaflow::IpcHandler;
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
            threads.insert(std::this_thread::get_id());
            ++calls;
        }
        if (throw_next.exchange(false)) throw 42;
        ipc::Response rsp;
        rsp.request_id = request.request_id;
        rsp.op = request.op;
        if (ipc::IsRead(request.op)) rsp.body = {1, 2, 3};
        return rsp;
    }
    std::mutex mutex;
    std::set<std::thread::id> threads;
    std::atomic<int> calls{0};
    std::atomic<bool> throw_next{false};
};

std::wstring UniqueName(const wchar_t* tag) {
    static std::atomic<int> n{0};
    return L"\\\\.\\pipe\\VegaFlow-ipc-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + tag + L"-" + std::to_wstring(++n);
}

// A client over an overlapped handle so a silent server never hangs the test.
class Client {
public:
    // Retries while the server's single instance is between two connections.
    bool Open(const std::wstring& name, DWORD wait_ms = 3000, DWORD* error = nullptr) {
        const DWORD start = GetTickCount();
        while (true) {
            h_.reset(CreateFileW(name.c_str(), vegaflow::kPipeClientAccess, 0, nullptr, OPEN_EXISTING,
                                   FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr));
            if (h_) break;
            const DWORD e = GetLastError();
            if (error) *error = e;
            if (e != ERROR_PIPE_BUSY && e != ERROR_FILE_NOT_FOUND) return false;
            if (GetTickCount() - start > wait_ms) return false;
            Sleep(5);
        }
        DWORD mode = PIPE_READMODE_MESSAGE;
        SetNamedPipeHandleState(h_.get(), &mode, nullptr, nullptr);
        event_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        return static_cast<bool>(event_);
    }
    bool Send(const Bytes& b) {
        OVERLAPPED ov{};
        ov.hEvent = event_.get();
        ResetEvent(event_.get());
        DWORD n = 0;
        if (!WriteFile(h_.get(), b.data(), static_cast<DWORD>(b.size()), nullptr, &ov)) {
            if (GetLastError() != ERROR_IO_PENDING) return false;
            if (WaitForSingleObject(event_.get(), 3000) != WAIT_OBJECT_0) { CancelIoEx(h_.get(), &ov); GetOverlappedResult(h_.get(), &ov, &n, TRUE); return false; }
        }
        return GetOverlappedResult(h_.get(), &ov, &n, FALSE) && n == b.size();
    }
    // The next message, or nullopt if the server cut the connection or stayed silent for timeout_ms.
    std::optional<Bytes> Receive(DWORD timeout_ms = 3000, bool* timed_out = nullptr) {
        if (timed_out) *timed_out = false;
        Bytes buf(ipc::kHeaderBytes + ipc::kMaxResponsePayloadBytes + 16);
        OVERLAPPED ov{};
        ov.hEvent = event_.get();
        ResetEvent(event_.get());
        DWORD n = 0;
        if (!ReadFile(h_.get(), buf.data(), static_cast<DWORD>(buf.size()), nullptr, &ov)) {
            if (GetLastError() != ERROR_IO_PENDING) return std::nullopt;
            if (WaitForSingleObject(event_.get(), timeout_ms) != WAIT_OBJECT_0) {
                if (timed_out) *timed_out = true;
                CancelIoEx(h_.get(), &ov);
                GetOverlappedResult(h_.get(), &ov, &n, TRUE);
                return std::nullopt;
            }
        }
        if (!GetOverlappedResult(h_.get(), &ov, &n, FALSE)) return std::nullopt;
        buf.resize(n);
        return buf;
    }
    HANDLE handle() const { return h_.get(); }
    void Close() { h_.reset(); }

private:
    UniqueHandle h_;
    UniqueHandle event_;
};

Bytes ValidFrame(ipc::Op op, uint32_t id) {
    ipc::Request r;
    r.request_id = id;
    r.op = op;
    r.payload = ipc::Empty{};
    return *ipc::EncodeRequest(r);
}

std::optional<ipc::Response> Ask(Client& c, const Bytes& frame) {
    if (!c.Send(frame)) return std::nullopt;
    const auto bytes = c.Receive();
    if (!bytes) return std::nullopt;
    const auto decoded = ipc::DecodeResponse(bytes->data(), bytes->size());
    if (decoded.reason != ipc::Reject::None) return std::nullopt;
    return decoded.response;
}

bool Roundtrip(const std::wstring& name, uint32_t id) {
    Client c;
    if (!c.Open(name)) return false;
    const auto rsp = Ask(c, ValidFrame(ipc::Op::GetStatus, id));
    return rsp && rsp->ok && rsp->request_id == id && rsp->op == ipc::Op::GetStatus && rsp->body == Bytes({1, 2, 3});
}

DWORD HandleCount() {
    DWORD n = 0;
    GetProcessHandleCount(GetCurrentProcess(), &n);
    return n;
}

} // namespace

void Test178() {
    std::vector<std::string> failures;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) failures.push_back(what);
    };
    auto started = [&](IpcPipeServer& s, const std::string& what) {
        std::string err;
        const bool ok = s.Start(&err);
        check(ok, what + ": Start " + err);
        return ok;
    };

    // 1. A valid request goes there and back; the handler runs on the server's thread only; the pipe's real descriptor.
    {
        FakeHandler handler;
        IpcPipeServerOptions opt;
        opt.pipe_name = UniqueName(L"basic");
        IpcPipeServer server(handler, opt);
        if (started(server, "basic")) {
            check(Roundtrip(opt.pipe_name, 9), "round trip");
            check(Roundtrip(opt.pipe_name, 10), "second client after the first left");
            check(handler.threads.size() == 1 && !handler.threads.count(std::this_thread::get_id()), "handler only on the server thread");

            // Handler exception -> Refused, server alive.
            {
                Client c;
                handler.throw_next = true;
                const bool open = c.Open(opt.pipe_name);
                const auto rsp = open ? Ask(c, ValidFrame(ipc::Op::GetStatus, 5)) : std::nullopt;
                check(rsp && !rsp->ok && rsp->reason == ipc::Reject::Refused && rsp->request_id == 5, "handler exception answered Refused");
                const auto again = open ? Ask(c, ValidFrame(ipc::Op::GetStatus, 6)) : std::nullopt;
                check(again && again->ok, "server keeps serving after a handler exception");
            }

            // The descriptor of the pipe actually created. Windows may print generic rights in their specific form, so
            // the checks look at who is in the list, not at one exact string.
            {
                Client c;
                if (c.Open(opt.pipe_name)) {
                    PSECURITY_DESCRIPTOR sd = nullptr;
                    const DWORD rc = GetSecurityInfo(c.handle(), SE_KERNEL_OBJECT, DACL_SECURITY_INFORMATION | LABEL_SECURITY_INFORMATION,
                                                     nullptr, nullptr, nullptr, nullptr, &sd);
                    check(rc == ERROR_SUCCESS, "GetSecurityInfo on the pipe");
                    if (rc == ERROR_SUCCESS) {
                        LPSTR text = nullptr;
                        if (ConvertSecurityDescriptorToStringSecurityDescriptorA(sd, SDDL_REVISION_1, DACL_SECURITY_INFORMATION | LABEL_SECURITY_INFORMATION, &text, nullptr)) {
                            const std::string s(text);
                            LocalFree(text);
                            const auto daemon = vegaflow::ReadDaemonFacts();
                            // Windows prints the owner first only if asked; the DACL and the label are what is compared.
                            check(s.find("D:P") != std::string::npos, "DACL is protected: " + s);
                            check(s.find(";;;SY)") != std::string::npos, "SYSTEM in the DACL: " + s);
                            check(s.find(";;;BA)") == std::string::npos, "no entry for Administrators: " + s);
                            check(daemon && s.find(";;;" + daemon->user_sid + ")") != std::string::npos, "daemon user in the DACL: " + s);
                            check(s.find(";;;WD)") == std::string::npos && s.find(";;;AU)") == std::string::npos && s.find(";;;BU)") == std::string::npos,
                                  "Everyone, Authenticated Users and Users absent: " + s);
                            check(s.find("(ML;;NWNR;;;ME)") != std::string::npos, "Medium mandatory label with no write-up and no read-up: " + s);
                            // The mask is checked by behaviour: asking for FILE_CREATE_PIPE_INSTANCE (0x4) is denied.
                            // The pipe has one instance, so a second open answers ERROR_PIPE_BUSY before any access check: read the mask from the DACL text instead.
                            check(daemon && s.find(";0x12019b;;;" + daemon->user_sid + ")") != std::string::npos,
                                  "daemon user gets exactly 0x12019b, without FILE_CREATE_PIPE_INSTANCE (0x4): " + s);
                        } else {
                            check(false, "ConvertSecurityDescriptorToStringSecurityDescriptor");
                        }
                        LocalFree(sd);
                    }
                } else {
                    check(false, "client for the descriptor check");
                }
            }

            // One client at a time: a second one gets ERROR_PIPE_BUSY while the first is connected.
            {
                Client first, second;
                check(first.Open(opt.pipe_name), "first client");
                Ask(first, ValidFrame(ipc::Op::GetStatus, 1)); // the server has accepted it
                DWORD err = 0;
                check(!second.Open(opt.pipe_name, 0, &err) && err == ERROR_PIPE_BUSY, "second client sees ERROR_PIPE_BUSY");
            }
        }
    }

    // 2. Frames the server must cut or reject.
    {
        FakeHandler handler;
        IpcPipeServerOptions opt;
        opt.pipe_name = UniqueName(L"frames");
        IpcPipeServer server(handler, opt);
        if (started(server, "frames")) {
            {   // 4113 bytes = one over the largest request frame -> cut, nothing answered, handler untouched.
                Client c;
                check(c.Open(opt.pipe_name), "client for the oversized frame");
                bool sent = c.Send(Bytes(ipc::kHeaderBytes + ipc::kMaxPayloadBytes + 1, 0x41));
                bool timed_out = false;
                const auto rsp = c.Receive(3000, &timed_out);
                check(sent && !rsp && !timed_out, "a 4113-byte frame cuts the connection");
                check(handler.calls == 0, "oversized frame never reaches the handler");
            }
            {   // Garbage -> a rejection, still alive.
                Client c;
                check(c.Open(opt.pipe_name), "client for garbage");
                c.Send(Bytes(20, 0xEE));
                const auto bytes = c.Receive();
                const auto d = bytes ? ipc::DecodeResponse(bytes->data(), bytes->size()) : ipc::DecodeResponseResult{ipc::Reject::Truncated, {}};
                check(bytes && d.reason == ipc::Reject::None && !d.response.ok && d.response.reason == ipc::Reject::BadMagic && d.response.request_id != 0xFFFFFFFFu,
                      "garbage answered with a rejection");
                const auto ok = Ask(c, ValidFrame(ipc::Op::GetStatus, 77));
                check(ok && ok->ok && ok->request_id == 77, "valid request after garbage still answered");
                // Three invalid frames in a row cut (the one above reset the count).
                c.Send(Bytes(3, 1));
                c.Send(Bytes(3, 1));
                c.Send(Bytes(3, 1));
                bool cut = false;
                for (int i = 0; i < 4 && !cut; ++i) cut = !c.Receive(1000);
                check(cut, "three invalid frames in a row cut the connection");
            }
            check(Roundtrip(opt.pipe_name, 3), "server alive after all of it");
        }
    }

    // 3. Pipe squatting: a second server for the same name must fail and never take the instance.
    {
        FakeHandler h1, h2;
        IpcPipeServerOptions opt;
        opt.pipe_name = UniqueName(L"squat");
        IpcPipeServer first(h1, opt), second(h2, opt);
        if (started(first, "squat first")) {
            std::string err;
            check(!second.Start(&err) && !err.empty(), "second creation of the same name fails: " + err);
            check(Roundtrip(opt.pipe_name, 4) && h2.calls == 0, "the first server still answers; the second never does");
        }
    }

    // 4. Stop with and without a connected client, twice, and a clean destructor.
    {
        FakeHandler handler;
        IpcPipeServerOptions opt;
        opt.pipe_name = UniqueName(L"stop");
        {
            IpcPipeServer idle(handler, opt);
            if (started(idle, "stop idle")) {
                const DWORD t0 = GetTickCount();
                idle.Stop();
                idle.Stop();
                check(GetTickCount() - t0 < 2000 && !idle.running(), "Stop without a client is quick and idempotent");
            }
        }
        IpcPipeServer busy(handler, opt);
        if (started(busy, "stop connected")) {
            Client c;
            check(c.Open(opt.pipe_name), "client that stays connected");
            Ask(c, ValidFrame(ipc::Op::GetStatus, 1));
            const DWORD t0 = GetTickCount();
            busy.Stop();
            check(GetTickCount() - t0 < 2000 && !busy.running(), "Stop with a connected client is quick");
            check(!c.Receive(1000), "the client was disconnected");
        }
    }

    // 5. Time limits with short clocks.
    {
        FakeHandler handler;
        IpcPipeServerOptions opt;
        opt.pipe_name = UniqueName(L"time");
        opt.frame_timeout_ms = 300;
        opt.idle_timeout_ms = 400;
        IpcPipeServer server(handler, opt);
        if (started(server, "time")) {
            {   // Connected and silent: cut after the frame timeout.
                Client c;
                check(c.Open(opt.pipe_name), "silent client");
                bool timed_out = false;
                const auto r = c.Receive(3000, &timed_out);
                check(!r && !timed_out, "a client that never sends is cut");
            }
            {   // One answered request, then silence: cut after the idle timeout.
                Client c;
                check(c.Open(opt.pipe_name), "idle client");
                check(Ask(c, ValidFrame(ipc::Op::GetStatus, 2)).has_value(), "idle client first request");
                bool timed_out = false;
                const auto r = c.Receive(3000, &timed_out);
                check(!r && !timed_out, "an idle client is cut");
            }
            check(Roundtrip(opt.pipe_name, 3), "server alive after the cuts");
        }
    }

    // 5b. A client that sends a request and never reads nor closes does not hold the server: it is cut after the idle
    // time plus the linger, the next client is served, and Stop() is bounded with such a client connected.
    {
        FakeHandler handler;
        IpcPipeServerOptions opt;
        opt.pipe_name = UniqueName(L"stall");
        opt.idle_timeout_ms = 500;
        opt.linger_ms = 500;
        IpcPipeServer server(handler, opt);
        if (started(server, "stall")) {
            Client stuck;
            check(stuck.Open(opt.pipe_name), "client that never reads");
            check(stuck.Send(ValidFrame(ipc::Op::GetStatus, 1)), "stalled client sends");
            const DWORD t0 = GetTickCount();
            check(Roundtrip(opt.pipe_name, 2), "next client served while the first never read nor closed");
            check(GetTickCount() - t0 < 10000, "next client served in under 10 s");
            Client stuck2;
            check(stuck2.Open(opt.pipe_name), "another client that never reads");
            check(stuck2.Send(ValidFrame(ipc::Op::GetStatus, 3)), "second stalled client sends");
            const DWORD t1 = GetTickCount();
            server.Stop();
            check(GetTickCount() - t1 < opt.stop_wait_ms + 1500 && !server.running(), "Stop() is bounded with a stalled client");
        }
    }

    // 5c. Start() twice leaves the live server alone; Stop() with a handler stuck inside Handle() returns in time and
    // no call starts afterwards.
    {
        struct BlockingHandler : IpcHandler {
            ipc::Response Handle(const ipc::Request& request) override {
                ++calls;
                entered.store(true);
                if (block) Sleep(3000);
                ipc::Response rsp;
                rsp.request_id = request.request_id;
                rsp.op = request.op;
                return rsp;
            }
            std::atomic<int> calls{0};
            std::atomic<bool> entered{false};
            bool block = true;
        } handler;
        IpcPipeServerOptions opt;
        opt.pipe_name = UniqueName(L"twice");
        opt.stop_wait_ms = 500;
        IpcPipeServer server(handler, opt);
        if (started(server, "twice")) {
            std::string err;
            check(!server.Start(&err) && err == "already started", "second Start() is refused: " + err);
            Client c;
            check(c.Open(opt.pipe_name), "client for the blocked handler");
            check(c.Send(ValidFrame(ipc::Op::PurgeMemory, 8)), "request that blocks the handler");
            for (int i = 0; i < 100 && !handler.entered; ++i) Sleep(10);
            check(handler.entered, "handler entered");
            const DWORD t0 = GetTickCount();
            server.Stop();
            check(GetTickCount() - t0 < 2500, "Stop() returns in time with a handler stuck inside Handle()");
            const int calls_at_stop = handler.calls;
            Sleep(3500); // the handler wakes up and returns
            check(handler.calls == calls_at_stop, "no call reaches the handler after Stop()");
        }
    }

    // 5d. Security review F6 #7: with a shared handler, dropping the owner's reference while Stop() gave up on a stuck call
    // must not destroy the handler under the thread (it is destroyed only after the call returns).
    {
        struct SlowShared : IpcHandler {
            SlowShared(std::atomic<bool>& e, std::atomic<bool>& d) : entered(e), destroyed(d) {}
            ~SlowShared() override { destroyed.store(true); }
            ipc::Response Handle(const ipc::Request& request) override {
                entered.store(true);
                Sleep(2500);
                ipc::Response rsp;
                rsp.request_id = request.request_id;
                rsp.op = request.op;
                return rsp;
            }
            std::atomic<bool>& entered;
            std::atomic<bool>& destroyed;
        };
        std::atomic<bool> entered{false}, destroyed{false};
        IpcPipeServerOptions opt;
        opt.pipe_name = UniqueName(L"shared");
        opt.stop_wait_ms = 200;
        auto handler = std::make_shared<SlowShared>(entered, destroyed);
        auto server_owner = std::make_unique<IpcPipeServer>(std::static_pointer_cast<IpcHandler>(handler), opt);
        IpcPipeServer& server = *server_owner;
        if (started(server, "shared")) {
            Client c;
            check(c.Open(opt.pipe_name), "client for the shared handler");
            check(c.Send(ValidFrame(ipc::Op::PurgeMemory, 9)), "request that blocks the shared handler");
            for (int i = 0; i < 100 && !entered; ++i) Sleep(10);
            server.Stop();                 // gives up: the thread is inside Handle()
            handler.reset();               // the owner (daemon loop) lets go
            server_owner.reset();          // so does the server object; only the detached thread still holds the handler
            check(!destroyed.load(), "handler is not destroyed while its call is still running");
            for (int i = 0; i < 150 && !destroyed; ++i) Sleep(100);
            check(destroyed.load(), "handler is destroyed once the thread is gone");
        }
    }

    // 6. 1000 connections in a row leak no handles.
    {
        FakeHandler handler;
        IpcPipeServerOptions opt;
        opt.pipe_name = UniqueName(L"leak");
        IpcPipeServer server(handler, opt);
        if (started(server, "leak")) {
            check(Roundtrip(opt.pipe_name, 1), "warm-up");
            const DWORD before = HandleCount();
            int good = 0;
            for (int i = 0; i < 1000; ++i) good += Roundtrip(opt.pipe_name, static_cast<uint32_t>(i + 100)) ? 1 : 0;
            const DWORD after = HandleCount();
            check(good == 1000, "1000 round trips (" + std::to_string(good) + ")");
            check(after <= before + 2, "no leaked handles: " + std::to_string(before) + " -> " + std::to_string(after));
        }
    }

    std::string joined;
    for (const auto& f : failures) joined += f + "; ";
    RecordResult(failures.empty(), "Test 178: IPC pipe server on a real named pipe (round trip, cuts, squatting, stop, timeouts, handles)", joined);
}

} // namespace vftest
