#include "windows/daemon_launcher.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <string>

namespace vegaflow {

namespace {
constexpr const wchar_t* kDaemonArgs = L"--daemon --ipc";
}

ports::LaunchOutcome WindowsDaemonLauncher::LaunchElevated() {
    wchar_t exe[MAX_PATH * 4] = {};
    const DWORD len = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(sizeof(exe) / sizeof(exe[0])));
    if (len == 0 || len >= sizeof(exe) / sizeof(exe[0])) return ports::LaunchOutcome::Failed; // empty or truncated: never launch a guessed path
    // The elevated daemon starts in the folder of its own exe, never in the working directory of an unelevated GUI.
    std::wstring dir(exe, len);
    const size_t slash = dir.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return ports::LaunchOutcome::Failed;
    dir.resize(slash);
    if (dry_run_) return ports::LaunchOutcome::Started;
    // ShellExecuteEx wants COM on the calling thread; this one is a short-lived worker.
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool com_ready = SUCCEEDED(com);
    SHELLEXECUTEINFOW info = {};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    info.lpVerb = L"runas";
    info.lpFile = exe;
    info.lpParameters = kDaemonArgs;
    info.lpDirectory = dir.c_str();
    info.nShow = SW_HIDE;
    ports::LaunchOutcome out = ports::LaunchOutcome::Started;
    if (!ShellExecuteExW(&info)) {
        out = GetLastError() == ERROR_CANCELLED ? ports::LaunchOutcome::Cancelled : ports::LaunchOutcome::Failed;
    } else if (info.hProcess) {
        CloseHandle(info.hProcess); // the daemon runs on its own; this process only needed the start
    }
    if (com_ready) CoUninitialize();
    return out;
}

} // namespace vegaflow
