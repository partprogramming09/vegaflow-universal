// Unit tests for Phase 5: process classification TSV vectors, PID+creation_time safety, game switch restoration,
// EcoOnly vs Throttle differentiation, DoNotTouch/unthrottled isolation, and the GUI's game exclusion.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "detect/process_detector.hpp"
#include "model/game.hpp"
#include "optimize/cpu_orchestrator.hpp"
#include "ports/clock.hpp"
#include "ports/file_system.hpp"
#include "ports/process_control.hpp"
#include "session/config.hpp"
#include "session/game_session.hpp"
#include "session/games_screen.hpp"
#include "ports/text_convert.hpp"
#include "windows/change_journal.hpp"
#include "fake_change_journal.hpp"
#include "fake_file_system.hpp"

#include "../test_support.hpp"

#include <cstdint>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace vftest {

namespace {

std::vector<std::string> SplitCsv(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, sep)) {
        if (!item.empty()) out.push_back(item);
    }
    return out;
}

vegaflow::ProcessAction ParseActionName(const std::string& s) {
    if (s == "do_not_touch") return vegaflow::ProcessAction::DoNotTouch;
    if (s == "eco_only") return vegaflow::ProcessAction::EcoOnly;
    if (s == "throttle") return vegaflow::ProcessAction::Throttle;
    if (s == "boost_as_game") return vegaflow::ProcessAction::BoostAsGame;
    return vegaflow::ProcessAction::DoNotTouch;
}

uint8_t ParseClassName(const std::string& s) {
    if (s == "unknown") return VF_PROC_CLASS_UNKNOWN;
    if (s == "windows_system") return VF_PROC_CLASS_WINDOWS_SYSTEM;
    if (s == "recording_streaming") return VF_PROC_CLASS_RECORDING_STREAMING;
    if (s == "calls_voice") return VF_PROC_CLASS_CALLS_VOICE;
    if (s == "messaging") return VF_PROC_CLASS_MESSAGING;
    if (s == "browsers") return VF_PROC_CLASS_BROWSERS;
    if (s == "stores_launchers") return VF_PROC_CLASS_STORES_LAUNCHERS;
    if (s == "music") return VF_PROC_CLASS_MUSIC;
    if (s == "cloud_sync") return VF_PROC_CLASS_CLOUD_SYNC;
    if (s == "developer_ide") return VF_PROC_CLASS_DEVELOPER_IDE;
    if (s == "heavy_work") return VF_PROC_CLASS_HEAVY_WORK;
    if (s == "possible_game") return VF_PROC_CLASS_POSSIBLE_GAME;
    return 255;
}

std::wstring ExtractFileName(const std::wstring& path) {
    auto pos = path.find_last_of(L"\\/");
    return (pos != std::wstring::npos) ? path.substr(pos + 1) : path;
}

struct FakeProc {
    uint64_t creation_time = 0;
    bool alive = true;
    bool bg_refuse = false; // ApplyBackgroundPolicy answers modified=false (a protected service)
    bool eco_refuse = false; // EcoQoS and CPU sets are refused, memory and I/O priority are accepted
    bool restore_fails = false; // alive, but the restore calls are refused (access denied)
    uint32_t priority_class = NORMAL_PRIORITY_CLASS;
    bool ecoqos = false;
    bool mem_deprioritized = false;
    bool io_deprioritized = false;
    std::vector<uint32_t> cpu_sets;
    uint64_t cpu_100ns = 0;
    int boost_calls = 0;
    int restore_game_calls = 0;
    int bg_apply_calls = 0;
    int bg_restore_calls = 0;
    int eco_restore_only_calls = 0;
    int full_throttle_restore_calls = 0;
    int recycled_wrong_touch_calls = 0;
};

class FakeProcessControl final : public vegaflow::ProcessControl {
public:
    uint32_t self_pid = 9999;
    uint64_t tick_ms = 1000;
    std::map<uint32_t, FakeProc> procs;

    uint32_t CurrentPid() const override { return self_pid; }
    uint64_t TickCountMs() const override { return tick_ms; }

    uint64_t QueryCreationTime(uint32_t pid) const override {
        auto it = procs.find(pid);
        return (it != procs.end() && it->second.alive) ? it->second.creation_time : 0;
    }

    bool QueryCpuTime100ns(uint32_t pid, uint64_t expected_creation_time, uint64_t& out_total_100ns) const override {
        auto it = procs.find(pid);
        if (it == procs.end() || !it->second.alive) return false;
        if (expected_creation_time != 0 && it->second.creation_time != expected_creation_time) return false;
        out_total_100ns = it->second.cpu_100ns;
        return true;
    }

    bool VerifyProcessIdentity(uint32_t pid, uint64_t expected_creation_time) const override {
        auto it = procs.find(pid);
        if (it == procs.end() || !it->second.alive) return false;
        if (expected_creation_time != 0 && it->second.creation_time != expected_creation_time) return false;
        return true;
    }

    bool BoostGameProcess(
        uint32_t pid,
        uint64_t expected_creation_time,
        bool is_dx12_or_vulkan,
        const std::vector<uint32_t>& game_cpu_sets,
        vegaflow::GameBoostOutcome& out,
        uint32_t& out_orig_priority_class,
        bool dry_run,
        bool boost_priority) override {

        auto it = procs.find(pid);
        if (it == procs.end() || !it->second.alive) return false;
        if (expected_creation_time != 0 && it->second.creation_time != expected_creation_time) {
            it->second.recycled_wrong_touch_calls++;
            return false;
        }
        out.full_access = true;
        out_orig_priority_class = it->second.priority_class;
        if (!dry_run) {
            it->second.boost_calls++;
            if (boost_priority) {
                it->second.priority_class = is_dx12_or_vulkan ? ABOVE_NORMAL_PRIORITY_CLASS : HIGH_PRIORITY_CLASS;
            }
            it->second.cpu_sets = game_cpu_sets;
        }
        out.power_throttling_disabled = true;
        out.memory_priority_elevated = true;
        out.io_priority_elevated = true;
        out.cpu_sets_applied = !game_cpu_sets.empty();
        return true;
    }

    bool BoostPresenterThread(uint32_t, bool) override { return true; }

    bool RestoreGameProcess(
        uint32_t pid,
        uint64_t expected_creation_time,
        uint32_t orig_priority_class) override {

        auto it = procs.find(pid);
        if (it == procs.end() || !it->second.alive) return false;
        if (expected_creation_time != 0 && it->second.creation_time != expected_creation_time) {
            it->second.recycled_wrong_touch_calls++;
            return false;
        }
        if (it->second.restore_fails) return false;
        it->second.restore_game_calls++;
        it->second.priority_class = orig_priority_class;
        it->second.cpu_sets.clear();
        return true;
    }

    vegaflow::BackgroundApplyOutcome ApplyBackgroundPolicy(
        uint32_t pid,
        uint64_t expected_creation_time,
        vegaflow::ProcessAction action,
        const std::vector<uint32_t>& bg_cpu_sets,
        bool dry_run) override {

        vegaflow::BackgroundApplyOutcome out{};
        auto it = procs.find(pid);
        if (it == procs.end() || !it->second.alive) return out;
        if (expected_creation_time != 0 && it->second.creation_time != expected_creation_time) {
            it->second.recycled_wrong_touch_calls++;
            return out;
        }
        if (it->second.bg_refuse) return out;
        if (!dry_run) it->second.bg_apply_calls++;
        if (!it->second.eco_refuse) {
            out.modified = true;
            out.power_throttling_applied = true;
            if (!dry_run) it->second.ecoqos = true;
        }
        if (action == vegaflow::ProcessAction::Throttle) {
            out.modified = true;
            out.memory_deprioritized = true;
            out.io_deprioritized = true;
            out.cpu_sets_applied = !bg_cpu_sets.empty() && !it->second.eco_refuse;
            if (!dry_run) {
                it->second.mem_deprioritized = true;
                it->second.io_deprioritized = true;
                it->second.cpu_sets = bg_cpu_sets;
            }
        }
        return out;
    }

    bool UpdateBackgroundCpuSets(
        uint32_t pid,
        uint64_t expected_creation_time,
        const std::vector<uint32_t>& bg_cpu_sets) override {

        auto it = procs.find(pid);
        if (it == procs.end() || !it->second.alive) return false;
        if (expected_creation_time != 0 && it->second.creation_time != expected_creation_time) {
            it->second.recycled_wrong_touch_calls++;
            return false;
        }
        it->second.cpu_sets = bg_cpu_sets;
        return true;
    }

    bool RestoreBackgroundProcess(
        uint32_t pid,
        uint64_t expected_creation_time,
        vegaflow::ProcessAction applied_action) override {

        auto it = procs.find(pid);
        if (it == procs.end() || !it->second.alive) return false;
        if (expected_creation_time != 0 && it->second.creation_time != expected_creation_time) {
            it->second.recycled_wrong_touch_calls++;
            return false;
        }
        if (it->second.restore_fails) return false;
        it->second.bg_restore_calls++;
        it->second.ecoqos = false;
        if (applied_action == vegaflow::ProcessAction::EcoOnly) {
            it->second.eco_restore_only_calls++;
        } else if (applied_action == vegaflow::ProcessAction::Throttle) {
            it->second.full_throttle_restore_calls++;
            it->second.mem_deprioritized = false;
            it->second.io_deprioritized = false;
            it->second.cpu_sets.clear();
        }
        return true;
    }
};

class InMemoryFileSystem final : public vegaflow::FileSystem {
public:
    std::map<std::wstring, std::string> files;

    bool Read(const std::wstring& path, std::string& out_content) override {
        auto it = files.find(path);
        if (it == files.end()) return false;
        out_content = it->second;
        return true;
    }
    bool Write(const std::wstring& path, const std::string& content, bool) override {
        files[path] = content;
        return true;
    }
    bool Copy(const std::wstring& src, const std::wstring& dst, bool overwrite, bool) override {
        auto it = files.find(src);
        if (it == files.end()) return false;
        if (!overwrite && files.count(dst)) return false;
        files[dst] = it->second;
        return true;
    }
    bool Remove(const std::wstring& path, bool) override {
        return files.erase(path) > 0;
    }
    bool Replace(const std::wstring& path, const std::string& content) override {
        files[path] = content;
        return true;
    }
    bool Exists(const std::wstring& path) override {
        return files.find(path) != files.end();
    }
    bool CanModifyGameDir(const std::filesystem::path&) override { return true; }
    bool HasAntiCheatSignature(const std::wstring&) override { return false; }
    bool CanWrite(const std::wstring&) override { return true; }
    void AllowReading(const std::wstring&) override {}
};

} // namespace

void Test54() {
    // Shared process_class.tsv vectors evaluated through C++ -> Rust FFI.
    int checked = 0;
    std::string failures;

    ForEachTsvRow("tests/vectors/process_class.tsv", [&](const std::vector<std::string>& col, const std::string& line) {
        if (col.size() != 13) {
            failures += " [malformed: " + line + "]";
            return;
        }
        const std::string& id = col[0];
        const std::wstring full_path = vegaflow::app::Utf8ToWide(col[1]);
        const std::wstring exe_name = ExtractFileName(full_path);

        vegaflow::ProcessPolicyConfig policy{};
        if (col[2] != "default") {
            for (const auto& entry : SplitCsv(col[2], ',')) {
                auto eq = entry.find('=');
                if (eq == std::string::npos) continue;
                const std::string k = entry.substr(0, eq);
                const auto act = ParseActionName(entry.substr(eq + 1));
                if (k == "recording_streaming") policy.category_actions.recording_streaming = act;
                else if (k == "calls_voice") policy.category_actions.calls_voice = act;
                else if (k == "messaging") policy.category_actions.messaging = act;
                else if (k == "browsers") policy.category_actions.browsers = act;
                else if (k == "stores_launchers") policy.category_actions.stores_launchers = act;
                else if (k == "music") policy.category_actions.music = act;
                else if (k == "cloud_sync") policy.category_actions.cloud_sync = act;
            }
        }
        if (col[3] != "none") {
            for (const auto& entry : SplitCsv(col[3], ',')) {
                auto eq = entry.find('=');
                if (eq == std::string::npos) continue;
                policy.exceptions.push_back({
                    vegaflow::app::Utf8ToWide(entry.substr(0, eq)),
                    ParseActionName(entry.substr(eq + 1)),
                });
            }
        }
        if (col[4] != "none") {
            for (const auto& g : SplitCsv(col[4], ',')) {
                policy.custom_game_exes.push_back(vegaflow::app::Utf8ToWide(g));
            }
        }
        if (col[5] != "none") {
            for (const auto& g : SplitCsv(col[5], ',')) {
                policy.excluded_game_exes.push_back(vegaflow::app::Utf8ToWide(g));
            }
        }
        policy.heavy_work_as_game = (col[6] == "1");
        const bool is_fg_3d = (col[7] == "1");
        const bool has_ac = (col[8] == "1");

        const VfProcessDecision dec = vegaflow::ProcessDetector::ClassifyProcess(
            full_path, exe_name, policy, is_fg_3d, has_ac);

        const uint8_t exp_class = ParseClassName(col[9]);
        const uint8_t exp_action = static_cast<uint8_t>(ParseActionName(col[10]));
        const bool exp_ac = (col[11] == "1");
        const bool exp_pv = (col[12] == "1");

        if (dec.process_class != exp_class || dec.action != exp_action ||
            dec.protected_by_anticheat != exp_ac || dec.path_verified != exp_pv) {
            failures += " [" + id + ": got=(" + std::to_string(dec.process_class) + "," +
                        std::to_string(dec.action) + "," + std::to_string(dec.protected_by_anticheat) + "," +
                        std::to_string(dec.path_verified) + ")]";
        }
        ++checked;
    });

    RecordResult(checked >= 39 && failures.empty(),
                 "Test 54: Process classification matches shared vectors (OBS/Discord default, fake path, overrides)",
                 std::to_string(checked) + " vectors" + (failures.empty() ? ", 0 mismatches" : "; mismatches:" + failures));
}

void Test221() {
    // Measured on a real game: borderless 1920x1080 on a 1920x1080 monitor; a maximized app leaves the taskbar out.
    const RECT monitor{0, 0, 1920, 1080};
    struct Case { const char* name; RECT window; bool expected; };
    const Case cases[] = {
        {"borderless fills the monitor", {0, 0, 1920, 1080}, true},
        {"window larger than the monitor", {-8, -8, 1928, 1088}, true},
        {"maximized leaves the taskbar", {0, 0, 1920, 1040}, false},
        {"windowed 900p", {100, 100, 1700, 1000}, false},
        {"empty window", {0, 0, 0, 0}, false},
    };
    std::string failures;
    for (const auto& c : cases) {
        if (vegaflow::ProcessDetector::WindowCoversMonitor(c.window, monitor) != c.expected) {
            failures += std::string(" [") + c.name + "]";
        }
    }
    if (vegaflow::ProcessDetector::WindowCoversMonitor({0, 0, 1920, 1080}, {0, 0, 0, 0})) {
        failures += " [empty monitor]";
    }
    struct Decision { const char* name; bool denied; uint32_t fg_pid; uint32_t pid; RECT window; bool expected; };
    const Decision decisions[] = {
        {"denied, own fullscreen window", true, 42, 42, {0, 0, 1920, 1080}, true},
        {"not denied: unknown exe fullscreen stays out", false, 42, 42, {0, 0, 1920, 1080}, false},
        {"denied but another process in front", true, 7, 42, {0, 0, 1920, 1080}, false},
        {"denied, own window not fullscreen", true, 42, 42, {100, 100, 1700, 1000}, false},
    };
    for (const auto& d : decisions) {
        if (vegaflow::ProcessDetector::IsDeniedFullscreenForeground(d.denied, d.fg_pid, d.pid, d.window, monitor) != d.expected) {
            failures += std::string(" [") + d.name + "]";
        }
    }
    RecordResult(failures.empty(), "Test 221: A protected process counts as fullscreen only when denied, in front and covering its monitor",
                 failures.empty() ? "10 cases, 0 mismatches" : "mismatches:" + failures);
}

void Test55() {
    // 1. Game switch restoration, PID+creation_time safety, DoNotTouch never touched, EcoOnly vs Throttle.
    FakeProcessControl pc;
    pc.procs[100].creation_time = 1001; // Game A
    pc.procs[200].creation_time = 2002; // Game B
    pc.procs[301].creation_time = 3001; // OBS (DoNotTouch)
    pc.procs[302].creation_time = 3002; // Spotify (EcoOnly)
    pc.procs[303].creation_time = 3003; // Chrome (Throttle)
    pc.procs[304].creation_time = 3004; // Unrelated process (never passed)

    std::vector<vegaflow::BackgroundProcessTarget> targets = {
        {301, 3001, L"obs64.exe", L"C:\\Program Files\\obs-studio\\bin\\64bit\\obs64.exe", vegaflow::ProcessClass::RecordingStreaming, vegaflow::ProcessAction::DoNotTouch},
        {302, 3002, L"spotify.exe", L"C:\\Users\\alice\\AppData\\Roaming\\Spotify\\Spotify.exe", vegaflow::ProcessClass::Music, vegaflow::ProcessAction::EcoOnly},
        {303, 3003, L"chrome.exe", L"C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe", vegaflow::ProcessClass::Browsers, vegaflow::ProcessAction::Throttle},
    };

    vegaflow::CpuOrchestrator orch(pc);
    auto r1 = orch.ApplyOptimizations(100, 1001, 0, true, {0, 1}, {2, 3}, targets, false);
    const bool game_a_boosted = (pc.procs[100].boost_calls == 1 &&
                                 pc.procs[100].priority_class == ABOVE_NORMAL_PRIORITY_CLASS);
    const bool obs_untouched = (pc.procs[301].bg_apply_calls == 0 && !pc.procs[301].ecoqos);
    const bool spotify_eco_only = (pc.procs[302].bg_apply_calls == 1 && pc.procs[302].ecoqos &&
                                   !pc.procs[302].mem_deprioritized && !pc.procs[302].io_deprioritized);
    const bool chrome_throttled = (pc.procs[303].bg_apply_calls == 1 && pc.procs[303].ecoqos &&
                                   pc.procs[303].mem_deprioritized && pc.procs[303].io_deprioritized);
    (void)r1;

    // Switch directly to Game B -> Game A must be restored cleanly!
    orch.ApplyOptimizations(200, 2002, 0, false, {0, 1}, {2, 3}, targets, false);
    const bool game_a_restored_on_switch = (pc.procs[100].restore_game_calls == 1 &&
                                            pc.procs[100].priority_class == NORMAL_PRIORITY_CLASS);
    const bool game_b_boosted = (pc.procs[200].boost_calls == 1 &&
                                 pc.procs[200].priority_class == HIGH_PRIORITY_CLASS);

    // Simulate PID reuse: Chrome (pid=303) exited and Notepad inherited pid=303 with creation_time=9999!
    pc.procs[303].creation_time = 9999;
    pc.procs[303].ecoqos = false;
    pc.procs[303].mem_deprioritized = false;
    pc.procs[303].io_deprioritized = false;
    const int before_recycle_restore = pc.procs[303].bg_restore_calls;

    orch.RestoreAll(false);

    const bool recycled_pid_untouched = (pc.procs[303].bg_restore_calls == before_recycle_restore &&
                                         pc.procs[303].recycled_wrong_touch_calls == 0);
    const bool game_b_restored = (pc.procs[200].restore_game_calls == 1 &&
                                  pc.procs[200].priority_class == NORMAL_PRIORITY_CLASS);
    const bool obs_never_restored = (pc.procs[301].bg_restore_calls == 0);
    const bool unrelated_never_touched = (pc.procs[304].bg_apply_calls == 0 && pc.procs[304].bg_restore_calls == 0);
    const bool spotify_restored_eco_only = (pc.procs[302].eco_restore_only_calls == 1 &&
                                            pc.procs[302].full_throttle_restore_calls == 0 &&
                                            !pc.procs[302].ecoqos);

    // 2. "Me fue mal en este juego" the way the GUI does it (ExcludeGame, then Save) + ConfigStore persistence roundtrip.
    InMemoryFileSystem fs;
    const std::wstring cfg_path = L"C:\\mock\\config.json";
    vegaflow::app::ConfigStore store(fs, cfg_path, true);
    vegaflow::app::AppConfig cfg = store.Load();
    cfg.process_policy.heavy_work_as_game = true;
    cfg.process_policy.category_actions.browsers = vegaflow::ProcessAction::EcoOnly;
    cfg.process_policy.exceptions.push_back({L"telegram.exe", vegaflow::ProcessAction::DoNotTouch});

    std::string why;
    const bool excluded_ok = vegaflow::session::ExcludeGame(cfg, "badgame.exe", &why) && store.Save(cfg, false, &why);

    vegaflow::app::ConfigStore store2(fs, cfg_path, true);
    const vegaflow::app::AppConfig reloaded = store2.Load();
    const bool roundtrip_ok = reloaded.process_policy.heavy_work_as_game &&
                              reloaded.process_policy.category_actions.browsers == vegaflow::ProcessAction::EcoOnly &&
                              reloaded.process_policy.exceptions.size() == 1 &&
                              reloaded.process_policy.excluded_game_exes.size() == 1 &&
                              reloaded.process_policy.excluded_game_exes[0] == L"badgame.exe";

    const bool ok = game_a_boosted && obs_untouched && spotify_eco_only && chrome_throttled &&
                    game_a_restored_on_switch && game_b_boosted && recycled_pid_untouched &&
                    game_b_restored && obs_never_restored && unrelated_never_touched &&
                    spotify_restored_eco_only && excluded_ok && roundtrip_ok;

    std::string details =
        "Switch=" + std::string(game_a_restored_on_switch ? "OK" : "FAIL") +
        ", RecycledPidSafe=" + std::string(recycled_pid_untouched ? "OK" : "FAIL") +
        ", EcoOnly=" + std::string((spotify_eco_only && spotify_restored_eco_only) ? "OK" : "FAIL") +
        ", DoNotTouch=" + std::string((obs_untouched && obs_never_restored && unrelated_never_touched) ? "OK" : "FAIL") +
        ", ExcludeAndReload=" + std::string((excluded_ok && roundtrip_ok) ? "OK" : "FAIL");
    RecordResult(ok, "Test 55: CpuOrchestrator PID+FILETIME safety, game switch restore, and the GUI's game exclusion", details);
}

void Test113() {
    // A background process that refuses the policy is journaled once per (pid, creation_time), not once per cycle.
    FakeFileSystem fs;
    FakeWallClock clock;
    vegaflow::FileChangeJournal journal(fs, clock, L"C:\\VegaFlow\\config\\change_journal.vfj");
    journal.Load();
    journal.BeginSession();
    vegaflow::ChangeJournal* previous = vegaflow::GetActiveChangeJournal();
    vegaflow::SetActiveChangeJournal(&journal);

    FakeProcessControl pc;
    pc.procs[100].creation_time = 1001; // game
    pc.procs[400].creation_time = 4001; // protected service
    pc.procs[400].bg_refuse = true;
    const std::vector<vegaflow::BackgroundProcessTarget> targets = {
        {400, 4001, L"eabackgroundservice.exe", L"C:\\Program Files\\EA\\svc.exe", vegaflow::ProcessClass::Unknown, vegaflow::ProcessAction::Throttle},
    };
    const auto bg_entries = [&] {
        size_t n = 0;
        for (const auto& e : journal.Entries()) if (e.target == "PID:400") ++n;
        return n;
    };

    vegaflow::CpuOrchestrator orch(pc);
    for (int i = 0; i < 5; ++i) orch.ApplyOptimizations(100, 1001, 0, false, {0, 1}, {2, 3}, targets, false);
    const size_t same_process = bg_entries();

    // The same pid is recycled by a new process (other creation_time): it is tried again.
    pc.procs[400].creation_time = 4002;
    const std::vector<vegaflow::BackgroundProcessTarget> targets2 = {
        {400, 4002, L"eabackgroundservice.exe", L"C:\\Program Files\\EA\\svc.exe", vegaflow::ProcessClass::Unknown, vegaflow::ProcessAction::Throttle},
    };
    for (int i = 0; i < 5; ++i) orch.ApplyOptimizations(100, 1001, 0, false, {0, 1}, {2, 3}, targets2, false);
    const size_t after_recycle = bg_entries();

    vegaflow::SetActiveChangeJournal(previous);
    const bool ok = same_process <= 1 && after_recycle == 2;
    RecordResult(ok, "Test 113: a background process that refuses the policy is journaled once per (pid, creation_time)",
                 "EntriesSameProcess=" + std::to_string(same_process) + " (want 1), AfterRecycle=" +
                     std::to_string(after_recycle) + " (want 2)");
}

void Test125() {
    // F1.4: a process that exited has nothing left to give back (entry closed); one that is alive and refuses the restore stays pending.
    using vegaflow::JournalEntryStatus;
    FakeFileSystem fs;
    FakeWallClock clock;
    vegaflow::FileChangeJournal journal(fs, clock, L"C:\\VegaFlow\\config\\change_journal.vfj");
    journal.Load();
    journal.BeginSession();
    vegaflow::ChangeJournal* previous = vegaflow::GetActiveChangeJournal();
    vegaflow::SetActiveChangeJournal(&journal);

    auto status_of = [&](const std::string& target) {
        JournalEntryStatus s = JournalEntryStatus::Reverted;
        bool found = false;
        for (const auto& e : journal.Entries()) {
            if (e.target == target) { s = e.status; found = true; }
        }
        return found ? s : JournalEntryStatus::Reverted;
    };
    auto run = [&](bool game_alive, bool game_refuses, bool bg_alive, bool bg_refuses) {
        FakeProcessControl pc;
        pc.procs[100].creation_time = 1001;
        pc.procs[300].creation_time = 3001;
        const std::vector<vegaflow::BackgroundProcessTarget> targets = {
            {300, 3001, L"spotify.exe", L"C:\\Spotify\\Spotify.exe", vegaflow::ProcessClass::Music, vegaflow::ProcessAction::EcoOnly},
        };
        vegaflow::CpuOrchestrator orch(pc);
        orch.ApplyOptimizations(100, 1001, 0, true, {0, 1}, {2, 3}, targets, false);
        pc.procs[100].alive = game_alive;
        pc.procs[100].restore_fails = game_refuses;
        pc.procs[300].alive = bg_alive;
        pc.procs[300].restore_fails = bg_refuses;
        orch.RestoreAll(false);
        return std::make_pair(status_of("PID:100"), status_of("PID:300"));
    };
    const auto both_ok = run(true, false, true, false);
    const auto refused = run(true, true, true, true);
    const auto exited = run(false, false, false, false);
    vegaflow::SetActiveChangeJournal(previous);

    const bool restored_closes = both_ok.first == JournalEntryStatus::Reverted && both_ok.second == JournalEntryStatus::Reverted;
    const bool refusal_stays = refused.first != JournalEntryStatus::Reverted && refused.second != JournalEntryStatus::Reverted;
    const bool exit_closes = exited.first == JournalEntryStatus::Reverted && exited.second == JournalEntryStatus::Reverted;
    RecordResult(restored_closes && refusal_stays && exit_closes,
                 "Test 125: a refused process restore stays pending in the journal, an exited process is closed (F1.4)",
                 std::string("RestoredCloses=") + (restored_closes ? "1" : "0") + ", RefusalStaysPending=" + (refusal_stays ? "1" : "0") +
                     ", ExitedCloses=" + (exit_closes ? "1" : "0"));
}

void Test208() {
    // A background process whose EcoQoS was refused (only memory and I/O applied) is not counted as saving, in any cycle.
    FakeProcessControl pc;
    pc.procs[100].creation_time = 1001; // game
    pc.procs[300].creation_time = 3001; // accepts everything
    pc.procs[500].creation_time = 5001; // refuses EcoQoS and CPU sets
    pc.procs[500].eco_refuse = true;
    const std::vector<vegaflow::BackgroundProcessTarget> targets = {
        {300, 3001, L"discord.exe", L"C:\\Discord\\Discord.exe", vegaflow::ProcessClass::Unknown, vegaflow::ProcessAction::Throttle},
        {500, 5001, L"updater.exe", L"C:\\Updater\\updater.exe", vegaflow::ProcessClass::Unknown, vegaflow::ProcessAction::Throttle},
    };
    vegaflow::CpuOrchestrator orch(pc);
    const auto first = orch.ApplyOptimizations(100, 1001, 0, false, {0, 1}, {2, 3}, targets, false);
    const auto second = orch.ApplyOptimizations(100, 1001, 0, false, {0, 1}, {2, 3}, targets, false);
    const uint32_t gui_count = orch.GetThrottledBackgroundCount();
    orch.RestoreAll(false);
    const bool ok = first.background_processes_throttled == 1 && second.background_processes_throttled == 1 && gui_count == 1;
    RecordResult(ok, "Test 208: a background process whose EcoQoS was refused is not counted as saving",
                 "Throttled=" + std::to_string(first.background_processes_throttled) + "/" + std::to_string(second.background_processes_throttled) +
                     ", GuiCount=" + std::to_string(gui_count) + " (want 1 everywhere)");
}

} // namespace vftest
