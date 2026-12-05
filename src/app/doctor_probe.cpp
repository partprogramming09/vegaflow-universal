#include "app/doctor_probe.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cwctype>
#include <set>

#include "detect/hardware_profiler.hpp"
#include "detect/process_detector.hpp"
#include "ports/text_convert.hpp"
#include "session/config.hpp"
#include "session/profile_reasons.hpp"
#include "ports/config_location.hpp"
#include "windows/privileges.hpp"
#include "windows/registry.hpp"
#include "windows/safe_file_system.hpp"
#include "windows/power_mode.hpp"
#include "windows/system_counters.hpp"

namespace vegaflow::app {

namespace {

std::string Narrow(const std::wstring& w) { return WideToUtf8(w); }

DoctorDisk ProbeDisk(const std::string& label, const std::wstring& any_path_on_drive) {
    DoctorDisk d;
    d.label = label;
    wchar_t root[MAX_PATH] = {};
    if (!GetVolumePathNameW(any_path_on_drive.c_str(), root, MAX_PATH)) {
        d.path = Narrow(any_path_on_drive);
        return d;
    }
    d.path = Narrow(root);
    ULARGE_INTEGER avail{}, total{}, free_all{};
    if (GetDiskFreeSpaceExW(root, &avail, &total, &free_all)) {
        d.probed = true;
        d.free_bytes = avail.QuadPart;
        d.total_bytes = total.QuadPart;
    }
    return d;
}

std::string NameOf(COMPUTER_NAME_FORMAT format) {
    wchar_t buf[256] = {};
    DWORD n = 256;
    return GetComputerNameExW(format, buf, &n) ? Narrow(std::wstring(buf, n)) : std::string();
}

// ---- Machine facts: every read opens the registry with KEY_READ | KEY_WOW64_64KEY and writes nothing. ----

bool OpenKeyForRead(HKEY root, const wchar_t* sub_key, HKEY& key) {
    return RegOpenKeyExW(root, sub_key, 0, KEY_READ | KEY_WOW64_64KEY, &key) == ERROR_SUCCESS;
}

bool IsNotFound(LONG rc) { return rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND; }

// What reading one registry key gave: there, not there, or there but unreadable (access denied and the like).
enum class KeyRead { Ok, Missing, Unreadable };

// A REG_DWORD value; false when the key or value is missing or is not a DWORD.
bool ReadDword(HKEY root, const wchar_t* sub_key, const wchar_t* name, DWORD& out) {
    HKEY key = nullptr;
    if (!OpenKeyForRead(root, sub_key, key)) return false;
    DWORD type = 0, size = sizeof(DWORD), value = 0;
    const LONG rc = RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(&value), &size);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS || type != REG_DWORD || size != sizeof(DWORD)) return false;
    out = value;
    return true;
}

std::optional<DoctorDisplay> ProbePrimaryDisplay() {
    DISPLAY_DEVICEW dd{};
    dd.cb = sizeof(dd);
    for (DWORD i = 0; EnumDisplayDevicesW(nullptr, i, &dd, 0); ++i) {
        const bool primary = (dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) != 0 && (dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) != 0;
        if (primary) {
            DEVMODEW now{};
            now.dmSize = sizeof(now);
            if (!EnumDisplaySettingsW(dd.DeviceName, ENUM_CURRENT_SETTINGS, &now)) return std::nullopt;
            DoctorDisplay d;
            d.width = now.dmPelsWidth;
            d.height = now.dmPelsHeight;
            d.current_hz = now.dmDisplayFrequency > 1 ? now.dmDisplayFrequency : 0; // 0 and 1 mean "hardware default"
            // The best rate the monitor lists at this same resolution. The cap only guards against a driver that never says "no more".
            for (DWORD mode = 0; mode < 4096; ++mode) {
                DEVMODEW m{};
                m.dmSize = sizeof(m);
                if (!EnumDisplaySettingsW(dd.DeviceName, mode, &m)) break;
                if (m.dmPelsWidth == d.width && m.dmPelsHeight == d.height && m.dmDisplayFrequency > 1) d.max_hz = std::max<uint32_t>(d.max_hz, m.dmDisplayFrequency);
            }
            return d;
        }
        dd = DISPLAY_DEVICEW{};
        dd.cb = sizeof(dd);
    }
    return std::nullopt;
}

bool IsAbsoluteWindowsPath(const std::wstring& p) {
    return (p.size() >= 3 && std::iswalpha(p[0]) && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/')) || (p.size() >= 3 && p[0] == L'\\' && p[1] == L'\\');
}

// True only when Windows says the file or its folder is not there; "access denied" and the like are not "gone".
bool FileIsGone(const std::wstring& path) {
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return false;
    return IsNotFound(static_cast<LONG>(GetLastError()));
}

// The names of the values of the Vulkan ImplicitLayers key whose data is the DWORD 0 (enabled).
KeyRead EnabledImplicitLayers(HKEY root, std::vector<std::wstring>& out) {
    HKEY key = nullptr;
    const LONG open_rc = RegOpenKeyExW(root, L"SOFTWARE\\Khronos\\Vulkan\\ImplicitLayers", 0, KEY_READ | KEY_WOW64_64KEY, &key);
    if (open_rc != ERROR_SUCCESS) return IsNotFound(open_rc) ? KeyRead::Missing : KeyRead::Unreadable;
    DWORD max_name = 0;
    if (RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &max_name, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
        RegCloseKey(key);
        return KeyRead::Unreadable;
    }
    std::vector<wchar_t> name(static_cast<size_t>(max_name) + 1);
    for (DWORD i = 0;; ++i) {
        DWORD name_len = static_cast<DWORD>(name.size()), type = 0, data = 1, data_size = sizeof(DWORD);
        const LONG rc = RegEnumValueW(key, i, name.data(), &name_len, nullptr, &type, reinterpret_cast<LPBYTE>(&data), &data_size);
        if (rc == ERROR_NO_MORE_ITEMS) break;
        if (rc == ERROR_MORE_DATA) continue; // data larger than a DWORD: not a layer switch
        if (rc != ERROR_SUCCESS) break;
        if (type == REG_DWORD && data == 0) out.emplace_back(name.data(), name_len);
    }
    RegCloseKey(key);
    return KeyRead::Ok;
}

std::wstring LowerCase(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return s;
}

std::optional<std::vector<std::string>> ProbeOrphanVulkanLayers() {
    std::vector<std::wstring> enabled;
    // A missing key is a normal machine (no layers there); a key that exists but cannot be read makes the whole answer unknown.
    if (EnabledImplicitLayers(HKEY_LOCAL_MACHINE, enabled) == KeyRead::Unreadable) return std::nullopt;
    if (EnabledImplicitLayers(HKEY_CURRENT_USER, enabled) == KeyRead::Unreadable) return std::nullopt;
    std::vector<std::string> orphans;
    std::set<std::wstring> seen;
    for (const std::wstring& path : enabled) {
        if (!IsAbsoluteWindowsPath(path) || !seen.insert(LowerCase(path)).second) continue;
        if (FileIsGone(path)) orphans.push_back(Narrow(path));
    }
    return orphans;
}

} // namespace

bool WindowsDoctorProbe::IsElevated() { return PrivilegeManager::IsProcessElevated(); }

DoctorDisk WindowsDoctorProbe::ProbeSystemDrive() {
    wchar_t sys_dir[MAX_PATH] = {};
    GetSystemDirectoryW(sys_dir, MAX_PATH);
    return ProbeDisk("System drive", sys_dir);
}

std::optional<DoctorDisk> WindowsDoctorProbe::ProbeActiveGameDrive() {
    if (const auto game = ProcessDetector::DetectActiveGame()) return ProbeDisk("Game drive", game->full_path);
    return std::nullopt;
}

std::vector<DoctorCacheDir> WindowsDoctorProbe::ProbeShaderCaches() {
    std::vector<DoctorCacheDir> out;
    WindowsRegistryPort reg;
    for (const ShaderCacheReport& c : reg.InspectShaderCaches()) out.push_back({Narrow(c.path), c.total_size_bytes, c.file_count, c.exists});
    return out;
}

std::vector<std::string> WindowsDoctorProbe::ProfileReasons() {
    const SystemHardwareProfile hw = HardwareProfiler::DetectHardware();
    return session::DecisionReasonTexts(HardwareProfiler::BuildOptimizationPolicy(hw).decision_reasons);
}

std::string WindowsDoctorProbe::ConfigWarning() {
    SafeFileSystem fs;
    const std::wstring path = ConfigFilePath();
    ConfigStore store(fs, path, ConfigLocationTrusted(path));
    store.Load();
    return store.Report().Warning();
}

std::vector<std::string> WindowsDoctorProbe::RunningProcesses() {
    std::vector<std::string> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W e{};
        e.dwSize = sizeof e;
        for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e)) out.push_back(Narrow(e.szExeFile));
        CloseHandle(snap);
    }
    return out;
}

std::string WindowsDoctorProbe::ComputerName() {
    std::string name = NameOf(ComputerNameDnsHostname);
    wchar_t netbios[64] = {};
    DWORD nb = 64;
    if (name.empty() && GetComputerNameW(netbios, &nb)) name = Narrow(std::wstring(netbios, nb));
    return name;
}

std::string WindowsDoctorProbe::DomainName() { return NameOf(ComputerNameDnsDomain); }

DoctorMachine WindowsDoctorProbe::ProbeMachine() {
    DoctorMachine m;
    // Each fact is read on its own: one that fails stays unknown and the others still answer.
    try {
        if (const uint32_t dimms = CountPopulatedDimmSlots(); dimms > 0) m.memory_modules = dimms;
    } catch (...) {}
    try {
        m.display = ProbePrimaryDisplay();
    } catch (...) {}
    try {
        DWORD v = 0;
        if (ReadDword(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\GraphicsDrivers", L"HwSchMode", v)) {
            if (v == 2) m.hags = true;
            else if (v == 1) m.hags = false; // any other value stays unknown
        }
    } catch (...) {}
    try {
        // No key or no value means the feature was never configured: off. Any other failure (access denied) stays unknown.
        HKEY key = nullptr;
        const LONG open_rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\DeviceGuard\\Scenarios\\HypervisorEnforcedCodeIntegrity", 0,
                                           KEY_READ | KEY_WOW64_64KEY, &key);
        if (IsNotFound(open_rc)) {
            m.hvci = false;
        } else if (open_rc == ERROR_SUCCESS) {
            DWORD type = 0, size = sizeof(DWORD), v = 0;
            const LONG rc = RegQueryValueExW(key, L"Enabled", nullptr, &type, reinterpret_cast<LPBYTE>(&v), &size);
            RegCloseKey(key);
            if (IsNotFound(rc)) m.hvci = false;
            else if (rc == ERROR_SUCCESS && type == REG_DWORD && size == sizeof(DWORD)) m.hvci = v == 1;
        }
    } catch (...) {}
    try {
        m.orphan_vulkan_layers = ProbeOrphanVulkanLayers();
    } catch (...) {}
    try {
        m.effective_power_mode = ReadEffectivePowerModeOnce(1000);
    } catch (...) {}
    return m;
}

} // namespace vegaflow::app
