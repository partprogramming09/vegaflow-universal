// Integration test: the daemon task is recognised only when its first action is this exe with exactly `--daemon`. The task
// definition is built in memory; nothing is registered with the Task Scheduler.

#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <taskschd.h>

#include <string>

#include "windows/daemon_launcher.hpp"
#include "../test_support.hpp"

namespace vftest {

namespace {

// Returns the verdict for a definition whose first action is `path` + `args` (plus a second exec of `second_path` when given); sets `built` false when COM could not build it.
bool VerdictFor(ITaskService* service, const std::wstring& path, const wchar_t* args, const std::wstring& own_exe, bool& built,
                const wchar_t* second_path = nullptr) {
    built = false;
    ITaskDefinition* definition = nullptr;
    if (FAILED(service->NewTask(0, &definition)) || !definition) return false;
    bool verdict = false;
    IActionCollection* actions = nullptr;
    IAction* action = nullptr;
    IExecAction* exec = nullptr;
    if (SUCCEEDED(definition->get_Actions(&actions)) && SUCCEEDED(actions->Create(TASK_ACTION_EXEC, &action)) &&
        SUCCEEDED(action->QueryInterface(__uuidof(IExecAction), reinterpret_cast<void**>(&exec)))) {
        BSTR p = SysAllocString(path.c_str());
        BSTR a = SysAllocString(args);
        built = SUCCEEDED(exec->put_Path(p)) && SUCCEEDED(exec->put_Arguments(a));
        SysFreeString(p);
        SysFreeString(a);
        if (built && second_path) {
            IAction* extra = nullptr;
            IExecAction* extra_exec = nullptr;
            BSTR sp = SysAllocString(second_path);
            built = SUCCEEDED(actions->Create(TASK_ACTION_EXEC, &extra)) &&
                    SUCCEEDED(extra->QueryInterface(__uuidof(IExecAction), reinterpret_cast<void**>(&extra_exec))) && SUCCEEDED(extra_exec->put_Path(sp));
            SysFreeString(sp);
            if (extra_exec) extra_exec->Release();
            if (extra) extra->Release();
        }
        if (built) verdict = vegaflow::IsOwnDaemonAction(definition, own_exe);
    }
    if (exec) exec->Release();
    if (action) action->Release();
    if (actions) actions->Release();
    definition->Release();
    return verdict;
}

} // namespace

void Test217() {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    wchar_t exe[MAX_PATH * 4] = {};
    const DWORD len = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(sizeof(exe) / sizeof(exe[0])));
    const std::wstring own(exe, len);
    ITaskService* service = nullptr;
    bool connected = false;
    if (SUCCEEDED(com) && len != 0 &&
        SUCCEEDED(CoCreateInstance(__uuidof(TaskScheduler), nullptr, CLSCTX_INPROC_SERVER, __uuidof(ITaskService),
                                   reinterpret_cast<void**>(&service)))) {
        VARIANT none;
        VariantInit(&none);
        connected = SUCCEEDED(service->Connect(none, none, none, none));
    }

    std::wstring other_case = own;
    for (wchar_t& c : other_case) c = (c >= L'a' && c <= L'z') ? static_cast<wchar_t>(c - L'a' + L'A') : c;

    struct Row { const char* name; std::wstring path; const wchar_t* args; bool expected; const wchar_t* second = nullptr; };
    const Row rows[] = {
        {"own exe + --daemon", own, L"--daemon", true},
        {"own exe in another letter case", other_case, L"--daemon", true},
        {"own exe + --daemon --ipc", own, L"--daemon --ipc", false},
        {"another exe", L"C:\\Other\\VegaFlow.exe", L"--daemon", false},
        {"own exe + --daemon, then a second exec action", own, L"--daemon", false, L"C:\\Other\\Evil.exe"},
    };
    bool all = connected;
    std::string detail = connected ? "" : "Task Scheduler not reachable";
    for (const Row& r : rows) {
        if (!connected) break;
        bool built = false;
        const bool got = VerdictFor(service, r.path, r.args, own, built, r.second);
        if (!built || got != r.expected) {
            all = false;
            detail += std::string(detail.empty() ? "" : "; ") + r.name + (built ? ": wrong verdict" : ": definition not built");
        }
    }
    if (service) service->Release();
    if (SUCCEEDED(com)) CoUninitialize();
    RecordResult(all, "Test 217: the daemon task is started only when its single action is this exe with exactly --daemon", detail);
}

} // namespace vftest
