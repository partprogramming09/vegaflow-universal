#pragma once
// Security review F6 #1: which registry sources may name the Steam folder, and which `installdir` values of an appmanifest
// are acceptable. Pure (no Windows), so the host tests run it. The elevated daemon feeds SandboxGuard from these paths, so it
// must not read what an unelevated process of the same user can write (HKCU).

#include <string>
#include <vector>

namespace vegaflow {

enum class SteamPathSource { HkcuSteamPath, HklmInstallPath, DefaultFolder };

// The sources to try, in order. `trusted_only` (always the case when the process is elevated) leaves out HKCU, which any
// process of the user can rewrite without elevation.
std::vector<SteamPathSource> SteamPathSources(bool trusted_only);

// `installdir` of an appmanifest becomes <library>\steamapps\common\<installdir>: it must be one plain folder name. Refused:
// empty, "." or "..", any path separator ('/' or '\\'), a drive colon or other characters Windows forbids in a name, a leading
// space or trailing dot/space, and control characters.
bool IsSafeInstallDirName(const std::string& installdir);

} // namespace vegaflow
