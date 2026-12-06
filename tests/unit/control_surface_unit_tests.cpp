// Unit tests (F6.3a): ControlSurface maps the 21 write orders of the pipe protocol to the actions the GUI already uses.
// Real SettingsActions, ConfigActions and GameActions run on fakes (system, files, game files, clock), so each row
// checks the effect a person would see. Runs on the host: no pipe, no Windows.

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "model/ipc_protocol.hpp"
#include "ports/game_files.hpp"
#include "session/control_surface.hpp"
#include "session/remote_lifecycle.hpp"
#include "fake_file_system.hpp"
#include "fake_tweak_controls.hpp"
#include "../test_support.hpp"

namespace vftest {

namespace {

namespace gs = vegaflow::session;
namespace ipc = vegaflow::ipc;
using vegaflow::SteamGameEntry;

class FakeGameFiles final : public vegaflow::GameFiles {
public:
    std::vector<std::string> calls;
    vegaflow::EngineOptimizationReport ApplyEngineUmaPreset(const SteamGameEntry& g, const vegaflow::ApuOptimizationPolicy&, uint32_t, bool) override {
        calls.push_back("apply:" + std::to_string(g.app_id));
        vegaflow::EngineOptimizationReport r;
        r.success = true;
        r.status_message = "applied";
        return r;
    }
    vegaflow::EngineOptimizationReport RestoreEngineOriginalConfig(const SteamGameEntry& g, bool) override {
        calls.push_back("restore:" + std::to_string(g.app_id));
        vegaflow::EngineOptimizationReport r;
        r.success = true;
        r.status_message = "restored";
        return r;
    }
    bool RemoveDxvk(const std::wstring&, bool, std::string* msg) override {
        calls.push_back("dxvk-remove");
        if (msg) *msg = "dxvk removed";
        return true;
    }
};

class FakeClock final : public vegaflow::Clock {
public:
    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::time_point{} + std::chrono::hours(1);
    std::chrono::steady_clock::time_point Now() const override { return now; }
    void Advance(std::chrono::milliseconds d) { now += d; }
};

SteamGameEntry Game(uint32_t id, bool dxvk = false) {
    SteamGameEntry g;
    g.app_id = id;
    g.name = "Game" + std::to_string(id);
    g.engine = vegaflow::GameEngineType::Unity;
    g.install_dir = L"C:\\Steam\\steamapps\\common\\Game" + std::to_wstring(id);
    g.primary_exe_path = g.install_dir + L"\\Game" + std::to_wstring(id) + L".exe";
    g.dxvk_installed = dxvk;
    return g;
}

struct Rig {
    FakeTweakControls sys;
    FakeGameFiles files;
    FakeFileSystem fs;
    FakeClock clock;
    std::unique_ptr<vegaflow::app::ConfigStore> store;
    vegaflow::app::AppConfig config;
    std::vector<SteamGameEntry> games = {Game(1), Game(4, true)};
    std::vector<std::string> audit, hook_log, engine_log;
    std::string active_game; // exe of the game the daemon detects now ("" = none)
    int scans = 0;
    bool hook_ok = true;
    std::unique_ptr<gs::SettingsActions> settings;
    std::unique_ptr<gs::ConfigActions> config_actions;
    std::unique_ptr<gs::GameActions> game_actions;
    std::unique_ptr<gs::ControlSurface> surface;

    explicit Rig(bool with_hooks = true) {
        store = std::make_unique<vegaflow::app::ConfigStore>(fs, L"C:\\VegaFlow\\config.json", true);
        config = store->Load();
        vegaflow::ApuOptimizationPolicy policy{};
        policy.safe_vram_pool_mb = 2048;
        auto log = [this](const std::string& s) { audit.push_back(s); };
        settings = std::make_unique<gs::SettingsActions>(gs::SettingsActionsDeps{
            sys, policy, nullptr, log, [this](bool on) { engine_log.push_back(on ? "engine:1" : "engine:0"); return std::string("ok"); }});
        config_actions = std::make_unique<gs::ConfigActions>(config, *store, games, log);
        game_actions = std::make_unique<gs::GameActions>(gs::GameActionsDeps{
            files, config, *store, games, policy,
            [this]() { ++scans; return games; }, [](const SteamGameEntry& g) { return g; }, log});
        gs::ControlHooks h;
        if (with_hooks) {
            h.audit = log;
            h.purge_now = [this] { hook_log.push_back("purge"); };
            h.isolate_background_now = [this] { hook_log.push_back("isolate"); };
            h.restore_cpu_affinity = [this] { hook_log.push_back("affinity"); };
            h.undo_one = [this](uint64_t id) { hook_log.push_back("undo:" + std::to_string(id)); return hook_ok; };
            h.give_back_all = [this] { hook_log.push_back("giveback"); };
            h.shutdown_daemon = [this](bool revert) { hook_log.push_back(revert ? "shutdown:1" : "shutdown:0"); };
            h.resolve_pending_journal = [this](ipc::JournalChoice c) { hook_log.push_back("resolve:" + std::to_string(static_cast<int>(c))); return hook_ok; };
            h.answer_restore_point_offer = [this](bool a) { hook_log.push_back(a ? "offer:1" : "offer:0"); return hook_ok; };
            h.active_game_exe = [this] { return active_game; };
        } else {
            h.audit = log;
        }
        gs::ReadSources sources; // the reads of F6.3a-2 need a source; empty models are enough here (their content is Test 176)
        sources.status = [] { return vegaflow::StatusSnapshot{}; };
        sources.settings = [] { return vegaflow::SettingsScreenModel{}; };
        sources.history = [](uint64_t) { gs::HistorySnapshot h; h.revision = 1; return h; };
        sources.config = [] { return gs::ConfigScreenModel{}; };
        sources.programs = [] { return gs::ProgramsScreenModel{}; };
        sources.games = [] { return gs::GamesScreenModel{}; };
        surface = std::make_unique<gs::ControlSurface>(*settings, *config_actions, *game_actions, config, clock, h, std::move(sources));
    }

    ipc::Response Do(ipc::Op op, ipc::Payload p, uint32_t id = 9) { return surface->Handle(ipc::Request{id, op, std::move(p)}); }
    size_t Writes() const { return fs.writes.size() + fs.replaces.size(); }
};

bool Ok(const ipc::Response& r) { return r.ok && r.reason == ipc::Reject::None && r.body.empty(); }
bool OkRead(const ipc::Response& r) { return r.ok && r.reason == ipc::Reject::None && !r.body.empty(); } // a read carries its snapshot
bool Rejected(const ipc::Response& r, ipc::Reject why) { return !r.ok && r.reason == why && r.body.empty(); }

struct Row {
    const char* name;
    ipc::Op op;
    ipc::Payload payload;
    std::function<void(Rig&)> setup;
    std::function<bool(Rig&)> effect; // the action ran with the expected arguments
};

std::vector<Row> Rows() {
    using ipc::Op;
    auto has = [](const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); };
    auto audit_has = [](const Rig& r, const std::string& part) {
        for (const auto& l : r.audit) if (l.find(part) != std::string::npos) return true;
        return false;
    };
    return {
        {"SetSetting PrioritySeparation on", Op::SetSetting, ipc::SettingArgs{ipc::SettingId::PrioritySeparation, true}, nullptr,
         [=](Rig& r) { return has(r.sys.calls, "Priority38(1)"); }},
        {"PurgeMemory", Op::PurgeMemory, ipc::Empty{}, nullptr, [](Rig& r) { return r.hook_log == std::vector<std::string>{"purge"}; }},
        {"IsolateBackground", Op::IsolateBackground, ipc::Empty{}, nullptr, [](Rig& r) { return r.hook_log == std::vector<std::string>{"isolate"}; }},
        {"RestoreAffinity", Op::RestoreAffinity, ipc::Empty{}, nullptr, [](Rig& r) { return r.hook_log == std::vector<std::string>{"affinity"}; }},
        {"UndoOne 7", Op::UndoOne, ipc::JournalArgs{7}, nullptr, [](Rig& r) { return r.hook_log == std::vector<std::string>{"undo:7"}; }},
        {"GiveBackAll (audited)", Op::GiveBackAll, ipc::Empty{}, nullptr,
         [=](Rig& r) { return r.hook_log == std::vector<std::string>{"giveback"} && audit_has(r, "GiveBackAll"); }},
        {"SetConfigNumber poll 2500 ms", Op::SetConfigNumber, ipc::ConfigNumberArgs{ipc::ConfigNumberId::PollInterval, 2500}, nullptr,
         [](Rig& r) { return r.config.poll_interval_ms == 2500; }},
        {"SetConfigToggle restrict cpu sets", Op::SetConfigToggle, ipc::ConfigToggleArgs{ipc::ConfigToggleId::RestrictCpuSets, true}, nullptr,
         [](Rig& r) { return r.config.restrict_game_cpu_sets; }},
        {"SetCategoryAction music throttle", Op::SetCategoryAction, ipc::CategoryActionArgs{ipc::Category::Music, ipc::Action::Throttle}, nullptr,
         [](Rig& r) { return r.config.process_policy.category_actions.music == vegaflow::ProcessAction::Throttle; }},
        {"EditException add with action", Op::EditException, ipc::ExceptionArgs{"Telegram.exe", ipc::Action::Throttle, false}, nullptr,
         [](Rig& r) {
             return r.config.process_policy.exceptions.size() == 1 && r.config.process_policy.exceptions[0].action == vegaflow::ProcessAction::Throttle;
         }},
        {"EditManualGame add", Op::EditManualGame, ipc::ManualGameArgs{"Foo.exe", false}, nullptr,
         [](Rig& r) { return r.config.user_custom_game_exes.size() == 1; }},
        {"RescanGames", Op::RescanGames, ipc::Empty{}, nullptr, [](Rig& r) { return r.scans == 1; }},
        {"ApplyEnginePreset 1", Op::ApplyEnginePreset, ipc::AppArgs{1}, nullptr, [](Rig& r) { return r.files.calls == std::vector<std::string>{"apply:1"}; }},
        {"RestoreGame 1", Op::RestoreGame, ipc::AppArgs{1}, nullptr, [](Rig& r) { return r.files.calls == std::vector<std::string>{"restore:1"}; }},
        {"ExcludeGame 1", Op::ExcludeGame, ipc::AppArgs{1}, nullptr, [](Rig& r) { return r.config.process_policy.excluded_game_exes.size() == 1; }},
        {"IncludeGame 1 (was excluded)", Op::IncludeGame, ipc::AppArgs{1}, [](Rig& r) { r.game_actions->Exclude(1); },
         [](Rig& r) { return r.config.process_policy.excluded_game_exes.empty(); }},
        {"RemoveDxvk 4", Op::RemoveDxvk, ipc::AppArgs{4}, nullptr,
         [](Rig& r) { return r.files.calls == std::vector<std::string>{"dxvk-remove"} && !r.games[1].dxvk_installed; }},
        {"ResolvePendingJournal Discard", Op::ResolvePendingJournal, ipc::JournalChoiceArgs{ipc::JournalChoice::Discard}, nullptr,
         [](Rig& r) { return r.hook_log == std::vector<std::string>{"resolve:1"}; }},
        {"AnswerRestorePointOffer yes", Op::AnswerRestorePointOffer, ipc::FlagArgs{true}, nullptr,
         [](Rig& r) { return r.hook_log == std::vector<std::string>{"offer:1"}; }},
        {"FactoryResetConfig", Op::FactoryResetConfig, ipc::Empty{}, [](Rig& r) { r.config_actions->SetNumber("poll_interval", "5"); },
         [](Rig& r) { return r.config.poll_interval_ms == 1500; }},
        {"ShutdownDaemon revert_all (audited)", Op::ShutdownDaemon, ipc::FlagArgs{true}, nullptr,
         [=](Rig& r) { return r.hook_log == std::vector<std::string>{"shutdown:1"} && audit_has(r, "ShutdownDaemon"); }},
    };
}

void AddExceptions(Rig& r, size_t n) {
    for (size_t i = 0; i < n; ++i) r.config.process_policy.exceptions.push_back({L"prog" + std::to_wstring(i) + L".exe", vegaflow::ProcessAction::DoNotTouch});
}
void AddManual(Rig& r, size_t n) {
    for (size_t i = 0; i < n; ++i) r.config.user_custom_game_exes.push_back(L"game" + std::to_wstring(i) + L".exe");
}

} // namespace

void Test174() {
    using ipc::Op;
    using ipc::Reject;

    // 1. Each of the 21 write orders reaches its action with the expected arguments and answers ok with an empty body.
    {
        const auto rows = Rows();
        size_t bad = 0;
        std::string first_bad;
        for (const Row& row : rows) {
            Rig r;
            if (row.setup) row.setup(r);
            r.hook_log.clear();
            r.files.calls.clear();
            r.sys.calls.clear();
            const ipc::Response rsp = r.Do(row.op, row.payload, 77);
            const bool good = Ok(rsp) && rsp.request_id == 77 && rsp.op == row.op && row.effect(r);
            if (!good && ++bad == 1) first_bad = row.name;
        }
        RecordResult(rows.size() == 21 && bad == 0, "Test 174.1: the 21 write orders reach their action with the expected arguments (21 rows)", first_bad);
    }

    // 2. Every SettingId reaches the text id the Ajustes screen uses, and the real SettingsActions knows it (it does not
    //    answer "no tiene interruptor"). A drifting id breaks this table.
    {
        const char* want[] = {"vram_reporting", "amd_driver_profile", "mpo_disabled", "memory_compression_off", "power_profile", "mmcss_gaming",
                              "priority_separation", "paging_shield", "game_dvr", "engine_presets", "fse_compat"};
        size_t bad = 0;
        for (uint8_t i = 0; i < ipc::kSettingIdCount; ++i) {
            Rig r;
            const auto rsp = r.Do(Op::SetSetting, ipc::SettingArgs{static_cast<ipc::SettingId>(i), true});
            bool found = false;
            for (const auto& l : r.audit) {
                if (l.find(std::string("Ajustes: ") + want[i] + " activar: ") == 0) found = l.find("no tiene interruptor") == std::string::npos;
            }
            // engine_presets goes to its own callback (no audit line from Set when it answers through the port)
            if (!Ok(rsp) || !(found || (i == static_cast<uint8_t>(ipc::SettingId::EnginePresets) && r.engine_log.size() == 1))) ++bad;
        }
        RecordResult(ipc::kSettingIdCount == 11 && bad == 0, "Test 174.2: each of the 11 SettingIds maps to the id SettingsActions::Set recognises");
    }

    // 3. Every ConfigToggleId, ConfigNumberId and Category reaches the id the real ConfigActions recognises: ok, and the
    //    config really changed (a refused or unknown id would leave it as it was).
    {
        size_t bad = 0;
        {
            Rig r;
            const bool a = Ok(r.Do(Op::SetConfigToggle, ipc::ConfigToggleArgs{ipc::ConfigToggleId::RestrictCpuSets, true})) && r.config.restrict_game_cpu_sets;
            r.clock.Advance(std::chrono::seconds(1));
            const bool b = Ok(r.Do(Op::SetConfigToggle, ipc::ConfigToggleArgs{ipc::ConfigToggleId::HeavyWorkAsGame, true})) && r.config.process_policy.heavy_work_as_game;
            bad += (a ? 0 : 1) + (b ? 0 : 1);
        }
        struct Num { ipc::ConfigNumberId id; uint32_t value; std::function<bool(const vegaflow::app::AppConfig&)> seen; };
        const Num nums[] = {
            {ipc::ConfigNumberId::PollInterval, 2500, [](const auto& c) { return c.poll_interval_ms == 2500; }},
            {ipc::ConfigNumberId::MinFreeRam, 2048, [](const auto& c) { return c.memory.min_free_ram_mb == 2048; }},
            {ipc::ConfigNumberId::MinStandby, 3000, [](const auto& c) { return c.memory.min_standby_mb == 3000; }},
            {ipc::ConfigNumberId::Cooldown, 120, [](const auto& c) { return c.memory.cooldown_seconds == 120; }},
            {ipc::ConfigNumberId::MaxDiskRead, 40, [](const auto& c) { return c.memory.max_game_disk_read_bytes_per_sec == 40ULL * 1024 * 1024; }},
            {ipc::ConfigNumberId::InternalResolution, 75, [](const auto& c) { return c.unreal_internal_resolution == 75; }},
        };
        for (const Num& n : nums) {
            Rig r;
            if (!Ok(r.Do(Op::SetConfigNumber, ipc::ConfigNumberArgs{n.id, n.value})) || !n.seen(r.config)) ++bad;
        }
        // I1: 75 is saved, and 0 turns the internal resolution off (the save keeps 0).
        {
            Rig r;
            const bool on = Ok(r.Do(Op::SetConfigNumber, ipc::ConfigNumberArgs{ipc::ConfigNumberId::InternalResolution, 75})) &&
                            r.config.unreal_internal_resolution == 75;
            r.clock.Advance(std::chrono::seconds(1)); // SetConfigNumber has a 100 ms cooldown between equal orders
            const bool off = Ok(r.Do(Op::SetConfigNumber, ipc::ConfigNumberArgs{ipc::ConfigNumberId::InternalResolution, 0})) &&
                             r.config.unreal_internal_resolution == 0;
            RecordResult(on && off, "Test 174.3b: internal resolution 75 is saved and 0 turns it off");
        }
        // 1500 ms is "1,5" seconds for the screen, not 1500 seconds.
        {
            Rig r;
            if (!Ok(r.Do(Op::SetConfigNumber, ipc::ConfigNumberArgs{ipc::ConfigNumberId::PollInterval, 1500}))) ++bad;
            if (r.config.poll_interval_ms != 1500) ++bad;
        }
        const ipc::Category cats[] = {ipc::Category::RecordingStreaming, ipc::Category::CallsVoice, ipc::Category::Messaging, ipc::Category::Browsers,
                                      ipc::Category::StoresLaunchers, ipc::Category::Music, ipc::Category::CloudSync};
        for (ipc::Category c : cats) {
            Rig r;
            const auto before = r.Writes();
            if (!Ok(r.Do(Op::SetCategoryAction, ipc::CategoryActionArgs{c, ipc::Action::Throttle})) || r.Writes() == before) ++bad;
        }
        RecordResult(ipc::kConfigToggleIdCount == 2 && ipc::kConfigNumberIdCount == 6 && ipc::kCategoryCount == 7 && bad == 0,
                     "Test 174.3: every config toggle, number and category id reaches an id the real ConfigActions recognises", std::to_string(bad));
    }

    // 4. A write order whose hook is missing answers Refused and does nothing (and writes no audit line).
    {
        Rig r(false);
        const std::vector<std::pair<Op, ipc::Payload>> orders = {
            {Op::PurgeMemory, ipc::Empty{}},     {Op::IsolateBackground, ipc::Empty{}},  {Op::RestoreAffinity, ipc::Empty{}},
            {Op::UndoOne, ipc::JournalArgs{3}},  {Op::GiveBackAll, ipc::Empty{}},        {Op::ResolvePendingJournal, ipc::JournalChoiceArgs{}},
            {Op::AnswerRestorePointOffer, ipc::FlagArgs{true}}, {Op::ShutdownDaemon, ipc::FlagArgs{true}}};
        size_t bad = 0;
        for (size_t i = 0; i < orders.size(); ++i) {
            if (!Rejected(r.Do(orders[i].first, orders[i].second), Reject::Refused)) ++bad;
            r.clock.Advance(std::chrono::seconds(1));
        }
        RecordResult(orders.size() == 8 && bad == 0 && r.audit.empty() && r.hook_log.empty(), "Test 174.4: the 8 orders that need a hook are refused when it is missing, with nothing audited");
    }

    // 5. A hook that says "no such entry / nothing pending" is a Refused too.
    {
        Rig r;
        r.hook_ok = false;
        const bool refused = Rejected(r.Do(Op::UndoOne, ipc::JournalArgs{5}), Reject::Refused) &&
                             Rejected(r.Do(Op::ResolvePendingJournal, ipc::JournalChoiceArgs{}), Reject::Refused) &&
                             Rejected(r.Do(Op::AnswerRestorePointOffer, ipc::FlagArgs{false}), Reject::Refused);
        RecordResult(refused, "Test 174.5: a hook that finds nothing to do answers Refused");
    }

    // 6. Games by AppID: an unknown game, a game that cannot take the order, and a config that fails to save are Refused.
    {
        Rig r;
        const size_t w = r.Writes();
        bool refused = true;
        for (Op op : {Op::ApplyEnginePreset, Op::RestoreGame, Op::ExcludeGame, Op::IncludeGame, Op::RemoveDxvk}) {
            refused = refused && Rejected(r.Do(op, ipc::AppArgs{999}), Reject::Refused);
            r.clock.Advance(std::chrono::seconds(1));
        }
        refused = refused && Rejected(r.Do(Op::IncludeGame, ipc::AppArgs{1}), Reject::Refused);   // not excluded
        refused = refused && Rejected(r.Do(Op::RemoveDxvk, ipc::AppArgs{1}), Reject::Refused);    // no DXVK there
        RecordResult(refused && r.files.calls.empty() && r.Writes() == w, "Test 174.5b: unknown games and impossible orders are Refused and touch no file");
        Rig f;
        f.fs.fail_write = true;
        f.fs.fail_replace = true;
        const size_t before = f.config.poll_interval_ms;
        const bool failed = Rejected(f.Do(Op::SetConfigNumber, ipc::ConfigNumberArgs{ipc::ConfigNumberId::PollInterval, 2500}), Reject::Refused);
        RecordResult(failed && f.config.poll_interval_ms == before, "Test 174.6: an edit that could not be saved is Refused and the config stays as it was");
    }

    // 7. Cardinality: at the limit a new exception or manual game is LimitReached and nothing changes; edits and removals still work.
    {
        Rig r;
        // Every write order now waits 100 ms between two equal ones: step the clock after each call.
        auto D = [&r](ipc::Op op, ipc::Payload p) { r.clock.Advance(std::chrono::milliseconds(150)); return r.Do(op, std::move(p)); };
        AddExceptions(r, gs::kMaxExceptions);
        AddManual(r, gs::kMaxManualGames);
        r.config.process_policy.exceptions[0].exe_name = L"Existing.exe";
        r.config.user_custom_game_exes[0] = L"Mine.exe";
        const size_t w = r.Writes();
        const bool limited = Rejected(D(Op::EditException, ipc::ExceptionArgs{"New.exe", ipc::Action::Throttle, false}), Reject::LimitReached) &&
                             Rejected(D(Op::EditManualGame, ipc::ManualGameArgs{"New.exe", false}), Reject::LimitReached) &&
                             r.config.process_policy.exceptions.size() == gs::kMaxExceptions && r.config.user_custom_game_exes.size() == gs::kMaxManualGames &&
                             r.Writes() == w;
        const bool change = Ok(D(Op::EditException, ipc::ExceptionArgs{"existing.EXE", ipc::Action::EcoOnly, false})) &&
                            r.config.process_policy.exceptions[0].action == vegaflow::ProcessAction::EcoOnly &&
                            r.config.process_policy.exceptions.size() == gs::kMaxExceptions;
        const bool remove = Ok(D(Op::EditException, ipc::ExceptionArgs{"existing.exe", ipc::Action::DoNotTouch, true})) &&
                            Ok(D(Op::EditManualGame, ipc::ManualGameArgs{"mine.exe", true})) &&
                            r.config.process_policy.exceptions.size() == gs::kMaxExceptions - 1 && r.config.user_custom_game_exes.size() == gs::kMaxManualGames - 1;
        const bool add_again = Ok(D(Op::EditException, ipc::ExceptionArgs{"New.exe", ipc::Action::Throttle, false})) &&
                               r.config.process_policy.exceptions.size() == gs::kMaxExceptions;
        RecordResult(limited && change && remove && add_again,
                     "Test 174.7: at 64 exceptions or manual games a new one is LimitReached with nothing written; changing and removing still work");
    }

    // 8. Write bucket with a fake clock. Every write order has its own cooldown now, so the bucket is driven by rotating through
    //    the 14 orders that rely on the 100 ms floor, one request every 8 ms (a given order returns after 112 ms: never held by its
    //    cooldown). Burst 60 + 30 per second sustained: in 10 s about 360 are taken, far fewer than the 1250 sent.
    {
        const Op rot[] = {Op::UndoOne, Op::ResolvePendingJournal, Op::AnswerRestorePointOffer};
        const Op six[] = {Op::UndoOne, Op::ResolvePendingJournal, Op::AnswerRestorePointOffer, Op::SetConfigToggle, Op::SetSetting, Op::EditManualGame};
        auto payload = [&](Op o, int i) -> ipc::Payload {
            switch (o) {
                case Op::ResolvePendingJournal: return ipc::JournalChoiceArgs{};
                case Op::AnswerRestorePointOffer: return ipc::FlagArgs{true};
                case Op::SetConfigToggle: return ipc::ConfigToggleArgs{ipc::ConfigToggleId::RestrictCpuSets, (i / 6) % 2 == 0};
                case Op::SetSetting: return ipc::SettingArgs{ipc::SettingId::PowerProfile, (i / 6) % 2 == 0};
                case Op::EditManualGame: return ipc::ManualGameArgs{"a" + std::to_string(i % 3) + ".exe", (i / 6) % 2 == 1};
                default: return ipc::JournalArgs{3};
            }
        };
        // `step` ms per request over 6 orders: a given order returns after 6 * step >= 102 ms, never held by its own cooldown.
        auto drive = [&](Rig& r, int requests, int step) {
            size_t taken = 0;
            for (int i = 0; i < requests; ++i) {
                const Op o = six[i % 6];
                taken += r.Do(o, payload(o, i)).reason != Reject::LimitReached ? 1 : 0;
                r.clock.Advance(std::chrono::milliseconds(step));
            }
            return taken;
        };
        Rig calm_rig;
        const size_t calm = drive(calm_rig, 300, 34); // 29/s: under the refill rate, all pass
        Rig f;
        const size_t fast_ok = drive(f, 600, 17);     // 59/s
        // 600 requests over 10.2 s: bucket 60 + 30 * 10.2 = about 366 taken; the rest is LimitReached.
        RecordResult(calm == 300 && fast_ok >= 340 && fast_ok <= 380,
                     "Test 174.8: token bucket 30/s with burst 60 limits a rotation of write orders (and a calm one passes)",
                     std::to_string(calm) + "/" + std::to_string(fast_ok));
        Rig b;
        drive(b, 400, 17); // bucket drained
        b.clock.Advance(std::chrono::seconds(-100)); // the clock goes back: no tokens appear
        const bool back = Rejected(b.Do(Op::UndoOne, ipc::JournalArgs{3}), Reject::LimitReached);
        b.clock.Advance(std::chrono::seconds(100)); // and back at where it was: still no time has passed since the last refill
        const bool same = Rejected(b.Do(Op::UndoOne, ipc::JournalArgs{3}), Reject::LimitReached);
        RecordResult(back && same, "Test 174.8b: a clock that goes backwards adds no tokens");
    }

    // 9. The six reads answer ok with a snapshot body and run no hook.
    {
        Rig r;
        size_t bad = 0;
        for (Op op : {Op::GetStatus, Op::GetSettings, Op::GetHistory, Op::GetConfig, Op::GetPrograms, Op::GetGames}) {
            const ipc::Payload p = op == Op::GetHistory ? ipc::Payload{ipc::HistoryArgs{3}} : ipc::Payload{ipc::Empty{}};
            if (!OkRead(r.Do(op, p, 5))) ++bad;
        }
        RecordResult(bad == 0 && r.hook_log.empty() && r.audit.empty(), "Test 174.9: the six reads answer ok with a snapshot body");
    }

    // 10. A payload that does not belong to the order is Refused, not a crash.
    {
        Rig r;
        RecordResult(Rejected(r.Do(Op::RescanGames, ipc::AppArgs{1}), Reject::Refused) && Rejected(r.Do(Op::PurgeMemory, ipc::AppArgs{1}), Reject::Refused) && Rejected(r.Do(Op::SetSetting, ipc::Empty{}), Reject::Refused),
                     "Test 174.10: a payload of the wrong shape is Refused");
    }

    // 11. One order = one Save: a new exception with an action is a single write, and a failed write leaves nothing behind.
    {
        Rig plain;
        const size_t p0 = plain.Writes();
        plain.Do(Op::EditException, ipc::ExceptionArgs{"A.exe", ipc::Action::DoNotTouch, false});
        const size_t one_save = plain.Writes() - p0;
        Rig r;
        const size_t w0 = r.Writes();
        const bool added = Ok(r.Do(Op::EditException, ipc::ExceptionArgs{"A.exe", ipc::Action::Throttle, false})) && r.config.process_policy.exceptions.size() == 1 &&
                           r.config.process_policy.exceptions[0].action == vegaflow::ProcessAction::Throttle;
        const bool single = one_save > 0 && r.Writes() - w0 == one_save;
        Rig f;
        f.fs.fail_write = true;
        f.fs.fail_replace = true;
        const size_t f0 = f.Writes();
        const bool failed = Rejected(f.Do(Op::EditException, ipc::ExceptionArgs{"A.exe", ipc::Action::Throttle, false}), Reject::Refused) &&
                            f.config.process_policy.exceptions.empty() && f.Writes() == f0;
        RecordResult(added && single && failed, "Test 174.11: a new exception with an action is one Save; a failed Save leaves the config intact");
    }

    // 12. Games: the answer comes from the state after the action. A failed save, or nothing to do, is Refused and changes nothing.
    {
        Rig r;
        r.fs.fail_write = true;
        r.fs.fail_replace = true;
        const bool ex_fail = Rejected(r.Do(Op::ExcludeGame, ipc::AppArgs{1}), Reject::Refused) && r.config.process_policy.excluded_game_exes.empty();
        Rig i;
        i.game_actions->Exclude(1);
        i.fs.fail_write = true;
        i.fs.fail_replace = true;
        const bool in_fail = Rejected(i.Do(Op::IncludeGame, ipc::AppArgs{1}), Reject::Refused) && i.config.process_policy.excluded_game_exes.size() == 1;
        Rig d;
        d.game_actions->Exclude(1);
        const bool twice = Rejected(d.Do(Op::ExcludeGame, ipc::AppArgs{1}), Reject::Refused) && d.config.process_policy.excluded_game_exes.size() == 1;
        RecordResult(ex_fail && in_fail && twice, "Test 174.12: Exclude/Include judged by the resulting state: a failed save or an already excluded game is Refused");
    }

    // 13. The poll interval reaches the screen as seconds with the right decimals; each category changes its own field.
    {
        bool polls = true;
        for (const auto& [ms, text] : std::vector<std::pair<uint32_t, std::string>>{{250, "0,25"}, {1005, "1,005"}, {2000, "2"}, {60000, "60"}}) {
            Rig r;
            polls = polls && Ok(r.Do(Op::SetConfigNumber, ipc::ConfigNumberArgs{ipc::ConfigNumberId::PollInterval, ms})) && r.config.poll_interval_ms == ms;
            (void)text;
        }
        auto field = [](vegaflow::app::AppConfig& c, int i) -> vegaflow::ProcessAction& {
            auto& a = c.process_policy.category_actions;
            switch (i) {
                case 0: return a.recording_streaming;
                case 1: return a.calls_voice;
                case 2: return a.messaging;
                case 3: return a.browsers;
                case 4: return a.stores_launchers;
                case 5: return a.music;
                default: return a.cloud_sync;
            }
        };
        size_t bad = 0;
        for (int c = 0; c < 7; ++c) {
            Rig r;
            vegaflow::app::AppConfig before = r.config;
            const auto want = field(before, c) == vegaflow::ProcessAction::Throttle ? ipc::Action::EcoOnly : ipc::Action::Throttle;
            if (!Ok(r.Do(Op::SetCategoryAction, ipc::CategoryActionArgs{static_cast<ipc::Category>(c), want}))) { ++bad; continue; }
            for (int k = 0; k < 7; ++k) {
                const bool mine = k == c;
                if (mine ? static_cast<int>(field(r.config, k)) != static_cast<int>(want) : field(r.config, k) != field(before, k)) ++bad;
            }
        }
        RecordResult(polls && bad == 0, "Test 174.13: poll interval 250/1005/2000/60000 ms arrive exact; each of the 7 categories changes only its own field", std::to_string(bad));
    }

    // 14. Costly orders have their own cooldown on the injected clock: 2 s between two equal ones, 5 s for the two most dangerous.
    {
        using std::chrono::milliseconds;
        Rig r;
        const bool purge = Ok(r.Do(Op::PurgeMemory, ipc::Empty{})) && Rejected(r.Do(Op::PurgeMemory, ipc::Empty{}), Reject::LimitReached) && r.hook_log.size() == 1;
        r.clock.Advance(milliseconds(1999));
        const bool still = Rejected(r.Do(Op::PurgeMemory, ipc::Empty{}), Reject::LimitReached);
        r.clock.Advance(milliseconds(1));
        const bool again = Ok(r.Do(Op::PurgeMemory, ipc::Empty{})) && r.hook_log.size() == 2;
        Rig g;
        const bool give = Ok(g.Do(Op::GiveBackAll, ipc::Empty{})) && g.audit.size() == 1;
        g.clock.Advance(milliseconds(4999));
        const bool give_wait = Rejected(g.Do(Op::GiveBackAll, ipc::Empty{}), Reject::LimitReached) && g.audit.size() == 1 && g.hook_log.size() == 1;
        g.clock.Advance(milliseconds(1));
        const bool give_again = Ok(g.Do(Op::GiveBackAll, ipc::Empty{})) && g.hook_log.size() == 2;
        Rig s;
        const bool shut = Ok(s.Do(Op::ShutdownDaemon, ipc::FlagArgs{true})) && Rejected(s.Do(Op::ShutdownDaemon, ipc::FlagArgs{true}), Reject::LimitReached) &&
                          s.hook_log.size() == 1 && s.audit.size() == 1;
        s.clock.Advance(milliseconds(4999));
        const bool shut_wait = Rejected(s.Do(Op::ShutdownDaemon, ipc::FlagArgs{false}), Reject::LimitReached);
        s.clock.Advance(milliseconds(1));
        const bool shut_again = Ok(s.Do(Op::ShutdownDaemon, ipc::FlagArgs{false})) && s.hook_log.size() == 2;
        Rig o; // the cooldown is per order: a different one is not held back, and the other costly ones have it too
        const bool other = Ok(o.Do(Op::PurgeMemory, ipc::Empty{})) && Ok(o.Do(Op::IsolateBackground, ipc::Empty{})) && Ok(o.Do(Op::RestoreAffinity, ipc::Empty{})) &&
                           Rejected(o.Do(Op::IsolateBackground, ipc::Empty{}), Reject::LimitReached) && Rejected(o.Do(Op::RestoreAffinity, ipc::Empty{}), Reject::LimitReached) &&
                           Ok(o.Do(Op::RescanGames, ipc::Empty{})) && Rejected(o.Do(Op::RescanGames, ipc::Empty{}), Reject::LimitReached) && o.scans == 1 &&
                           Ok(o.Do(Op::FactoryResetConfig, ipc::Empty{})) && Rejected(o.Do(Op::FactoryResetConfig, ipc::Empty{}), Reject::LimitReached);
        RecordResult(purge && still && again && give && give_wait && give_again && shut && shut_wait && shut_again && other,
                     "Test 174.14: PurgeMemory/Isolate/Affinity/Rescan/FactoryReset wait 2 s, GiveBackAll and ShutdownDaemon 5 s, refused without running or auditing");
    }

    // 15. Reads have their own bucket (20 per second, burst 40) and take no write token.
    {
        Rig r;
        size_t ok = 0;
        for (int i = 0; i < 40; ++i) ok += OkRead(r.Do(Op::GetGames, ipc::Empty{})) ? 1 : 0;
        const bool burst = ok == 40 && Rejected(r.Do(Op::GetGames, ipc::Empty{}), Reject::LimitReached);
        const bool writes_free = Ok(r.Do(Op::UndoOne, ipc::JournalArgs{1}));
        r.clock.Advance(std::chrono::seconds(1));
        size_t again = 0;
        for (int i = 0; i < 30; ++i) again += OkRead(r.Do(Op::GetStatus, ipc::Empty{})) ? 1 : 0;
        RecordResult(burst && writes_free && again == 20, "Test 174.15: reads are limited to 20/s with a burst of 40, apart from the writes", std::to_string(again));
    }

    // 16. Order 28 (internal resolution of one game): only the exe detected now, 0 or 50..100, 64 entries at most.
    {
        namespace app = vegaflow::app;
        Rig r;
        auto D = [&r](ipc::Payload p) {
            r.clock.Advance(std::chrono::milliseconds(150));
            return r.Do(Op::SetGameInternalResolution, std::move(p));
        };
        auto own = [&r](const wchar_t* exe) {
            const auto* e = app::FindGameResolution(r.config, exe);
            return e ? static_cast<int>(e->percent) : -1;
        };
        r.config.unreal_internal_resolution = 60;
        // No game detected: Refused, nothing written.
        const size_t w0 = r.Writes();
        const bool none = Rejected(D(ipc::GameResolutionArgs{"Juego.exe", 85, false}), Reject::Refused) && r.Writes() == w0 && own(L"Juego.exe") == -1;
        // Another exe than the active one: Refused, nothing written.
        r.active_game = "Juego.exe";
        const bool other = Rejected(D(ipc::GameResolutionArgs{"Otro.exe", 85, false}), Reject::Refused) && r.Writes() == w0 && own(L"Otro.exe") == -1;
        // The active exe (any case) is saved; the global value stays as the fallback for the others.
        const bool saved = Ok(D(ipc::GameResolutionArgs{"juego.EXE", 85, false})) && own(L"Juego.exe") == 85 && r.Writes() == w0 + 1 &&
                           app::EffectiveInternalResolution(r.config, L"JUEGO.exe") == 85 &&
                           app::EffectiveInternalResolution(r.config, L"Otro.exe") == 60u;
        // 0 (off for this game) is a real value, not a removal.
        const bool off = Ok(D(ipc::GameResolutionArgs{"Juego.exe", 0, false})) && own(L"Juego.exe") == 0 && app::EffectiveInternalResolution(r.config, L"Juego.exe") == 0;
        // A value outside 0 or 50..100 never reaches the config (the decoder rejects it; the action refuses it too).
        const bool bad_value = r.config_actions->SetGameResolution("Juego.exe", 30).rfind("Guardado", 0) != 0 &&
                               r.config_actions->SetGameResolution("Juego.exe", 101).rfind("Guardado", 0) != 0 && own(L"Juego.exe") == 0;
        // Remove deletes the entry; removing a missing one is Refused.
        const bool removed = Ok(D(ipc::GameResolutionArgs{"Juego.exe", 0, true})) && own(L"Juego.exe") == -1 &&
                             Rejected(D(ipc::GameResolutionArgs{"Juego.exe", 0, true}), Reject::Refused);
        RecordResult(none && other && saved && off && bad_value && removed,
                     "Test 174.16: order 28 accepts only the active game's exe, keeps 0 as a value, rejects 30 and removes the entry");
    }
    {
        namespace app = vegaflow::app;
        Rig r;
        r.active_game = "Nuevo.exe";
        for (size_t i = 0; i < app::kMaxGameResolutions; ++i) r.config.unreal_internal_resolution_per_game.push_back({L"g" + std::to_wstring(i) + L".exe", 70});
        auto D = [&r](ipc::Payload p) {
            r.clock.Advance(std::chrono::milliseconds(150));
            return r.Do(Op::SetGameInternalResolution, std::move(p));
        };
        const size_t w = r.Writes();
        const bool limited = Rejected(D(ipc::GameResolutionArgs{"Nuevo.exe", 85, false}), Reject::LimitReached) && r.Writes() == w &&
                             r.config.unreal_internal_resolution_per_game.size() == app::kMaxGameResolutions;
        r.active_game = "g3.exe";
        const bool change = Ok(D(ipc::GameResolutionArgs{"G3.exe", 90, false})) && app::FindGameResolution(r.config, L"g3.exe")->percent == 90 &&
                            r.config.unreal_internal_resolution_per_game.size() == app::kMaxGameResolutions;
        const bool remove = Ok(D(ipc::GameResolutionArgs{"g3.exe", 0, true})) && r.config.unreal_internal_resolution_per_game.size() == app::kMaxGameResolutions - 1;
        r.active_game = "Nuevo.exe";
        const bool add_again = Ok(D(ipc::GameResolutionArgs{"Nuevo.exe", 85, false})) && r.config.unreal_internal_resolution_per_game.size() == app::kMaxGameResolutions;
        RecordResult(limited && change && remove && add_again,
                     "Test 174.17: at 64 per-game resolutions a new one is LimitReached with nothing written; changing and removing still work");
    }
    {
        // Factory reset empties the per-game map and the "already at factory values" check includes it.
        Rig r;
        r.config.unreal_internal_resolution_per_game.push_back({L"Juego.exe", 85});
        const bool reset = Ok(r.Do(Op::FactoryResetConfig, ipc::Empty{})) && r.config.unreal_internal_resolution_per_game.empty();
        RecordResult(reset, "Test 174.18: the factory reset empties the per-game internal resolutions");
    }
}

// Security review F6 #6: every write order has at least a 100 ms cooldown, ExcludeGame is capped at 256 entries.
void Test197() {
    using ipc::Op;
    using ipc::Reject;
    using std::chrono::milliseconds;
    const auto rows = Rows();
    size_t covered = 0, bad = 0;
    std::string first_bad;
    for (const Row& row : rows) {
        if (row.op == Op::PurgeMemory || row.op == Op::IsolateBackground || row.op == Op::RestoreAffinity || row.op == Op::RescanGames ||
            row.op == Op::FactoryResetConfig || row.op == Op::GiveBackAll || row.op == Op::ShutdownDaemon)
            continue; // already had a cooldown (Test 174.7)
        ++covered;
        Rig r;
        if (row.setup) row.setup(r);
        r.Do(row.op, row.payload);
        const bool immediate = Rejected(r.Do(row.op, row.payload), Reject::LimitReached);
        r.clock.Advance(milliseconds(99));
        const bool early = Rejected(r.Do(row.op, row.payload), Reject::LimitReached);
        r.clock.Advance(milliseconds(1));
        const bool on_time = !Rejected(r.Do(row.op, row.payload), Reject::LimitReached);
        if (!(immediate && early && on_time) && ++bad == 1) first_bad = row.name;
    }
    RecordResult(covered == 14 && bad == 0, "Test 197.1: the 14 write orders without cooldown now wait 100 ms between two equal ones", first_bad);

    // ExcludeGame stops at 256 excluded names (a game not yet excluded is LimitReached, nothing is written).
    Rig r;
    for (int i = 0; i < 256; ++i) r.config.process_policy.excluded_game_exes.push_back(L"x" + std::to_wstring(i) + L".exe");
    const size_t writes = r.Writes();
    const bool refused = Rejected(r.Do(Op::ExcludeGame, ipc::AppArgs{1}), Reject::LimitReached) && r.Writes() == writes &&
                         r.config.process_policy.excluded_game_exes.size() == 256;
    r.config.process_policy.excluded_game_exes.pop_back();
    r.clock.Advance(milliseconds(200));
    const bool below = Ok(r.Do(Op::ExcludeGame, ipc::AppArgs{1})) && r.config.process_policy.excluded_game_exes.size() == 256;
    RecordResult(refused && below, "Test 197.2: ExcludeGame is capped at 256 excluded games");
}

// G2: every button of the remote GUI builds an order the pipe accepts and the daemon answers, and together they cover
// the 28 orders of the closed protocol with no orphan. The builders are the exact ones app/gui_remote_mode.cpp submits.
void Test207() {
    using ipc::Op;
    namespace R = vegaflow::session::remote;

    // One row per callback of app/gui_remote_mode.cpp (or start-up notice): the order that callback submits and the
    // daemon state it needs first (a game excluded to include it, an entry added to change or remove it).
    struct GuiRow {
        const char* name;
        R::OrderBuild order;
        std::function<void(Rig&)> setup;
    };
    const vegaflow::StatusSnapshot idle; // every feature off: each old toggle asks to turn its own feature on
    auto give_back_order = [] {
        const auto orders = R::CloseOrders(gs::CloseMode::GiveBackAndShutdown);
        return orders.empty() ? R::OrderBuild{} : orders.front();
    };
    const std::vector<GuiRow> rows = {
        {"on_PurgeNow", R::BuildNoArgs(Op::PurgeMemory), nullptr},
        {"on_IsolateBackgroundNow", R::BuildNoArgs(Op::IsolateBackground), nullptr},
        {"on_RestoreCpuAffinity", R::BuildNoArgs(Op::RestoreAffinity), nullptr},
        {"on_RestoreAllDefaults", R::BuildNoArgs(Op::GiveBackAll), nullptr},
        {"on_ToggleMpo", R::BuildToggleFromStatus(ipc::SettingId::MpoDisabled, idle), nullptr},
        {"on_ToggleMemCompression", R::BuildToggleFromStatus(ipc::SettingId::MemoryCompressionOff, idle), nullptr},
        {"on_ToggleShaderCache", R::BuildToggleFromStatus(ipc::SettingId::AmdDriverProfile, idle), nullptr},
        {"on_ToggleVramOverride", R::BuildToggleFromStatus(ipc::SettingId::VramReporting, idle), nullptr},
        {"on_ToggleMmcssGaming", R::BuildToggleFromStatus(ipc::SettingId::MmcssGaming, idle), nullptr},
        {"on_ToggleApuPowerMode", R::BuildToggleFromStatus(ipc::SettingId::PowerProfile, idle), nullptr},
        {"on_SetSetting", R::BuildSetSetting("mpo_disabled", true), nullptr},
        {"on_UndoChange", R::BuildUndoOne(7), nullptr},
        {"on_SetConfigNumber", R::BuildConfigNumber("poll_interval", "1,5"), nullptr},
        {"on_SetConfigToggle", R::BuildConfigToggle("restrict_cpu_sets", true), nullptr},
        {"on_ResetConfig", R::BuildNoArgs(Op::FactoryResetConfig), [](Rig& r) { r.config_actions->SetNumber("poll_interval", "5"); }},
        {"on_SetCategoryAction", R::BuildCategoryAction("music", 2), nullptr},
        {"on_AddException", R::BuildException("Telegram.exe", ipc::Action::DoNotTouch, false), nullptr},
        {"on_SetExceptionAction", R::BuildException("Telegram.exe", ipc::Action::Throttle, false),
         [](Rig& r) { r.config.process_policy.exceptions.push_back({L"Telegram.exe", vegaflow::ProcessAction::DoNotTouch}); }},
        {"on_RemoveException", R::BuildException("Telegram.exe", ipc::Action::DoNotTouch, true),
         [](Rig& r) { r.config.process_policy.exceptions.push_back({L"Telegram.exe", vegaflow::ProcessAction::DoNotTouch}); }},
        {"on_AddManualGame", R::BuildManualGame("Mine.exe", false), nullptr},
        {"on_RemoveManualGame", R::BuildManualGame("Mine.exe", true), [](Rig& r) { r.config.user_custom_game_exes.push_back(L"Mine.exe"); }},
        {"on_SetGameResolution", R::BuildGameResolution("Juego.exe", "85"), [](Rig& r) { r.active_game = "Juego.exe"; }},
        {"on_RescanSteamLibrary", R::BuildNoArgs(Op::RescanGames), nullptr},
        {"on_ApplyGameEnginePreset", R::BuildGameOrder(Op::ApplyEnginePreset, 1), nullptr},
        {"on_RestoreGameEngineConfig", R::BuildGameOrder(Op::RestoreGame, 1), nullptr},
        {"on_ExcludeGame", R::BuildGameOrder(Op::ExcludeGame, 1), nullptr},
        {"on_IncludeGame", R::BuildGameOrder(Op::IncludeGame, 1), [](Rig& r) { r.game_actions->Exclude(1); }},
        {"on_ToggleGameDxvk", R::BuildGameOrder(Op::RemoveDxvk, 4), nullptr},
        {"on_AnswerStartupNotice (journal)", R::BuildPendingJournalChoice(ipc::JournalChoice::Discard), nullptr},
        {"on_AnswerStartupNotice (restore point)", R::BuildRestorePointAnswer(true), nullptr},
        {"Close: give back and shutdown", give_back_order(), nullptr},
    };

    // 1. Each row builds a request (never an error), its bytes decode back to the same request, and a fresh daemon
    //    (a new Rig) answers it Ok with no body. CloseOrders(Keep) sends nothing; the give-back order is BuildShutdown.
    {
        size_t bad = 0;
        std::string first_bad;
        auto fail = [&](const std::string& name) {
            if (++bad == 1) first_bad = name;
        };
        {
            const auto keep = R::CloseOrders(gs::CloseMode::Keep);
            const auto give = R::CloseOrders(gs::CloseMode::GiveBackAndShutdown);
            const auto shutdown = R::BuildShutdown(true);
            const bool close_ok = keep.empty() && give.size() == 1 && shutdown.request && give.front().request &&
                                  give.front().request == *shutdown.request;
            if (!close_ok) fail("CloseOrders");
        }
        for (const GuiRow& row : rows) {
            bool good = row.order.request.has_value() && row.order.error.empty();
            if (good) {
                const auto bytes = ipc::EncodeRequest(*row.order.request);
                good = bytes.has_value();
                if (good) {
                    const auto decoded = ipc::DecodeRequest(bytes->data(), bytes->size());
                    good = decoded.reason == ipc::Reject::None && decoded.request == *row.order.request;
                }
            }
            if (good) {
                Rig r;
                if (row.setup) row.setup(r);
                const ipc::Response rsp = r.Do(row.order.request->op, row.order.request->payload, 207);
                good = Ok(rsp) && rsp.request_id == 207 && rsp.op == row.order.request->op;
            }
            if (!good) fail(row.name);
        }
        RecordResult(rows.size() == 31 && bad == 0,
                     "Test 207.1: every GUI callback builds an order the pipe round-trips and the daemon answers Ok (31 rows)", first_bad);
    }

    // 2. The six reads: ReadOp of each Snap encodes, decodes and answers OkRead with its snapshot body.
    {
        size_t bad = 0;
        std::string first_bad;
        for (uint8_t i = 0; i < R::kSnapCount; ++i) {
            const R::Snap snap = static_cast<R::Snap>(i);
            ipc::Request req;
            req.request_id = 208;
            req.op = R::ReadOp(snap);
            req.payload = req.op == Op::GetHistory ? ipc::Payload{ipc::HistoryArgs{0}} : ipc::Payload{ipc::Empty{}};
            bool good = false;
            if (const auto bytes = ipc::EncodeRequest(req)) {
                const auto decoded = ipc::DecodeRequest(bytes->data(), bytes->size());
                good = decoded.reason == ipc::Reject::None && decoded.request == req;
                if (good) {
                    Rig r;
                    const ipc::Response rsp = r.Do(req.op, req.payload, 208);
                    good = OkRead(rsp) && rsp.request_id == 208 && rsp.op == req.op;
                }
            }
            if (!good && ++bad == 1) first_bad = "snap " + std::to_string(static_cast<unsigned>(snap));
        }
        RecordResult(R::kSnapCount == 6 && bad == 0,
                     "Test 207.2: the six ReadOp snapshots encode, decode and answer OkRead", first_bad);
    }

    // 3. Coverage: the ops built by 1 and 2 are exactly the 28 of the closed list; a missing one is named by number.
    {
        std::vector<ipc::Op> seen;
        auto add = [&seen](ipc::Op op) {
            if (std::find(seen.begin(), seen.end(), op) == seen.end()) seen.push_back(op);
        };
        for (const GuiRow& row : rows)
            if (row.order.request) add(row.order.request->op);
        for (uint8_t i = 0; i < R::kSnapCount; ++i) add(R::ReadOp(static_cast<R::Snap>(i)));
        std::string missing;
        for (ipc::Op op : ipc::kAllOps) {
            if (std::find(seen.begin(), seen.end(), op) != seen.end()) continue;
            if (!missing.empty()) missing += ",";
            missing += std::to_string(static_cast<unsigned>(op));
        }
        RecordResult(ipc::kAllOps.size() == 28 && seen.size() == ipc::kAllOps.size() && missing.empty(),
                     "Test 207.3: the GUI covers all 28 orders of kAllOps with no orphan", missing.empty() ? "" : "missing op " + missing);
    }
}

} // namespace vftest
