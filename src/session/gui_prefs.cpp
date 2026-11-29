#include "session/gui_prefs.hpp"

namespace vegaflow::session {

std::string SerializeGuiPrefs(const GuiPrefs& prefs) {
    std::string out = std::string(kGuiPrefsHeader) + "\n";
    if (prefs.close) out += *prefs.close == CloseMode::Keep ? "close=keep\n" : "close=giveback\n";
    return out;
}

GuiPrefs ParseGuiPrefs(const std::string& text) {
    const GuiPrefs factory;
    if (text.empty() || text.size() > kGuiPrefsMaxBytes || text.back() != '\n') return factory;
    size_t pos = 0;
    GuiPrefs out;
    bool first = true;
    bool seen_close = false;
    while (pos < text.size()) {
        const size_t end = text.find('\n', pos);
        const std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        if (first) {
            if (line != kGuiPrefsHeader) return factory;
            first = false;
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) return factory;
        const std::string key = line.substr(0, eq);
        const std::string value = line.substr(eq + 1);
        if (key != "close" || seen_close) return factory;
        seen_close = true;
        if (value == "keep") out.close = CloseMode::Keep;
        else if (value == "giveback") out.close = CloseMode::GiveBackAndShutdown;
        else return factory;
    }
    return first ? factory : out;
}

GuiPrefs LoadGuiPrefs(FileSystem& fs, const std::wstring& path) {
    if (path.empty()) return {};
    std::string text;
    if (!fs.Read(path, text)) return {};
    return ParseGuiPrefs(text);
}

bool SaveGuiPrefs(FileSystem& fs, const std::wstring& path, const GuiPrefs& prefs) {
    if (path.empty()) return false;
    return fs.Replace(path, SerializeGuiPrefs(prefs));
}

} // namespace vegaflow::session
