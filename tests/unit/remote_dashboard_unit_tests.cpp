// Unit tests: where the remote window's dashboard takes its VRAM numbers from (session/remote_dashboard).
// Called by tests/test_main.cpp; see tests/test_support.hpp.

#include <string>

#include "session/remote_dashboard.hpp"
#include "../test_support.hpp"

namespace vftest {

namespace {

using namespace vegaflow;
using namespace vegaflow::session::remote;

// The daemon's numbers win whenever it sent a budget; the local reading is used (and only then asked for) when the budget is 0.
void Test212Row(uint64_t used, uint64_t budget, bool expect_local, const std::string& why) {
    StatusSnapshot status;
    status.vram_local_used_mb = used;
    status.vram_local_budget_mb = budget;
    int reads = 0;
    const VramMb v = DashboardVram(status, [&] {
        ++reads;
        return VramMb{111, 222};
    });
    const VramMb expected = expect_local ? VramMb{111, 222} : VramMb{used, budget};
    RecordResult(v.used_mb == expected.used_mb && v.budget_mb == expected.budget_mb && reads == (expect_local ? 1 : 0),
                 "Test 212: dashboard VRAM " + why + " (pure)");
}

} // namespace

void Test212() {
    Test212Row(0, 0, true, "with no daemon budget reads this process's numbers");
    Test212Row(500, 0, true, "with budget 0 the local reading replaces even a used value");
    Test212Row(2048, 4096, false, "keeps the daemon's numbers and never reads locally");
    Test212Row(0, 4096, false, "with a budget but nothing used keeps the daemon's numbers");
}

} // namespace vftest
