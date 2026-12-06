#include "session/control_surface.hpp"

#include <algorithm>
#include <variant>

#include "ports/text_convert.hpp"
#include "session/programs_screen.hpp"

namespace vegaflow::session {

using ipc::Op;
using ipc::Reject;

namespace {

// How each action says "it worked" (the old in-process window only showed the sentence on the status bar):
//  - ConfigActions (numbers, toggles, categories, exceptions, manual games): a refused edit returns the reason, a saved one
//    returns "Guardado en config.json."; Reset returns "Configuración restablecida...". Success = the sentence starts with
//    one of those two. The tests drive the real ConfigActions, so a rewording of those sentences fails them.
//  - SettingsActions::Set: only a sentence, with no way to tell "done" from "Windows said no" (both are text for the status
//    bar and both are audited by the action). The order is accepted (ok) and the sentence stays in the audit log, not in
//    the protocol. The ids come from the catalog, so the "no switch" answer cannot happen from here.
//  - GameActions: sentences too. What can be known before the call is checked from the same screen model the Juegos tab
//    draws (Poll): the game exists, is excluded or not, has DXVK to remove. After that the order is accepted and the
//    sentence goes to the audit log.
bool Saved(const std::string& said) { return said.rfind("Guardado", 0) == 0 || said.rfind("Configuración restablecida", 0) == 0; }

// The text ids of the screens (Ajustes, Configuración, Programas). Closed enums on the wire, plain text inside; each id is
// one the real action recognises (tests/unit/control_surface_unit_tests.cpp checks every member against it).
const char* SettingText(ipc::SettingId id) {
    switch (id) {
        case ipc::SettingId::VramReporting: return "vram_reporting";
        case ipc::SettingId::AmdDriverProfile: return "amd_driver_profile";
        case ipc::SettingId::MpoDisabled: return "mpo_disabled";
        // E2.2: the row is "off", so value=true turns compression OFF, as on the screen.
        case ipc::SettingId::MemoryCompressionOff: return "memory_compression_off";
        case ipc::SettingId::PowerProfile: return "power_profile";
        case ipc::SettingId::MmcssGaming: return "mmcss_gaming";
        case ipc::SettingId::PrioritySeparation: return "priority_separation";
        case ipc::SettingId::PagingShield: return "paging_shield";
        case ipc::SettingId::GameDvr: return "game_dvr";
        case ipc::SettingId::EnginePresets: return "engine_presets";
        case ipc::SettingId::FseCompat: return "fse_compat";
    }
    return nullptr;
}

const char* NumberText(ipc::ConfigNumberId id) {
    switch (id) {
        case ipc::ConfigNumberId::PollInterval: return "poll_interval";
        case ipc::ConfigNumberId::MinFreeRam: return "min_free_ram";
        case ipc::ConfigNumberId::MinStandby: return "min_standby";
        case ipc::ConfigNumberId::Cooldown: return "cooldown";
        case ipc::ConfigNumberId::MaxDiskRead: return "max_disk_read";
        case ipc::ConfigNumberId::InternalResolution: return "unreal_internal_resolution";
    }
    return nullptr;
}

const char* ToggleText(ipc::ConfigToggleId id) {
    switch (id) {
        case ipc::ConfigToggleId::RestrictCpuSets: return "restrict_cpu_sets";
        case ipc::ConfigToggleId::HeavyWorkAsGame: return "heavy_work_as_game";
    }
    return nullptr;
}

const char* CategoryText(ipc::Category c) {
    switch (c) {
        case ipc::Category::RecordingStreaming: return "recording_streaming";
        case ipc::Category::CallsVoice: return "calls_voice";
        case ipc::Category::Messaging: return "messaging";
        case ipc::Category::Browsers: return "browsers";
        case ipc::Category::StoresLaunchers: return "stores_launchers";
        case ipc::Category::Music: return "music";
        case ipc::Category::CloudSync: return "cloud_sync";
    }
    return nullptr;
}

// ConfigActions takes the action as the number of ProcessAction (0 do not touch, 1 eco only, 2 throttle).
int ActionNumber(ipc::Action a) {
    switch (a) {
        case ipc::Action::DoNotTouch: return 0;
        case ipc::Action::EcoOnly: return 1;
        case ipc::Action::Throttle: return 2;
    }
    return -1;
}

// The screen takes seconds as text ("1,5"); the wire carries milliseconds for the poll interval.
std::string MsAsSeconds(uint32_t ms) {
    std::string out = std::to_string(ms / 1000);
    if (ms % 1000 != 0) {
        std::string frac = std::to_string(ms % 1000);
        frac.insert(0, 3 - frac.size(), '0');
        while (frac.back() == '0') frac.pop_back();
        out += "," + frac;
    }
    return out;
}

bool SameExe(const std::wstring& a, const std::string& utf8) { return app::EqualsIgnoreCase(a, app::Utf8ToWide(utf8)); }

ProcessAction ToProcessAction(ipc::Action a) { return static_cast<ProcessAction>(ActionNumber(a)); }

const ProcessExceptionEntry* FindException(const app::AppConfig& c, const std::string& exe) {
    for (const auto& e : c.process_policy.exceptions) {
        if (SameExe(e.exe_name, exe)) return &e;
    }
    return nullptr;
}

bool HasManualGame(const app::AppConfig& c, const std::string& exe) {
    return std::any_of(c.user_custom_game_exes.begin(), c.user_custom_game_exes.end(), [&](const std::wstring& g) { return SameExe(g, exe); });
}

ProcessAction CategoryValue(const app::AppConfig& c, ipc::Category cat) {
    const auto& a = c.process_policy.category_actions;
    switch (cat) {
        case ipc::Category::RecordingStreaming: return a.recording_streaming;
        case ipc::Category::CallsVoice: return a.calls_voice;
        case ipc::Category::Messaging: return a.messaging;
        case ipc::Category::Browsers: return a.browsers;
        case ipc::Category::StoresLaunchers: return a.stores_launchers;
        case ipc::Category::Music: return a.music;
        case ipc::Category::CloudSync: return a.cloud_sync;
    }
    return ProcessAction::DoNotTouch;
}

// Does config hold the number the order asked for? (units as on the Configuración screen)
bool NumberHolds(const app::AppConfig& c, ipc::ConfigNumberId id, uint32_t v) {
    constexpr uint64_t kMb = 1024ULL * 1024ULL;
    switch (id) {
        case ipc::ConfigNumberId::PollInterval: return c.poll_interval_ms == v;
        case ipc::ConfigNumberId::MinFreeRam: return c.memory.min_free_ram_mb == v;
        case ipc::ConfigNumberId::MinStandby: return c.memory.min_standby_mb == v;
        case ipc::ConfigNumberId::Cooldown: return c.memory.cooldown_seconds == v;
        case ipc::ConfigNumberId::MaxDiskRead: return c.memory.max_game_disk_read_bytes_per_sec == v * kMb;
        case ipc::ConfigNumberId::InternalResolution: return c.unreal_internal_resolution == v;
    }
    return false;
}

bool ToggleHolds(const app::AppConfig& c, ipc::ConfigToggleId id, bool v) {
    switch (id) {
        case ipc::ConfigToggleId::RestrictCpuSets: return c.restrict_game_cpu_sets == v;
        case ipc::ConfigToggleId::HeavyWorkAsGame: return c.process_policy.heavy_work_as_game == v;
    }
    return false;
}

// The orders that cost something or cannot be taken back: how long to wait between two equal ones (0 = no cooldown).
std::chrono::milliseconds CooldownOf(Op op) {
    switch (op) {
        case Op::GiveBackAll:
        case Op::ShutdownDaemon: return kCooldownDangerous;
        case Op::PurgeMemory:
        case Op::IsolateBackground:
        case Op::RestoreAffinity:
        case Op::RescanGames:
        case Op::FactoryResetConfig: return kCooldown;
        case Op::SetSetting:
        case Op::SetConfigNumber:
        case Op::SetConfigToggle:
        case Op::SetCategoryAction:
        case Op::EditException:
        case Op::EditManualGame:
        case Op::SetGameInternalResolution:
        case Op::ApplyEnginePreset:
        case Op::RestoreGame:
        case Op::ExcludeGame:
        case Op::IncludeGame:
        case Op::RemoveDxvk:
        case Op::UndoOne:
        case Op::ResolvePendingJournal:
        case Op::AnswerRestorePointOffer: return kCooldownWrite;
        default: return std::chrono::milliseconds(0);
    }
}

} // namespace

bool ControlSurface::Bucket::Take(std::chrono::steady_clock::time_point now) {
    if (now > last) {
        tokens = std::min(burst, tokens + std::chrono::duration<double>(now - last).count() * rate);
        last = now;
    }
    if (tokens < 1.0) return false;
    tokens -= 1.0;
    return true;
}

ControlSurface::ControlSurface(SettingsActions& settings, ConfigActions& config_actions, GameActions& games, const app::AppConfig& config,
                               const Clock& clock, ControlHooks hooks, ReadSources sources)
    : settings_(settings), config_actions_(config_actions), games_(games), config_(config), clock_(clock), hooks_(std::move(hooks)),
      sources_(std::move(sources)),
      writes_{kRateBurst, kRateTokensPerSecond, kRateBurst, clock.Now()}, reads_{kReadBurst, kReadRatePerSecond, kReadBurst, clock.Now()} {}

// True if this costly order may run now; records the moment. Checked after the bucket, before anything is executed.
bool ControlSurface::Cooldown(Op op) {
    const auto wait = CooldownOf(op);
    if (wait.count() == 0) return true;
    const auto now = clock_.Now();
    const auto it = last_run_.find(op);
    if (it != last_run_.end() && now < it->second + wait) return false;
    last_run_[op] = now;
    return true;
}

ipc::Response ControlSurface::Handle(const ipc::Request& request) {
    ipc::Response rsp;
    rsp.request_id = request.request_id;
    rsp.op = request.op;
    Reject why = Reject::None;
    if (ipc::IsRead(request.op)) {
        // Every read spends the read bucket first, even one that will be refused.
        why = reads_.Take(clock_.Now()) ? Read(request, rsp.body) : Reject::LimitReached;
    } else if (!writes_.Take(clock_.Now()) || !Cooldown(request.op)) {
        why = Reject::LimitReached;
    } else {
        why = Dispatch(request);
    }
    if (why != Reject::None) {
        rsp.ok = false;
        rsp.reason = why;
    }
    return rsp;
}

// The six reads: the model from its source, as bytes. No source = Refused; a body over 64 KiB = LimitReached.
Reject ControlSurface::Read(const ipc::Request& request, std::vector<uint8_t>& body) {
    // Only GetHistory has arguments; the other five must carry none (the decoder checks it, this layer does not trust it).
    if (request.op != Op::GetHistory && !std::holds_alternative<ipc::Empty>(request.payload)) return Reject::Refused;
    Body encoded;
    switch (request.op) {
        case Op::GetStatus:
            if (!sources_.status) return Reject::Refused;
            encoded = EncodeStatus(sources_.status());
            break;
        case Op::GetSettings:
            if (!sources_.settings) return Reject::Refused;
            {
                const SettingsScreenModel model = sources_.settings();
                // A row with no catalog entry is a configuration error of the source, not a size problem.
                for (const auto& f : model.families)
                    for (const auto& row : f.rows)
                        if (!row.spec) return Reject::Refused;
                encoded = EncodeSettings(model);
            }
            break;
        case Op::GetHistory: {
            const auto* a = std::get_if<ipc::HistoryArgs>(&request.payload);
            if (!sources_.history || !a) return Reject::Refused;
            HistorySnapshot h = sources_.history(a->since_revision);
            h.modified = !(a->since_revision != 0 && a->since_revision == h.revision);
            if (!h.modified) h.model = {};
            encoded = EncodeHistory(h);
            break;
        }
        case Op::GetConfig:
            if (!sources_.config) return Reject::Refused;
            encoded = EncodeConfig(sources_.config());
            break;
        case Op::GetPrograms:
            if (!sources_.programs) return Reject::Refused;
            encoded = EncodePrograms(sources_.programs());
            break;
        case Op::GetGames:
            if (!sources_.games) return Reject::Refused;
            encoded = EncodeGames(sources_.games());
            break;
        default: return Reject::Refused;
    }
    if (!encoded) return Reject::LimitReached;
    body = std::move(*encoded);
    return Reject::None;
}

// An order is ok only if the state it wanted is there afterwards: every check below reads config_ again.
Reject ControlSurface::EditException(const ipc::ExceptionArgs& a) {
    if (a.remove) return Saved(config_actions_.RemoveException(a.exe_name)) && !FindException(config_, a.exe_name) ? Reject::None : Reject::Refused;
    const int action = ActionNumber(a.action);
    const auto holds = [&] {
        const auto* e = FindException(config_, a.exe_name);
        return e && e->action == ToProcessAction(a.action);
    };
    if (FindException(config_, a.exe_name)) return Saved(config_actions_.SetExceptionAction(a.exe_name, action)) && holds() ? Reject::None : Reject::Refused;
    if (config_.process_policy.exceptions.size() >= kMaxExceptions) return Reject::LimitReached;
    return Saved(config_actions_.AddExceptionWithAction(a.exe_name, action)) && holds() ? Reject::None : Reject::Refused; // one save
}

Reject ControlSurface::EditManualGame(const ipc::ManualGameArgs& a) {
    if (a.remove) return Saved(config_actions_.RemoveManualGame(a.exe_name)) && !HasManualGame(config_, a.exe_name) ? Reject::None : Reject::Refused;
    if (!HasManualGame(config_, a.exe_name) && config_.user_custom_game_exes.size() >= kMaxManualGames) return Reject::LimitReached;
    return Saved(config_actions_.AddManualGame(a.exe_name)) && HasManualGame(config_, a.exe_name) ? Reject::None : Reject::Refused; // a duplicate is refused by the action
}

// Only the game detected now may be edited: the window never names a program the daemon is not looking at.
Reject ControlSurface::SetGameResolution(const ipc::GameResolutionArgs& a) {
    const std::string active = hooks_.active_game_exe ? hooks_.active_game_exe() : std::string();
    if (active.empty() || !SameExe(app::Utf8ToWide(active), a.exe_name)) return Reject::Refused;
    const std::wstring exe = app::Utf8ToWide(a.exe_name);
    if (a.remove) return Saved(config_actions_.RemoveGameResolution(a.exe_name)) && !app::FindGameResolution(config_, exe) ? Reject::None : Reject::Refused;
    if (!app::FindGameResolution(config_, exe) && config_.unreal_internal_resolution_per_game.size() >= app::kMaxGameResolutions) return Reject::LimitReached;
    const auto holds = [&] {
        const auto* r = app::FindGameResolution(config_, exe);
        return r && r->percent == a.percent;
    };
    return Saved(config_actions_.SetGameResolution(a.exe_name, a.percent)) && holds() ? Reject::None : Reject::Refused;
}

// Games: the action says only a sentence, so the answer is the Juegos screen model (Poll) read again after the call.
Reject ControlSurface::GameOrder(Op op, uint32_t app_id) {
    auto row_of = [&](const GamesScreenModel& screen) -> const GameRow* {
        const auto it = std::find_if(screen.rows.begin(), screen.rows.end(), [&](const GameRow& r) { return r.app_id == app_id; });
        return it == screen.rows.end() ? nullptr : &*it;
    };
    const GamesScreenModel before_screen = games_.Poll();
    const GameRow* before = row_of(before_screen);
    if (!before) return Reject::Refused; // not in the library
    switch (op) {
        case Op::ApplyEnginePreset:
            if (before->excluded) return Reject::Refused; // VegaFlow writes nothing for an excluded game
            games_.Apply(app_id);
            break;
        case Op::RestoreGame: games_.Restore(app_id); break;
        case Op::ExcludeGame:
            if (before->excluded) return Reject::Refused; // nothing to do
            if (config_.process_policy.excluded_game_exes.size() >= kMaxExcludedGames) return Reject::LimitReached;
            games_.Exclude(app_id);
            break;
        case Op::IncludeGame:
            if (!before->excluded) return Reject::Refused;
            games_.Include(app_id);
            break;
        case Op::RemoveDxvk:
            if (!before->can_dxvk) return Reject::Refused; // anti-cheat, no program, or no DXVK left to remove
            games_.ToggleDxvk(app_id); // since F2.6 this only takes DXVK out
            break;
        default: return Reject::Refused;
    }
    const GamesScreenModel after_screen = games_.Poll();
    const GameRow* after = row_of(after_screen);
    if (!after) return Reject::Refused;
    bool holds = false;
    switch (op) {
        case Op::ApplyEnginePreset: holds = after->status == GameStatus::Applied; break;
        case Op::RestoreGame: holds = !after->can_restore; break;
        case Op::ExcludeGame: holds = after->excluded; break;
        case Op::IncludeGame: holds = !after->excluded; break;
        case Op::RemoveDxvk: holds = !after->dxvk_installed; break;
        default: break;
    }
    return holds ? Reject::None : Reject::Refused;
}

Reject ControlSurface::Dispatch(const ipc::Request& request) {
    auto audit = [&](const char* what) {
        if (hooks_.audit) hooks_.audit(std::string("Orden de la GUI: ") + what);
    };
    const ipc::Payload& p = request.payload;
    const bool empty = std::holds_alternative<ipc::Empty>(p); // the orders with no arguments must carry none
    switch (request.op) {
        case Op::SetSetting: {
            const auto* a = std::get_if<ipc::SettingArgs>(&p);
            const char* id = a ? SettingText(a->id) : nullptr;
            if (!id) return Reject::Refused;
            settings_.Set(id, a->value);
            return Reject::None;
        }
        case Op::PurgeMemory:
            if (!empty || !hooks_.purge_now) return Reject::Refused;
            hooks_.purge_now();
            return Reject::None;
        case Op::IsolateBackground:
            if (!empty || !hooks_.isolate_background_now) return Reject::Refused;
            hooks_.isolate_background_now();
            return Reject::None;
        case Op::RestoreAffinity:
            if (!empty || !hooks_.restore_cpu_affinity) return Reject::Refused;
            hooks_.restore_cpu_affinity();
            return Reject::None;
        case Op::UndoOne: {
            const auto* a = std::get_if<ipc::JournalArgs>(&p);
            if (!a || !hooks_.undo_one) return Reject::Refused;
            return hooks_.undo_one(a->journal_id) ? Reject::None : Reject::Refused;
        }
        case Op::GiveBackAll: // dangerous: every change goes back. Needs its hook, and leaves a line in the audit log.
            if (!empty || !hooks_.give_back_all) return Reject::Refused;
            audit("GiveBackAll (devolver todo)");
            hooks_.give_back_all();
            return Reject::None;
        case Op::SetConfigNumber:
        case Op::SetConfigToggle:
        case Op::SetCategoryAction:
        case Op::FactoryResetConfig: return Config(request);
        case Op::EditException: {
            const auto* a = std::get_if<ipc::ExceptionArgs>(&p);
            return a ? EditException(*a) : Reject::Refused;
        }
        case Op::EditManualGame: {
            const auto* a = std::get_if<ipc::ManualGameArgs>(&p);
            return a ? EditManualGame(*a) : Reject::Refused;
        }
        case Op::SetGameInternalResolution: {
            const auto* a = std::get_if<ipc::GameResolutionArgs>(&p);
            return a ? SetGameResolution(*a) : Reject::Refused;
        }
        case Op::RescanGames: // no game: F6.4b gave it an empty payload
            if (!empty) return Reject::Refused;
            games_.Rescan();
            return Reject::None;
        case Op::ApplyEnginePreset:
        case Op::RestoreGame:
        case Op::ExcludeGame:
        case Op::IncludeGame:
        case Op::RemoveDxvk: {
            const auto* a = std::get_if<ipc::AppArgs>(&p);
            return a ? GameOrder(request.op, a->app_id) : Reject::Refused;
        }
        case Op::ResolvePendingJournal: {
            const auto* a = std::get_if<ipc::JournalChoiceArgs>(&p);
            if (!a || !hooks_.resolve_pending_journal) return Reject::Refused;
            return hooks_.resolve_pending_journal(a->choice) ? Reject::None : Reject::Refused;
        }
        case Op::AnswerRestorePointOffer: {
            const auto* a = std::get_if<ipc::FlagArgs>(&p);
            if (!a || !hooks_.answer_restore_point_offer) return Reject::Refused;
            return hooks_.answer_restore_point_offer(a->value) ? Reject::None : Reject::Refused;
        }
        case Op::ShutdownDaemon: { // dangerous: the daemon stops (value = revert_all). Needs its hook and an audit line.
            const auto* a = std::get_if<ipc::FlagArgs>(&p);
            if (!a || !hooks_.shutdown_daemon) return Reject::Refused;
            audit(a->value ? "ShutdownDaemon (devolver todo al salir)" : "ShutdownDaemon");
            hooks_.shutdown_daemon(a->value);
            return Reject::None;
        }
        default: return Reject::Refused; // the reads never get here
    }
}

// Numbers, toggles, categories and the factory reset: saved by ConfigActions, then config_ is read to see the value is there.
Reject ControlSurface::Config(const ipc::Request& request) {
    const ipc::Payload& p = request.payload;
    switch (request.op) {
        case Op::SetConfigNumber: {
            const auto* a = std::get_if<ipc::ConfigNumberArgs>(&p);
            const char* id = a ? NumberText(a->id) : nullptr;
            if (!id) return Reject::Refused;
            const std::string text = a->id == ipc::ConfigNumberId::PollInterval ? MsAsSeconds(a->value) : std::to_string(a->value);
            return Saved(config_actions_.SetNumber(id, text)) && NumberHolds(config_, a->id, a->value) ? Reject::None : Reject::Refused;
        }
        case Op::SetConfigToggle: {
            const auto* a = std::get_if<ipc::ConfigToggleArgs>(&p);
            const char* id = a ? ToggleText(a->id) : nullptr;
            if (!id) return Reject::Refused;
            return Saved(config_actions_.SetToggle(id, a->value)) && ToggleHolds(config_, a->id, a->value) ? Reject::None : Reject::Refused;
        }
        case Op::SetCategoryAction: {
            const auto* a = std::get_if<ipc::CategoryActionArgs>(&p);
            const char* id = a ? CategoryText(a->category) : nullptr;
            if (!id) return Reject::Refused;
            return Saved(config_actions_.SetCategoryAction(id, ActionNumber(a->action))) && CategoryValue(config_, a->category) == ToProcessAction(a->action)
                       ? Reject::None : Reject::Refused;
        }
        case Op::FactoryResetConfig: {
            if (!std::holds_alternative<ipc::Empty>(p)) return Reject::Refused;
            const app::AppConfig factory;
            const bool saved = Saved(config_actions_.Reset());
            const bool holds = config_.poll_interval_ms == factory.poll_interval_ms && config_.restrict_game_cpu_sets == factory.restrict_game_cpu_sets &&
                               config_.memory.min_free_ram_mb == factory.memory.min_free_ram_mb && config_.memory.min_standby_mb == factory.memory.min_standby_mb &&
                               config_.memory.cooldown_seconds == factory.memory.cooldown_seconds &&
                               config_.unreal_internal_resolution == factory.unreal_internal_resolution &&
                               config_.unreal_internal_resolution_per_game.empty() &&
                               config_.process_policy.heavy_work_as_game == factory.process_policy.heavy_work_as_game;
            return saved && holds ? Reject::None : Reject::Refused;
        }
        default: return Reject::Refused;
    }
}

} // namespace vegaflow::session
