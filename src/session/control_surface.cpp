#include "session/control_surface.hpp"

#include <algorithm>
#include <variant>

#include "ports/text_convert.hpp"
#include "session/programs_screen.hpp"

namespace vegaflow::session {

using ipc::Op;
using ipc::Reject;

namespace {

// How each action says "it worked" (read from gui_mode.cpp, which only shows the sentence on the status bar):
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

Reject FromSaved(const std::string& said) { return Saved(said) ? Reject::None : Reject::Refused; }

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

} // namespace

ControlSurface::ControlSurface(SettingsActions& settings, ConfigActions& config_actions, GameActions& games, const app::AppConfig& config,
                               const Clock& clock, ControlHooks hooks)
    : settings_(settings), config_actions_(config_actions), games_(games), config_(config), clock_(clock), hooks_(std::move(hooks)),
      last_refill_(clock.Now()) {}

// Token bucket: kRateBurst tokens, refilled kRateTokensPerSecond per second of the injected clock. A clock that goes back
// adds nothing. One token per write order, taken before anything else so a flood changes nothing.
bool ControlSurface::TakeToken() {
    const auto now = clock_.Now();
    if (now > last_refill_) {
        tokens_ = std::min(kRateBurst, tokens_ + std::chrono::duration<double>(now - last_refill_).count() * kRateTokensPerSecond);
        last_refill_ = now;
    }
    if (tokens_ < 1.0) return false;
    tokens_ -= 1.0;
    return true;
}

ipc::Response ControlSurface::Handle(const ipc::Request& request) {
    ipc::Response rsp;
    rsp.request_id = request.request_id;
    rsp.op = request.op;
    if (ipc::IsRead(request.op)) return rsp; // F6.3a-2 fills the body; reads are not rate limited
    const Reject why = TakeToken() ? Dispatch(request) : Reject::LimitReached;
    if (why != Reject::None) {
        rsp.ok = false;
        rsp.reason = why;
    }
    return rsp;
}

Reject ControlSurface::EditException(const ipc::ExceptionArgs& a) {
    const auto& list = config_.process_policy.exceptions;
    const bool exists = std::any_of(list.begin(), list.end(), [&](const ProcessExceptionEntry& e) { return SameExe(e.exe_name, a.exe_name); });
    if (a.remove) return FromSaved(config_actions_.RemoveException(a.exe_name));
    const int action = ActionNumber(a.action);
    if (exists) return FromSaved(config_actions_.SetExceptionAction(a.exe_name, action));
    if (list.size() >= kMaxExceptions) return Reject::LimitReached;
    if (!Saved(config_actions_.AddException(a.exe_name))) return Reject::Refused;
    if (a.action == ipc::Action::DoNotTouch) return Reject::None; // a new exception starts as "do not touch"
    if (Saved(config_actions_.SetExceptionAction(a.exe_name, action))) return Reject::None;
    config_actions_.RemoveException(a.exe_name); // the order is refused as a whole: take the half-made entry back
    return Reject::Refused;
}

Reject ControlSurface::EditManualGame(const ipc::ManualGameArgs& a) {
    if (a.remove) return FromSaved(config_actions_.RemoveManualGame(a.exe_name));
    const auto& list = config_.user_custom_game_exes;
    const bool exists = std::any_of(list.begin(), list.end(), [&](const std::wstring& e) { return SameExe(e, a.exe_name); });
    if (!exists && list.size() >= kMaxManualGames) return Reject::LimitReached;
    return FromSaved(config_actions_.AddManualGame(a.exe_name)); // a duplicate is refused by the action
}

Reject ControlSurface::GameOrder(Op op, uint32_t app_id) {
    if (op == Op::RescanGames) {
        games_.Rescan();
        return Reject::None;
    }
    const GamesScreenModel screen = games_.Poll();
    const auto it = std::find_if(screen.rows.begin(), screen.rows.end(), [&](const GameRow& r) { return r.app_id == app_id; });
    if (it == screen.rows.end()) return Reject::Refused; // not in the library
    switch (op) {
        case Op::ApplyEnginePreset:
            if (it->excluded) return Reject::Refused; // VegaFlow writes nothing for an excluded game
            games_.Apply(app_id);
            break;
        case Op::RestoreGame: games_.Restore(app_id); break;
        case Op::ExcludeGame: games_.Exclude(app_id); break;
        case Op::IncludeGame:
            if (!it->excluded) return Reject::Refused;
            games_.Include(app_id);
            break;
        case Op::RemoveDxvk:
            if (!it->can_dxvk) return Reject::Refused; // anti-cheat, no program, or no DXVK left to remove
            games_.ToggleDxvk(app_id); // since F2.6 this only takes DXVK out
            break;
        default: return Reject::Refused;
    }
    return Reject::None;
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
        case Op::SetConfigNumber: {
            const auto* a = std::get_if<ipc::ConfigNumberArgs>(&p);
            const char* id = a ? NumberText(a->id) : nullptr;
            if (!id) return Reject::Refused;
            const std::string text = a->id == ipc::ConfigNumberId::PollInterval ? MsAsSeconds(a->value) : std::to_string(a->value);
            return FromSaved(config_actions_.SetNumber(id, text));
        }
        case Op::SetConfigToggle: {
            const auto* a = std::get_if<ipc::ConfigToggleArgs>(&p);
            const char* id = a ? ToggleText(a->id) : nullptr;
            if (!id) return Reject::Refused;
            return FromSaved(config_actions_.SetToggle(id, a->value));
        }
        case Op::SetCategoryAction: {
            const auto* a = std::get_if<ipc::CategoryActionArgs>(&p);
            const char* id = a ? CategoryText(a->category) : nullptr;
            if (!id) return Reject::Refused;
            return FromSaved(config_actions_.SetCategoryAction(id, ActionNumber(a->action)));
        }
        case Op::EditException: {
            const auto* a = std::get_if<ipc::ExceptionArgs>(&p);
            return a ? EditException(*a) : Reject::Refused;
        }
        case Op::EditManualGame: {
            const auto* a = std::get_if<ipc::ManualGameArgs>(&p);
            return a ? EditManualGame(*a) : Reject::Refused;
        }
        case Op::RescanGames:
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
        case Op::FactoryResetConfig: return empty ? FromSaved(config_actions_.Reset()) : Reject::Refused;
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

} // namespace vegaflow::session
