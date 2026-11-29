#include "windows/steam_path_policy.hpp"

namespace vegaflow {

std::vector<SteamPathSource> SteamPathSources(bool trusted_only) {
    if (trusted_only) return {SteamPathSource::HklmInstallPath, SteamPathSource::DefaultFolder};
    return {SteamPathSource::HkcuSteamPath, SteamPathSource::HklmInstallPath, SteamPathSource::DefaultFolder};
}

bool IsSafeInstallDirName(const std::string& name) {
    if (name.empty() || name == "." || name == "..") return false;
    if (name.front() == ' ' || name.back() == ' ' || name.back() == '.') return false;
    for (const unsigned char c : name) {
        if (c < 0x20) return false;
        switch (c) {
            case '/': case '\\': case ':': case '*': case '?': case '"': case '<': case '>': case '|': return false;
            default: break;
        }
    }
    return true;
}

} // namespace vegaflow
