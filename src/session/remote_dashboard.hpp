#pragma once
// The pure rule of the remote window's dashboard: where its VRAM numbers come from. The rest of the status -> GuiDashboardData
// mapping stays in app/gui_remote_mode because GuiDashboardData lives in ui/ (it pulls windows.h in, and session/ may not).

#include <cstdint>
#include <functional>

#include "model/status_snapshot.hpp"

namespace vegaflow::session::remote {

struct VramMb {
    uint64_t used_mb = 0;
    uint64_t budget_mb = 0;
};

// The daemon's numbers, except when it sent no GPU budget (no game running): then `read_idle` (this process's own reading) decides.
// `read_idle` is called only in that case, so the caller pays for the reading only when it is used.
VramMb DashboardVram(const StatusSnapshot& status, const std::function<VramMb()>& read_idle);

} // namespace vegaflow::session::remote
