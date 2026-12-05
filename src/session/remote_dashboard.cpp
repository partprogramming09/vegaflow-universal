#include "session/remote_dashboard.hpp"

namespace vegaflow::session::remote {

VramMb DashboardVram(const StatusSnapshot& status, const std::function<VramMb()>& read_idle) {
    if (status.vram_local_budget_mb == 0 && read_idle) return read_idle();
    return {status.vram_local_used_mb, status.vram_local_budget_mb};
}

} // namespace vegaflow::session::remote
