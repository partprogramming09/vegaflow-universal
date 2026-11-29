// Unit tests (F6.3a): ControlSurface maps the 21 write orders of the pipe protocol to the actions the GUI already uses.
// Real SettingsActions, ConfigActions and GameActions run on fakes (system, files, game files, clock), so each row
// checks the effect a person would see. Runs on the host: no pipe, no Windows.

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "model/ipc_protocol.hpp"
#include "ports/game_files.hpp"
#include "session/control_surface.hpp"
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
        } else {
            h.audit = log;
        }
        surface = std::make_unique<gs::ControlSurface>(*settings, *config_actions, *game_actions, config, clock, h);
    }

    ipc::Response Do(ipc::Op op, ipc::Payload p, uint32_t id = 9) { return surface->Handle(ipc::Request{id, op, std::move(p)}); }
    size_t Writes() const { return fs.writes.size() + fs.replaces.size(); }
};

bool Ok(const ipc::Response& r) { return r.ok && r.reason == ipc::Reject::None && r.body.empty(); }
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
        {"RescanGames", Op::RescanGames, ipc::AppArgs{1}, nullptr, [](Rig& r) { return r.scans == 1; }},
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
        };
        for (const Num& n : nums) {
            Rig r;
            if (!Ok(r.Do(Op::SetConfigNumber, ipc::ConfigNumberArgs{n.id, n.value})) || !n.seen(r.config)) ++bad;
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
        RecordResult(ipc::kConfigToggleIdCount == 2 && ipc::kConfigNumberIdCount == 5 && ipc::kCategoryCount == 7 && bad == 0,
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
        AddExceptions(r, gs::kMaxExceptions);
        AddManual(r, gs::kMaxManualGames);
        r.config.process_policy.exceptions[0].exe_name = L"Existing.exe";
        r.config.user_custom_game_exes[0] = L"Mine.exe";
        const size_t w = r.Writes();
        const bool limited = Rejected(r.Do(Op::EditException, ipc::ExceptionArgs{"New.exe", ipc::Action::Throttle, false}), Reject::LimitReached) &&
                             Rejected(r.Do(Op::EditManualGame, ipc::ManualGameArgs{"New.exe", false}), Reject::LimitReached) &&
                             r.config.process_policy.exceptions.size() == gs::kMaxExceptions && r.config.user_custom_game_exes.size() == gs::kMaxManualGames &&
                             r.Writes() == w;
        const bool change = Ok(r.Do(Op::EditException, ipc::ExceptionArgs{"existing.EXE", ipc::Action::EcoOnly, false})) &&
                            r.config.process_policy.exceptions[0].action == vegaflow::ProcessAction::EcoOnly &&
                            r.config.process_policy.exceptions.size() == gs::kMaxExceptions;
        const bool remove = Ok(r.Do(Op::EditException, ipc::ExceptionArgs{"existing.exe", ipc::Action::DoNotTouch, true})) &&
                            Ok(r.Do(Op::EditManualGame, ipc::ManualGameArgs{"mine.exe", true})) &&
                            r.config.process_policy.exceptions.size() == gs::kMaxExceptions - 1 && r.config.user_custom_game_exes.size() == gs::kMaxManualGames - 1;
        const bool add_again = Ok(r.Do(Op::EditException, ipc::ExceptionArgs{"New.exe", ipc::Action::Throttle, false})) &&
                               r.config.process_policy.exceptions.size() == gs::kMaxExceptions;
        RecordResult(limited && change && remove && add_again,
                     "Test 174.7: at 64 exceptions or manual games a new one is LimitReached with nothing written; changing and removing still work");
    }

    // 8. Rate limit with a fake clock: burst of 60, 30 per second sustained, recovers after waiting, never above the burst.
    {
        Rig r;
        auto purge = [&] { return r.Do(Op::PurgeMemory, ipc::Empty{}); };
        size_t ok = 0;
        for (int i = 0; i < 60; ++i) ok += Ok(purge()) ? 1 : 0;
        const bool burst = ok == 60 && Rejected(purge(), Reject::LimitReached) && r.hook_log.size() == 60;
        // A rejected write changes nothing, a read is not counted, and nothing was audited by the rejected order.
        const size_t w = r.Writes();
        const auto cfg_rsp = r.Do(Op::SetConfigNumber, ipc::ConfigNumberArgs{ipc::ConfigNumberId::PollInterval, 2500});
        const bool unchanged = Rejected(cfg_rsp, Reject::LimitReached) && r.config.poll_interval_ms == 1500 && r.Writes() == w;
        const bool reads_free = Ok(r.Do(Op::GetStatus, ipc::Empty{}));
        r.clock.Advance(std::chrono::seconds(1));
        size_t again = 0;
        for (int i = 0; i < 40; ++i) again += Ok(purge()) ? 1 : 0;
        r.clock.Advance(std::chrono::seconds(10)); // 300 tokens' worth of time, but the bucket holds 60
        size_t capped = 0;
        for (int i = 0; i < 100; ++i) capped += Ok(purge()) ? 1 : 0;
        RecordResult(burst && unchanged && reads_free && again == 30 && capped == 60,
                     "Test 174.8: token bucket 30/s with burst 60: exhausts, refills with the clock, never above the burst, reads are free", std::to_string(again) + "/" + std::to_string(capped));
    }

    // 9. The six reads answer ok with an empty body and run no hook.
    {
        Rig r;
        size_t bad = 0;
        for (Op op : {Op::GetStatus, Op::GetSettings, Op::GetHistory, Op::GetConfig, Op::GetPrograms, Op::GetGames}) {
            const ipc::Payload p = op == Op::GetHistory ? ipc::Payload{ipc::HistoryArgs{3}} : ipc::Payload{ipc::Empty{}};
            if (!Ok(r.Do(op, p, 5))) ++bad;
        }
        RecordResult(bad == 0 && r.hook_log.empty() && r.audit.empty(), "Test 174.9: the six reads answer ok with an empty body");
    }

    // 10. A payload that does not belong to the order is Refused, not a crash.
    {
        Rig r;
        RecordResult(Rejected(r.Do(Op::PurgeMemory, ipc::AppArgs{1}), Reject::Refused) && Rejected(r.Do(Op::SetSetting, ipc::Empty{}), Reject::Refused),
                     "Test 174.10: a payload of the wrong shape is Refused");
    }
}

} // namespace vftest
