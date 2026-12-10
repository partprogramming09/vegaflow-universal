#include "windows/daemon_launcher.hpp"
#include "windows/daemon_launch_dir.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <shellapi.h>
#include <taskschd.h>

#include <string>

namespace vegaflow {

namespace {
constexpr const wchar_t* kDaemonArgs = L"--daemon --ipc";
constexpr const wchar_t* kTaskName = L"VegaFlow";
constexpr const wchar_t* kTaskArgs = L"--daemon"; // what the installer registers; anything else is not "the daemon task"
// Releases the COM pointer on every exit path.
template <class T>
struct ComPtr {
    T* p = nullptr;
    ComPtr() = default;
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    ~ComPtr() { if (p) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() const { return p; }
};

struct Bstr {
    BSTR s = nullptr;
    Bstr() = default;
    explicit Bstr(const wchar_t* text) : s(SysAllocString(text)) {}
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;
    ~Bstr() { if (s) SysFreeString(s); }
    BSTR* operator&() { return &s; }
};

std::wstring FullPath(std::wstring path) {
    if (path.size() >= 2 && path.front() == L'"' && path.back() == L'"') path = path.substr(1, path.size() - 2);
    wchar_t expanded[MAX_PATH * 4] = {};
    const DWORD e = ExpandEnvironmentStringsW(path.c_str(), expanded, static_cast<DWORD>(sizeof(expanded) / sizeof(expanded[0])));
    if (e == 0 || e > sizeof(expanded) / sizeof(expanded[0])) return {};
    wchar_t full[MAX_PATH * 4] = {};
    const DWORD n = GetFullPathNameW(expanded, static_cast<DWORD>(sizeof(full) / sizeof(full[0])), full, nullptr);
    if (n == 0 || n >= sizeof(full) / sizeof(full[0])) return {};
    return std::wstring(full, n);
}

bool SamePath(const std::wstring& a, const std::wstring& b) {
    const std::wstring fa = FullPath(a);
    const std::wstring fb = FullPath(b);
    if (fa.empty() || fb.empty()) return false;
    return CompareStringOrdinal(fa.c_str(), static_cast<int>(fa.size()), fb.c_str(), static_cast<int>(fb.size()), TRUE) == CSTR_EQUAL;
}

} // namespace

// The task must have exactly one action, an exec of this exe; the exact-argument check keeps a test build from starting the installed daemon.
// The interface ids come from taskschd.h: a hand-typed one once failed QueryInterface and sent every start to the UAC prompt.
bool IsOwnDaemonAction(ITaskDefinition* definition, const std::wstring& own_exe) {
    if (!definition) return false;
    ComPtr<IActionCollection> actions;
    if (FAILED(definition->get_Actions(&actions))) return false;
    LONG count = 0;
    if (FAILED(actions->get_Count(&count)) || count != 1) return false; // a second action would run something else under Highest
    ComPtr<IAction> action;
    if (FAILED(actions->get_Item(1, &action))) return false; // collections are 1-based
    ComPtr<IExecAction> exec;
    if (FAILED(action->QueryInterface(__uuidof(IExecAction), reinterpret_cast<void**>(&exec)))) return false;
    Bstr path;
    Bstr args;
    if (FAILED(exec->get_Path(&path)) || !path.s || FAILED(exec->get_Arguments(&args))) return false;
    if (!SamePath(path.s, own_exe)) return false;
    return std::wstring(args.s ? args.s : L"") == kTaskArgs;
}

namespace {

// Runs the installer's `VegaFlow` task (RunLevel Highest, so no UAC). The task is only used when its action is THIS exe with exactly
// `--daemon`: a test build in another folder must never start the installed daemon. Any failure returns false and the caller falls
// back to "runas". COM must already be initialised on this thread.
bool RunDaemonTask(const std::wstring& own_exe) {
    ComPtr<ITaskService> service;
    if (FAILED(CoCreateInstance(__uuidof(TaskScheduler), nullptr, CLSCTX_INPROC_SERVER, __uuidof(ITaskService), reinterpret_cast<void**>(&service)))) return false;
    VARIANT none;
    VariantInit(&none);
    if (FAILED(service->Connect(none, none, none, none))) return false;
    Bstr root(L"\\");
    ComPtr<ITaskFolder> folder;
    if (FAILED(service->GetFolder(root.s, &folder))) return false;
    Bstr name(kTaskName);
    ComPtr<IRegisteredTask> task;
    if (FAILED(folder->GetTask(name.s, &task))) return false;
    ComPtr<ITaskDefinition> definition;
    if (FAILED(task->get_Definition(&definition))) return false;
    if (!IsOwnDaemonAction(definition.p, own_exe)) return false;
    ComPtr<IRunningTask> running;
    return SUCCEEDED(task->Run(none, &running));
}
} // namespace

ports::LaunchOutcome WindowsDaemonLauncher::Launch() {
    wchar_t exe[MAX_PATH * 4] = {};
    const DWORD len = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(sizeof(exe) / sizeof(exe[0])));
    if (len == 0 || len >= sizeof(exe) / sizeof(exe[0])) return ports::LaunchOutcome::Failed; // empty or truncated: never launch a guessed path
    // The elevated daemon starts in the folder of its own exe, never in the working directory of an unelevated GUI.
    const std::wstring dir = LaunchDirectoryOf(std::wstring(exe, len));
    if (dir.empty()) return ports::LaunchOutcome::Failed;
    if (dry_run_) return ports::LaunchOutcome::Started;
    // ShellExecuteEx and the Task Scheduler both want COM on the calling thread; this one is a short-lived worker.
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool com_ready = SUCCEEDED(com);
    if (com_ready) {
        bool by_task = false;
        try { by_task = RunDaemonTask(std::wstring(exe, len)); } catch (...) {} // an allocation failure must not leave the worker thread
        if (by_task) {
            CoUninitialize();
            return ports::LaunchOutcome::Started;
        }
    }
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
