// F6.4c unit tests: the unelevated GUI's preferences file (session/gui_prefs): round trip, strict reading (broken, unknown or
// repeated content gives factory values and never throws), atomic replacement. Called by tests/test_main.cpp.

#include <string>
#include <vector>

#include "session/gui_prefs.hpp"
#include "fake_file_system.hpp"
#include "../test_support.hpp"

namespace vftest {

void Test188() {
    using namespace vegaflow::session;
    const std::wstring path = L"C:\\Users\\u\\AppData\\Local\\VegaFlow\\gui_prefs";
    GuiPrefs keep;
    keep.close = CloseMode::Keep;
    GuiPrefs give;
    give.close = CloseMode::GiveBackAndShutdown;
    const GuiPrefs factory;

    // 1. Round trip of every value, through a fake disk.
    {
        bool ok = true;
        for (const GuiPrefs& p : {factory, keep, give}) {
            FakeFileSystem fs;
            ok = ok && SaveGuiPrefs(fs, path, p) && LoadGuiPrefs(fs, path) == p;
        }
        RecordResult(ok, "F6.4c prefs: save then load gives back the same choice");
    }
    // 2. The format is the documented one (versioned, one key per line).
    {
        RecordResult(SerializeGuiPrefs(keep) == "vegaflow-gui-prefs 1\nclose=keep\n" && SerializeGuiPrefs(give) == "vegaflow-gui-prefs 1\nclose=giveback\n" &&
                         SerializeGuiPrefs(factory) == "vegaflow-gui-prefs 1\n",
                     "F6.4c prefs: the file is 'vegaflow-gui-prefs 1' plus close=keep|giveback");
    }
    // 3. Strict reading: each broken file gives the factory values.
    {
        const std::vector<std::string> broken = {
            "",                                                    // empty
            "close=keep\n",                                        // no header
            "vegaflow-gui-prefs 2\nclose=keep\n",                  // another version
            "vegaflow-gui-prefs 1\nclose=keep\nextra=1\n",         // unknown key
            "vegaflow-gui-prefs 1\nclose=maybe\n",                 // unknown value
            "vegaflow-gui-prefs 1\nclose=keep\nclose=giveback\n",  // repeated key
            "vegaflow-gui-prefs 1\nclose\n",                       // no '='
            "vegaflow-gui-prefs 1\r\nclose=keep\r\n",              // CRLF is not our format
            std::string("vegaflow-gui-prefs 1\nclose=keep\n") + std::string(2000, '\n'), // oversized
            std::string("vegaflow-gui-prefs 1\nclo\0se=keep\n", 33),                 // embedded NUL
            "\xff\xfe\x00garbage",                                 // binary
        };
        bool all = true;
        for (const std::string& text : broken) all = all && ParseGuiPrefs(text) == factory;
        RecordResult(all, "F6.4c prefs: broken, unknown or repeated content gives the factory values");
        RecordResult(ParseGuiPrefs("vegaflow-gui-prefs 1\nclose=keep\n") == keep && ParseGuiPrefs("vegaflow-gui-prefs 1\nclose=giveback\n") == give &&
                         ParseGuiPrefs("vegaflow-gui-prefs 1\n") == factory,
                     "F6.4c prefs: a good file is read");
    }
    // 4. A missing or unreadable file is the factory values.
    {
        FakeFileSystem fs;
        const bool missing = LoadGuiPrefs(fs, path) == factory;
        fs.files[path] = SerializeGuiPrefs(keep);
        fs.unreadable.insert(path);
        RecordResult(missing && LoadGuiPrefs(fs, path) == factory, "F6.4c prefs: missing or unreadable file = factory values");
    }
    // 5. The write replaces the whole file in one step (never a plain Write) and reports a failure.
    {
        FakeFileSystem fs;
        const bool saved = SaveGuiPrefs(fs, path, give);
        const bool atomic = fs.replaces.size() == 1 && fs.replaces[0] == path && fs.writes.empty();
        fs.fail_replace = true;
        RecordResult(saved && atomic && !SaveGuiPrefs(fs, path, keep) && LoadGuiPrefs(fs, path) == give,
                     "F6.4c prefs: written with Replace; a failed write reports false and leaves the old choice");
    }
    // 6. An empty path (no LOCALAPPDATA) neither writes nor throws.
    {
        FakeFileSystem fs;
        RecordResult(!SaveGuiPrefs(fs, L"", keep) && fs.Changes() == 0 && LoadGuiPrefs(fs, L"") == factory, "F6.4c prefs: no path = nothing written, factory values");
    }
}

} // namespace vftest
