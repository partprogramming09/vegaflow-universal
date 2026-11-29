// Unit test (review 2 of the F6 security patches, B): the folder the elevated daemon starts in. A drive root keeps its backslash
// ("C:" alone would be the current folder of drive C). Runs on the host.

#include <cwchar>
#include <string>
#include <vector>

#include "windows/daemon_launch_dir.hpp"
#include "../test_support.hpp"

namespace vftest {

void Test200() {
    struct Row { const wchar_t* exe; const wchar_t* dir; };
    const std::vector<Row> rows = {
        {L"C:\\Program Files\\VegaFlow\\vegaflow_gui.exe", L"C:\\Program Files\\VegaFlow"},
        {L"C:\\x.exe", L"C:\\"},                               // drive root: keeps the backslash
        {L"C:/x.exe", L"C:/"},                                  // the same with a forward slash
        {L"\\\\srv\\share\\VegaFlow\\x.exe", L"\\\\srv\\share\\VegaFlow"}, // UNC
        {L"\\\\srv\\share\\x.exe", L"\\\\srv\\share"},
        {L"\\\\?\\C:\\x.exe", L"\\\\?\\C:\\"},
        {L"\\x.exe", L"\\"},
        {L"x.exe", L""},                                        // no folder at all: the caller refuses to launch
        {L"", L""},
    };
    std::string bad;
    for (const Row& r : rows) {
        if (vegaflow::LaunchDirectoryOf(r.exe) != r.dir) bad += " [" + std::string(r.exe, r.exe + std::wcslen(r.exe)) + "]";
    }
    RecordResult(bad.empty(), "Test 200: the daemon's start folder keeps the backslash of a drive root and drops the last one elsewhere (normal, UNC)", bad);
}

} // namespace vftest
