#pragma once
// F6.4c: the unelevated GUI's own preferences, in %LOCALAPPDATA%\VegaFlow\gui_prefs (config\ is for administrators only).
// Format, versioned and minimal (UTF-8, "\n" line ends):
//     vegaflow-gui-prefs 1
//     close=keep            (or close=giveback; the line is absent while the window should still ask)
// Reading is strict: a missing, empty, oversized or broken file, another version, an unknown key, a repeated key or an
// unknown value gives the factory values (ask on close). It never throws and never half-applies a file.
// Writing replaces the whole file in one step (FileSystem::Replace: temporary file, then rename).

#include <optional>
#include <string>

#include "ports/file_system.hpp"

namespace vegaflow::session {

// What closing the window does with a connected daemon.
enum class CloseMode { Keep, GiveBackAndShutdown };

struct GuiPrefs {
    std::optional<CloseMode> close; // nullopt = ask every time (factory)
    bool operator==(const GuiPrefs&) const = default;
};

inline constexpr const char* kGuiPrefsHeader = "vegaflow-gui-prefs 1";
inline constexpr size_t kGuiPrefsMaxBytes = 1024;

std::string SerializeGuiPrefs(const GuiPrefs& prefs);
GuiPrefs ParseGuiPrefs(const std::string& text);
GuiPrefs LoadGuiPrefs(FileSystem& fs, const std::wstring& path);
bool SaveGuiPrefs(FileSystem& fs, const std::wstring& path, const GuiPrefs& prefs);

} // namespace vegaflow::session
