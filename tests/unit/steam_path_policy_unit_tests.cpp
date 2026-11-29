// Unit test (security review F6 #1): which registry sources may name the Steam folder (never HKCU for a trusted caller) and
// which appmanifest `installdir` values are plain folder names. Runs on the host.

#include <string>
#include <vector>

#include "windows/steam_path_policy.hpp"
#include "../test_support.hpp"

namespace vftest {

void Test198() {
    using vegaflow::IsSafeInstallDirName;
    using vegaflow::SteamPathSource;
    using vegaflow::SteamPathSources;
    std::vector<std::string> failures;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) failures.push_back(what);
    };

    const auto trusted = SteamPathSources(true);
    check(trusted == std::vector<SteamPathSource>{SteamPathSource::HklmInstallPath, SteamPathSource::DefaultFolder},
          "trusted caller: HKLM then the default folder only");
    for (const SteamPathSource s : trusted) check(s != SteamPathSource::HkcuSteamPath, "trusted caller never reads HKCU");
    const auto user = SteamPathSources(false);
    check(user == std::vector<SteamPathSource>{SteamPathSource::HkcuSteamPath, SteamPathSource::HklmInstallPath, SteamPathSource::DefaultFolder},
          "unelevated caller keeps HKCU first");

    for (const char* good : {"Half-Life", "Cyberpunk 2077", "a.b", "Game_1", "Ünïcode"})
        check(IsSafeInstallDirName(good), std::string("accepted: ") + good);
    for (const char* bad : {"", ".", "..", "..\\..\\Windows", "../x", "a/b", "a\\b", "C:\\Windows", "C:", "\\\\server\\share", "x:y", "a*b", "a?b",
                            "a\"b", "a<b", "a>b", "a|b", " lead", "trail ", "trail.", "tab\there"})
        check(!IsSafeInstallDirName(bad), std::string("refused: ") + bad);
    check(!IsSafeInstallDirName(std::string("nul\0x", 5)), "embedded NUL refused");

    std::string joined;
    for (const auto& f : failures) joined += f + "; ";
    RecordResult(failures.empty(), "Test 198: Steam path sources by trust and installdir names (pure)", joined);
}

} // namespace vftest
