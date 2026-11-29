// Unit test (F6.4a): the pure rules of the pipe client: whom to trust at the other end of the pipe, and the reconnect
// back-off. Runs on the host.

#include <string>
#include <vector>

#include "windows/ipc_pipe_client_policy.hpp"
#include "../test_support.hpp"

namespace vftest {

namespace {

using vegaflow::ipcclient::BackoffPolicy;
using vegaflow::ipcclient::ClientFacts;
using vegaflow::ipcclient::ServerDistrustReason;
using vegaflow::ipcclient::ServerFacts;
using vegaflow::ipcclient::ServerTrusted;

const char* kMe = "S-1-5-21-111-222-333-1001";
const char* kOther = "S-1-5-21-111-222-333-1002";
const wchar_t* kExe = L"C:\\Program Files\\VegaFlow\\vegaflow_daemon.exe";

struct Row {
    const char* name;
    ServerFacts server;
    const char* reason;
};

} // namespace

void Test182() {
    std::vector<std::string> failures;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) failures.push_back(what);
    };

    const ClientFacts me{kMe, kExe};
    const std::vector<Row> rows = {
        {"the daemon: elevated, same user, same image", {true, kMe, kExe}, ""},
        {"same image with other letter case", {true, kMe, L"c:\\program files\\vegaflow\\VEGAFLOW_DAEMON.EXE"}, ""},
        {"another user, elevated, same image", {true, kOther, kExe}, "user"},
        {"SYSTEM daemon is trusted (symmetric with the server)", {true, "S-1-5-18", kExe}, ""},
        {"SYSTEM but other image", {true, "S-1-5-18", L"C:\\Users\\x\\evil.exe"}, "image"},
        {"plan B: owner Administrators, same image", {false, "S-1-5-32-544", kExe, true}, ""},
        {"plan B: owner SYSTEM, same image", {false, "S-1-5-18", kExe, true}, ""},
        {"plan B: owner is the plain user (not elevated squatter)", {false, kMe, kExe, true}, "owner"},
        {"plan B: owner Administrators, other image", {false, "S-1-5-32-544", L"C:\\x\\evil.exe", true}, "image"},
        {"plan B: empty owner", {false, "", kExe, true}, "empty-user"},
        {"same user, not elevated", {false, kMe, kExe}, "not-elevated"},
        {"other path, same file name", {true, kMe, L"C:\\Users\\x\\AppData\\vegaflow_daemon.exe"}, "image"},
        {"other file name, same folder", {true, kMe, L"C:\\Program Files\\VegaFlow\\evil.exe"}, "image"},
        {"prefix of the path", {true, kMe, L"C:\\Program Files\\VegaFlow\\vegaflow_daemon.exe.bak"}, "image"},
        {"empty image path", {true, kMe, L""}, "empty-image"},
        {"empty user", {true, "", kExe}, "empty-user"},
    };
    for (const Row& r : rows) {
        check(std::string(ServerDistrustReason(r.server, me)) == r.reason, std::string("reason: ") + r.name);
        check(ServerTrusted(r.server, me) == (r.reason[0] == '\0'), std::string("trusted: ") + r.name);
    }
    // A client that does not know itself trusts nobody, not even an equally empty server.
    check(!ServerTrusted({true, "", L""}, {"", L""}), "empty client and empty server");
    check(!ServerTrusted({true, kMe, kExe}, {kMe, L""}), "client without image path");
    check(!ServerTrusted({true, kMe, kExe}, {"", kExe}), "client without user");

    // Back-off: 250 ms, 500, 1 s, 2 s, 4 s, then 5 s; success starts over.
    {
        BackoffPolicy b;
        check(b.MayAttempt(0) && b.WaitMs(0) == 0 && b.delay_ms() == 0, "fresh policy allows a try now");
        uint64_t now = 1000;
        const std::vector<uint32_t> expected = {250, 500, 1000, 2000, 4000, 5000, 5000, 5000};
        for (uint32_t want : expected) {
            b.OnFailure(now);
            check(b.delay_ms() == want, "delay " + std::to_string(want) + " got " + std::to_string(b.delay_ms()));
            check(!b.MayAttempt(now) && b.WaitMs(now) == want, "closed right after a failure, delay " + std::to_string(want));
            check(!b.MayAttempt(now + want - 1) && b.WaitMs(now + want - 1) == 1, "closed 1 ms early, delay " + std::to_string(want));
            check(b.MayAttempt(now + want) && b.WaitMs(now + want) == 0, "open on time, delay " + std::to_string(want));
            now += want;
        }
        b.OnSuccess();
        check(b.MayAttempt(0) && b.delay_ms() == 0, "success reopens at once");
        b.OnFailure(50);
        check(b.delay_ms() == 250, "after a success the delay starts over");
    }

    std::string joined;
    for (const auto& f : failures) joined += f + "; ";
    RecordResult(failures.empty(), "Test 182: pipe client trust rule and reconnect back-off (pure)", joined);
}

} // namespace vftest
