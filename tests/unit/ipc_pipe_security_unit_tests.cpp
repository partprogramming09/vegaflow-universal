// Unit test (F6.3b): the pure half of the pipe's security: name, SDDL text and who may connect. Runs on the host.

#include <string>
#include <vector>

#include "windows/ipc_pipe_security.hpp"
#include "../test_support.hpp"

namespace vftest {

namespace {

using vegaflow::ClientAllowed;
using vegaflow::ClientDenyReason;
using vegaflow::ClientFacts;
using vegaflow::DaemonFacts;

const char* kMe = "S-1-5-21-111-222-333-1001";
const char* kOther = "S-1-5-21-111-222-333-1002";

struct Row {
    const char* name;
    ClientFacts client;
    bool allowed;
    const char* reason;
};

const char* kSystem = "S-1-5-18";
ClientFacts Good() { return {kMe, 0x2000, false, 1}; }
ClientFacts With(const std::string& sid, uint32_t rid, bool appc, uint32_t session) { return {sid, rid, appc, session}; }

} // namespace

void Test177() {
    const DaemonFacts daemon{kMe, 1};
    std::vector<std::string> failures;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) failures.push_back(what);
    };

    check(vegaflow::PipeNameForSession(3) == L"\\\\.\\pipe\\VegaFlow-ipc-3", "pipe name");
    check(vegaflow::PipeNameForSession(0) == L"\\\\.\\pipe\\VegaFlow-ipc-0", "pipe name session 0");

    check(vegaflow::BuildPipeSddl(kMe) ==
              std::string("O:BAD:P(A;;GA;;;SY)(A;;0x0012019b;;;") + kMe + ")S:(ML;;NWNR;;;ME)",
          "exact SDDL");
    for (const char* bad : {"", "S-1", "S-1-", "S-1-5-", "S-1--5", "x-1-5-18", "S-1-5-21)(A;;GA;;;WD", "S-1-5-21 ", "S-1-5-2a",
                            "D:P(A;;GA;;;WD)"})
        check(vegaflow::BuildPipeSddl(bad).empty(), std::string("malformed SID refused: ") + bad);
    check(vegaflow::BuildPipeSddl(std::string(200, '1')).empty(), "overlong SID refused");

    const std::vector<Row> rows = {
        {"same user, medium, same session", Good(), true, ""},
        {"same user, high integrity", With(kMe, 0x3000, false, 1), true, ""},
        {"different user", With(kOther, 0x2000, false, 1), false, "user"},
        {"different user, high integrity (another administrator)", With(kOther, 0x3000, false, 1), false, "user"},
        {"SYSTEM", With(kSystem, 0x4000, false, 1), true, ""},
        {"SYSTEM in another session", With(kSystem, 0x4000, false, 0), false, "session"},
        {"low integrity", With(kMe, 0x1000, false, 1), false, "integrity"},
        {"untrusted integrity", With(kMe, 0, false, 1), false, "integrity"},
        {"appcontainer", With(kMe, 0x2000, true, 1), false, "appcontainer"},
        {"appcontainer SYSTEM", With(kSystem, 0x4000, true, 1), false, "appcontainer"},
        {"other session", With(kMe, 0x2000, false, 2), false, "session"},
        {"empty user", With("", 0x2000, false, 1), false, "user"},
    };
    for (const Row& r : rows) {
        check(ClientAllowed(r.client, daemon) == r.allowed, std::string("allowed: ") + r.name);
        check(std::string(ClientDenyReason(r.client, daemon)) == r.reason, std::string("reason: ") + r.name);
    }
    // A daemon that does not know its own user admits nobody, not even an empty client user.
    check(!ClientAllowed(With("", 0x2000, false, 1), DaemonFacts{"", 1}), "daemon without a user admits nobody");

    std::string joined;
    for (const auto& f : failures) joined += f + "; ";
    RecordResult(failures.empty(), "Test 177: pipe name, SDDL and client admission rule (pure)", joined);
}

// Security review F6 #2: a restricted token of the same user, at Medium or High, is refused; the reason is "restricted".
void Test195() {
    const DaemonFacts daemon{kMe, 1};
    std::vector<std::string> failures;
    auto restricted = [&](ClientFacts f) {
        f.is_restricted = true;
        return f;
    };
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) failures.push_back(what);
    };
    check(!ClientAllowed(restricted(Good()), daemon), "restricted medium refused");
    check(std::string(ClientDenyReason(restricted(Good()), daemon)) == "restricted", "reason restricted");
    check(!ClientAllowed(restricted(With(kMe, 0x3000, false, 1)), daemon), "restricted high refused");
    check(!ClientAllowed(restricted(With(kSystem, 0x4000, false, 1)), daemon), "restricted SYSTEM refused");
    check(ClientAllowed(Good(), daemon), "unrestricted same user still allowed");
    std::string joined;
    for (const auto& f : failures) joined += f + "; ";
    RecordResult(failures.empty(), "Test 195: restricted tokens are refused (pure)", joined);
}

} // namespace vftest
