#include "optimize/steam/steam_engine_optimizer.hpp"
#include "optimize/steam/steam_internal.hpp"
#include "optimize/graphics/graphics_optimizer.hpp"
#include "optimize/dxvk_manager.hpp"
#include "windows/registry.hpp"
#include "windows/sandbox_guard.hpp"

#include <optional>

namespace vegaflow {

using namespace steam_internal;

namespace {

bool ContainsInsensitiveW(std::wstring_view haystack, std::wstring_view needle) {
    auto it = std::search(
        haystack.begin(), haystack.end(),
        needle.begin(), needle.end(),
        [](wchar_t a, wchar_t b) {
            return std::towlower(a) == std::towlower(b);
        }
    );
    return it != haystack.end();
}

} // namespace

SteamGameEntry SteamEngineOptimizer::InspectGameDirectory(
    const std::wstring& install_dir,
    uint32_t app_id,
    const std::string& name,
    RegistryPort* reg) {

    SteamGameEntry entry{};
    entry.app_id = app_id;
    entry.name = name;
    entry.install_dir = install_dir;

    std::error_code ec;
    if (!std::filesystem::exists(install_dir, ec)) {
        return entry;
    }

    bool has_anticheat = false;
    bool has_unreal_clues = false;
    bool has_unity_clues = false;
    bool has_source_clues = false;

    std::wstring unreal_shipping_exe;
    std::wstring largest_exe_path;
    uintmax_t largest_exe_size = 0;
    uint32_t exe_count = 0;

    std::error_code walk_ec; // only the folder walk: other calls below reuse `ec` and must not read as a cut walk
    for (auto it = std::filesystem::recursive_directory_iterator(
             install_dir, std::filesystem::directory_options::none, walk_ec);
         it != std::filesystem::recursive_directory_iterator();) {
        if (walk_ec) break; // an unreadable folder could hold the anti-cheat: refuse, do not skip
        if (it.depth() > 6) {
            it.pop(walk_ec);
            continue;
        }

        const auto& path = it->path();
        std::wstring itemPathStr = path.wstring();
        std::wstring filename = path.filename().wstring();

        // 1. Anti-Cheat Check
        if (!has_anticheat) {
            // F3.1: the one list lives in Rust (vf_rust_has_anticheat_signature), shared with SandboxGuard.
            if (SandboxGuard::PathContainsAntiCheatSignature(itemPathStr)) {
                has_anticheat = true;
            }
        }

        // 2. Engine Detection Clues
        if (EndsWithInsensitiveW(filename, L"-win64-shipping.exe") ||
            EndsWithInsensitiveW(filename, L"-wingdk-shipping.exe") ||
            ContainsInsensitiveW(itemPathStr, L"engine\\binaries") ||
            ContainsInsensitiveW(itemPathStr, L"engine/binaries") ||
            (EndsWithInsensitiveW(filename, L".pak") &&
             (ContainsInsensitiveW(itemPathStr, L"content\\paks") || ContainsInsensitiveW(itemPathStr, L"content/paks")))) {
            has_unreal_clues = true;
        }

        if (EqualsInsensitiveW(filename, L"unityplayer.dll") ||
            ContainsInsensitiveW(itemPathStr, L"managed\\unityengine.dll") ||
            ContainsInsensitiveW(itemPathStr, L"managed/unityengine.dll") ||
            (EqualsInsensitiveW(filename, L"boot.config") &&
             EndsWithInsensitiveW(path.parent_path().filename().wstring(), L"_data"))) {
            has_unity_clues = true;
        }

        if (EqualsInsensitiveW(filename, L"engine2.dll") ||
            ContainsInsensitiveW(itemPathStr, L"source2") ||
            EqualsInsensitiveW(filename, L"cs2.exe") ||
            EqualsInsensitiveW(filename, L"dota2.exe") ||
            EqualsInsensitiveW(filename, L"hl2.exe") ||
            EqualsInsensitiveW(filename, L"portal2.exe") ||
            EqualsInsensitiveW(filename, L"left4dead2.exe")) {
            has_source_clues = true;
        }

        // 3. Executable Inspection
        if (it->is_regular_file(ec) && EndsWithInsensitiveW(filename, L".exe")) {
            bool is_auxiliary =
                ContainsInsensitiveW(filename, L"crash") ||
                ContainsInsensitiveW(filename, L"unins") ||
                ContainsInsensitiveW(filename, L"redist") ||
                ContainsInsensitiveW(filename, L"dxsetup") ||
                ContainsInsensitiveW(filename, L"vcredist") ||
                ContainsInsensitiveW(filename, L"cefsubprocess") ||
                ContainsInsensitiveW(filename, L"easyanticheat") ||
                ContainsInsensitiveW(filename, L"beservice") ||
                ContainsInsensitiveW(filename, L"launcher_helper") ||
                ContainsInsensitiveW(filename, L"unitycrashhandler") ||
                // Endfield ships its ACE binaries in their own subfolder, larger than the game. Only the folders
                // inside the install dir are checked: the signature list also holds game names (genshinimpact,
                // zenlesszonezero, starrail), which would otherwise rule out those games' own exe.
                SandboxGuard::PathContainsAntiCheatSignature(path.lexically_relative(install_dir).parent_path().wstring()) ||
                ContainsInsensitiveW(filename, L"platformprocess") ||
                ContainsInsensitiveW(filename, L"qtwebengineprocess") ||
                ContainsInsensitiveW(filename, L"cefview");

            if (!is_auxiliary) {
                exe_count++;
                if (EndsWithInsensitiveW(filename, L"-win64-shipping.exe") ||
                    EndsWithInsensitiveW(filename, L"-wingdk-shipping.exe")) {
                    unreal_shipping_exe = itemPathStr;
                }

                uintmax_t size = std::filesystem::file_size(path, ec);
                if (!ec && size > largest_exe_size) {
                    largest_exe_size = size;
                    largest_exe_path = itemPathStr;
                }
            }
        }

        it.increment(walk_ec);
    }

    // A walk cut by an error (a folder it may not read) cannot prove "no anti-cheat": refuse, never skip.
    entry.has_anticheat = has_anticheat || static_cast<bool>(walk_ec);

    if (has_unreal_clues) {
        entry.engine = GameEngineType::UnrealEngine4_5;
    } else if (has_unity_clues) {
        entry.engine = GameEngineType::Unity;
    } else if (has_source_clues) {
        entry.engine = GameEngineType::Source1_2;
    } else if (exe_count > 0) {
        entry.engine = GameEngineType::NativeDirectX_Vulkan;
    } else {
        entry.engine = GameEngineType::Unknown;
    }

    if (entry.engine == GameEngineType::UnrealEngine4_5 && !unreal_shipping_exe.empty()) {
        entry.primary_exe_path = unreal_shipping_exe;
    } else {
        entry.primary_exe_path = largest_exe_path;
    }

    if (!entry.primary_exe_path.empty()) {
        std::optional<WindowsRegistryPort> local_reg;
        RegistryPort* eff_reg = reg;
        if (!eff_reg) {
            local_reg.emplace();
            eff_reg = &*local_reg;
        }
        entry.flip_model_applied = DxgiFlipTweaks(*eff_reg).HasFlipModelUpgrade(entry.primary_exe_path);
    } else {
        entry.flip_model_applied = false;
    }

    entry.dxvk_installed = !entry.primary_exe_path.empty() &&
        DxvkManager::IsDxvkInstalled(entry.primary_exe_path);

    if (entry.has_anticheat ||
        entry.engine == GameEngineType::Source1_2 ||
        entry.engine == GameEngineType::NativeDirectX_Vulkan) {
        entry.engine_preset_applied = entry.flip_model_applied;
    } else if (entry.engine == GameEngineType::UnrealEngine4_5) {
        auto iniPaths = ResolveAllUnrealEngineIniPaths(entry, L"");
        for (const auto& iniPath : iniPaths) {
            std::filesystem::path pIni(iniPath);
            std::filesystem::path pBak(iniPath + L".vegaflow.bak");
            if (std::filesystem::exists(pBak, ec)) entry.engine_preset_applied = true;
            // The .ini is read even when a .bak exists: the .bak outlives a block the engine erased.
            if (std::filesystem::exists(pIni, ec)) {
                std::string content = ReadFileToString(pIni);
                if (content.find("; [VegaFlowUMA_Start]") != std::string::npos) {
                    entry.engine_preset_applied = true;
                    entry.engine_preset_block_present = true;
                    break;
                }
            }
        }
    } else if (entry.engine == GameEngineType::Unity) {
        std::wstring bootPath = ResolveUnityBootConfigPath(entry, L"");
        if (!bootPath.empty()) {
            std::filesystem::path pBoot(bootPath);
            std::filesystem::path pBak(bootPath + L".vegaflow.bak");
            if (std::filesystem::exists(pBak, ec)) {
                entry.engine_preset_applied = true;
            } else if (std::filesystem::exists(pBoot, ec)) {
                std::string content = ReadFileToString(pBoot);
                entry.engine_preset_applied = (content.find("gfx-enable-native-gfx-jobs=1") != std::string::npos);
            }
        }
    }

    return entry;
}

const char* SteamEngineOptimizer::EngineTypeToString(GameEngineType type) { return ::vegaflow::EngineTypeToString(type); }

} // namespace vegaflow
