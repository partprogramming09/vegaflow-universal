#include "windows/daemon_launch_dir.hpp"

namespace vegaflow {

std::wstring LaunchDirectoryOf(const std::wstring& exe_path) {
    const size_t slash = exe_path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return std::wstring();
    const bool drive_root = slash == 0 || exe_path[slash - 1] == L':';
    return exe_path.substr(0, drive_root ? slash + 1 : slash);
}

} // namespace vegaflow
