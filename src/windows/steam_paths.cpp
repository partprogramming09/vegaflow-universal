#include "windows/steam_paths.hpp"
#include "bridge/ffi_callback_guard.hpp"
#include "bridge/rust_bridge.h"
#include "windows/privileges.hpp"
#include "windows/registry.hpp"
#include "windows/steam_path_policy.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace vegaflow {

namespace {

bool IsDirectory(const std::wstring& path) {
    std::error_code ec;
    return !path.empty() && std::filesystem::is_directory(path, ec);
}

std::wstring Utf8ToWidePath(const char* utf8, size_t len) {
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, static_cast<int>(len), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, static_cast<int>(len), out.data(), n);
    return out;
}

void AddUnique(std::vector<std::wstring>& list, std::wstring path) {
    std::replace(path.begin(), path.end(), L'/', L'\\');
    while (path.size() > 3 && path.back() == L'\\') path.pop_back();
    for (const auto& existing : list) {
        if (_wcsicmp(existing.c_str(), path.c_str()) == 0) return;
    }
    list.push_back(std::move(path));
}

} // namespace

std::wstring FindSteamInstallPath() { return FindSteamInstallPath(PrivilegeManager::IsProcessElevated()); }

std::wstring FindSteamInstallPath(bool trusted_only) {
    for (const SteamPathSource source : SteamPathSources(trusted_only)) {
        std::wstring path;
        switch (source) {
            case SteamPathSource::HkcuSteamPath:
                if (!QueryRegString(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", path)) continue;
                break;
            case SteamPathSource::HklmInstallPath:
                if (!QueryRegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve\\Steam", L"InstallPath", path)) continue;
                break;
            case SteamPathSource::DefaultFolder: path = L"C:\\Program Files (x86)\\Steam"; break;
        }
        std::replace(path.begin(), path.end(), L'/', L'\\');
        if (IsDirectory(path)) return path;
    }
    return L"";
}

std::vector<std::wstring> ReadSteamLibraryFolders(const std::wstring& steam_install) {
    std::vector<std::wstring> folders;
    if (steam_install.empty()) return folders;
    AddUnique(folders, steam_install);

    std::ifstream file(std::filesystem::path(steam_install) / L"steamapps" / L"libraryfolders.vdf", std::ios::binary);
    if (!file) return folders;
    const std::string vdf((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

    // Called from Rust: an exception must not unwind through it.
    auto on_path = [](void* ctx, const char* utf8, size_t len) noexcept {
        RunCallbackGuarded([&] {
            std::wstring wide = Utf8ToWidePath(utf8, len);
            if (!wide.empty()) AddUnique(*static_cast<std::vector<std::wstring>*>(ctx), std::move(wide));
        });
    };
    vf_rust_steam_library_paths(vdf.data(), vdf.size(), on_path, &folders);
    // A callback that threw left the list partial: an incomplete set of library roots must not widen or narrow the sandbox.
    if (ConsumeCallbackFailure()) return {};
    return folders;
}

} // namespace vegaflow
