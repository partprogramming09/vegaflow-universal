// Unit tests (F6.3a-2): the six reads return a real snapshot. Each model round-trips through Encode/Decode with a FULL
// sample (every field different from its default), compared field by field (a forgotten field shows up by name); every
// truncated prefix and 1000 seeded random buffers decode without crashing; forged counts do not allocate; the 64 KiB limit
// is exact; and ControlSurface answers each read with the real body, "not modified" for an unchanged history, and
// LimitReached when a model does not fit.

#include <chrono>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "model/ipc_protocol.hpp"
#include "ports/game_files.hpp"
#include "session/control_surface.hpp"
#include "session/settings_catalog.hpp"
#include "session/snapshots.hpp"
#include "fake_file_system.hpp"
#include "fake_tweak_controls.hpp"
#include "../test_support.hpp"

namespace vftest {

namespace {

namespace gs = vegaflow::session;
namespace ipc = vegaflow::ipc;
namespace sn = vegaflow::snapshot;
using vegaflow::StatusSnapshot;
using vegaflow::SteamGameEntry;

std::string Edge512() { std::string s; for (int i = 0; i < 256; ++i) s += "é"; return s; } // exactly 512 bytes

// ---- field-by-field comparators: return the name of the first field that differs, "" when equal ----
#define CMP(field) if (!(a.field == b.field)) return #field

std::string Diff(const StatusSnapshot& a, const StatusSnapshot& b) {
    CMP(is_elevated); CMP(cpu_summary); CMP(gpu_summary); CMP(physical_cores); CMP(logical_processors);
    CMP(cpu_sets); CMP(game_cpu_sets); CMP(background_cpu_sets);
    CMP(total_ram_mb); CMP(free_ram_mb); CMP(standby_ram_mb); CMP(modified_ram_mb); CMP(vram_local_used_mb); CMP(vram_local_budget_mb);
    CMP(last_purge_before_free_mb); CMP(last_purge_after_free_mb); CMP(last_trimmed_processes);
    CMP(noisy_bg_processes_count); CMP(isolated_bg_processes_count);
    CMP(mpo_disabled); CMP(mem_compression_enabled); CMP(has_amd_driver); CMP(has_power_mode); CMP(amd_shader_cache_forced);
    CMP(game_active); CMP(game_is_foreground); CMP(active_game_name); CMP(active_game_api); CMP(active_game_pid);
    CMP(ecoqos_processes_count); CMP(io_priority_active); CMP(directflip_active);
    CMP(daemon_private_ws_kb); CMP(last_action_status);
    CMP(running_steam_app_id); CMP(active_game_engine); CMP(has_steam_games);
    CMP(restrict_game_cpu_sets); CMP(mmcss_gaming_optimized); CMP(amd_dx11_uma_boost); CMP(win32_priority_separation); CMP(apu_gpu_priority_active);
    CMP(kernel_paging_shield_active); CMP(amd_tessellation_max);
    CMP(mmcss_task_active); CMP(apu_shadows_active); CMP(amd_vram_override_active); CMP(amd_vram_reported_mb);
    CMP(sandbox_violations); CMP(sandbox_guard_active);
    CMP(dxgi_pressure_ratio); CMP(dxgi_pressure_threshold); CMP(uma_guard_interventions); CMP(uma_guard_triggered_live);
    CMP(automatic); CMP(uma_guard_enabled);
    CMP(startup.unclean_journal_count); CMP(startup.safe_mode); CMP(startup.offer_restore_point); CMP(startup.config_warning);
    return "";
}

std::string Diff(const vegaflow::SettingsScreenModel& a, const vegaflow::SettingsScreenModel& b) {
    CMP(experimental_notice);
    if (a.families.size() != b.families.size()) return "families.size";
    for (size_t i = 0; i < a.families.size(); ++i) {
        const auto& x = a.families[i];
        const auto& y = b.families[i];
        if (x.family != y.family) return "family.family";
        if (x.title != y.title) return "family.title";
        if (x.scope != y.scope) return "family.scope";
        if (x.rows.size() != y.rows.size()) return "family.rows.size";
        for (size_t k = 0; k < x.rows.size(); ++k) {
            const auto& r = x.rows[k];
            const auto& s = y.rows[k];
            if (r.spec != s.spec) return "row.spec";
            if (r.on != s.on) return "row.on";
            if (r.evidence_label != s.evidence_label) return "row.evidence_label";
            if (r.tip != s.tip) return "row.tip";
            if (r.preview != s.preview) return "row.preview";
            if (r.discouraged != s.discouraged) return "row.discouraged";
            if (r.needs_confirm != s.needs_confirm) return "row.needs_confirm";
        }
    }
    return "";
}

std::string Diff(const gs::HistorySnapshot& a, const gs::HistorySnapshot& b) {
    CMP(revision); CMP(modified); CMP(model.empty_text);
    if (a.model.rows.size() != b.model.rows.size()) return "rows.size";
    for (size_t i = 0; i < a.model.rows.size(); ++i) {
        const auto& x = a.model.rows[i];
        const auto& y = b.model.rows[i];
        if (x.id != y.id) return "row.id";
        if (x.when != y.when) return "row.when";
        if (x.what != y.what) return "row.what";
        if (x.before != y.before) return "row.before";
        if (x.after != y.after) return "row.after";
        if (x.state != y.state) return "row.state";
        if (x.can_undo != y.can_undo) return "row.can_undo";
        if (x.manual_hint != y.manual_hint) return "row.manual_hint";
    }
    return "";
}

std::string Diff(const gs::ConfigScreenModel& a, const gs::ConfigScreenModel& b) {
    if (a.groups.size() != b.groups.size()) return "groups.size";
    for (size_t i = 0; i < a.groups.size(); ++i) {
        const auto& x = a.groups[i];
        const auto& y = b.groups[i];
        if (x.title != y.title) return "group.title";
        if (x.note != y.note) return "group.note";
        if (x.rows.size() != y.rows.size()) return "group.rows.size";
        for (size_t k = 0; k < x.rows.size(); ++k) {
            const auto& r = x.rows[k];
            const auto& s = y.rows[k];
            if (r.id != s.id) return "row.id";
            if (r.kind != s.kind) return "row.kind";
            if (r.name != s.name) return "row.name";
            if (r.help != s.help) return "row.help";
            if (r.value != s.value) return "row.value";
            if (r.unit != s.unit) return "row.unit";
            if (r.on != s.on) return "row.on";
            if (r.chip != s.chip) return "row.chip";
            if (r.applies_live != s.applies_live) return "row.applies_live";
        }
    }
    return "";
}

std::string Diff(const gs::ProgramsScreenModel& a, const gs::ProgramsScreenModel& b) {
    CMP(no_exceptions_text); CMP(no_games_text); CMP(games);
    if (a.categories.size() != b.categories.size()) return "categories.size";
    for (size_t i = 0; i < a.categories.size(); ++i) {
        if (a.categories[i].id != b.categories[i].id) return "category.id";
        if (a.categories[i].title != b.categories[i].title) return "category.title";
        if (a.categories[i].apps != b.categories[i].apps) return "category.apps";
        if (a.categories[i].action != b.categories[i].action) return "category.action";
    }
    if (a.exceptions.size() != b.exceptions.size()) return "exceptions.size";
    for (size_t i = 0; i < a.exceptions.size(); ++i) {
        if (a.exceptions[i].exe != b.exceptions[i].exe) return "exception.exe";
        if (a.exceptions[i].action != b.exceptions[i].action) return "exception.action";
    }
    return "";
}

std::string Diff(const gs::GamesScreenModel& a, const gs::GamesScreenModel& b) {
    CMP(empty_text);
    if (a.rows.size() != b.rows.size()) return "rows.size";
    for (size_t i = 0; i < a.rows.size(); ++i) {
        const auto& x = a.rows[i];
        const auto& y = b.rows[i];
        if (x.app_id != y.app_id) return "row.app_id";
        if (x.name != y.name) return "row.name";
        if (x.engine != y.engine) return "row.engine";
        if (x.status != y.status) return "row.status";
        if (x.exe != y.exe) return "row.exe";
        if (x.detail != y.detail) return "row.detail";
        if (x.file_hint != y.file_hint) return "row.file_hint";
        if (x.backup_hint != y.backup_hint) return "row.backup_hint";
        if (x.changes != y.changes) return "row.changes";
        if (x.excluded != y.excluded) return "row.excluded";
        if (x.can_apply != y.can_apply) return "row.can_apply";
        if (x.can_restore != y.can_restore) return "row.can_restore";
        if (x.dxvk_installed != y.dxvk_installed) return "row.dxvk_installed";
        if (x.can_dxvk != y.can_dxvk) return "row.can_dxvk";
        if (x.dxvk_hint != y.dxvk_hint) return "row.dxvk_hint";
    }
    return "";
}
#undef CMP

// ---- full samples: every field differs from its default ----
StatusSnapshot FullStatus() {
    StatusSnapshot s;
    s.is_elevated = true; s.cpu_summary = "Ryzen 5 4600H ñ"; s.gpu_summary = Edge512(); s.physical_cores = 6; s.logical_processors = 12;
    s.cpu_sets = {{1, 2, 3}, {4, 5, 6}, {7, 8, 9}};
    s.game_cpu_sets = {10, 11}; s.background_cpu_sets = {12};
    s.total_ram_mb = 16000; s.free_ram_mb = 5000; s.standby_ram_mb = 3000; s.modified_ram_mb = 200; s.vram_local_used_mb = 1500; s.vram_local_budget_mb = 4096;
    s.last_purge_before_free_mb = 4000; s.last_purge_after_free_mb = 6000; s.last_trimmed_processes = 17;
    s.noisy_bg_processes_count = 9; s.isolated_bg_processes_count = 8;
    s.mpo_disabled = true; s.mem_compression_enabled = true; s.has_amd_driver = true; s.has_power_mode = true; s.amd_shader_cache_forced = true;
    s.game_active = true; s.game_is_foreground = true; s.active_game_name = "Árbol de Fuego"; s.active_game_api = "DX11"; s.active_game_pid = 4242;
    s.ecoqos_processes_count = 5; s.io_priority_active = true; s.directflip_active = true;
    s.daemon_private_ws_kb = 12345; s.last_action_status = "Hecho ✓";
    s.running_steam_app_id = 730; s.active_game_engine = "Unity"; s.has_steam_games = true;
    s.restrict_game_cpu_sets = true; s.mmcss_gaming_optimized = true; s.amd_dx11_uma_boost = true; s.win32_priority_separation = 38; s.apu_gpu_priority_active = true;
    s.kernel_paging_shield_active = true; s.amd_tessellation_max = 8;
    s.mmcss_task_active = true; s.apu_shadows_active = true; s.amd_vram_override_active = true; s.amd_vram_reported_mb = 4096;
    s.sandbox_violations = 7; s.sandbox_guard_active = false;
    s.dxgi_pressure_ratio = 0.123456; s.dxgi_pressure_threshold = 0.75; s.uma_guard_interventions = 3; s.uma_guard_triggered_live = true;
    s.automatic = false; s.uma_guard_enabled = false;
    s.startup = {2, true, true, "config.json: valor fuera de rango"};
    return s;
}

vegaflow::SettingsScreenModel FullSettings(size_t families, size_t rows) {
    const auto& cat = vegaflow::SettingsCatalog();
    vegaflow::SettingsScreenModel m;
    m.experimental_notice = true;
    for (size_t f = 0; f < families; ++f) {
        vegaflow::SettingsFamilyModel fam;
        fam.family = static_cast<vegaflow::SettingFamily>(f % 3);
        fam.title = "Familia ñ" + std::to_string(f); fam.scope = Edge512();
        for (size_t r = 0; r < rows; ++r) {
            vegaflow::SettingRow row;
            row.spec = &cat[r % cat.size()];
            row.on = true; row.evidence_label = "Recomendado"; row.tip = "Qué cambia: ñ" + std::to_string(r); row.preview = Edge512();
            row.discouraged = true; row.needs_confirm = true;
            fam.rows.push_back(row);
        }
        m.families.push_back(fam);
    }
    return m;
}

gs::HistorySnapshot FullHistory(size_t rows) {
    gs::HistorySnapshot h;
    h.revision = 0x1122334455ull; h.modified = true; h.model.empty_text = "Sin cambios";
    for (size_t i = 0; i < rows; ++i) {
        gs::HistoryRow r;
        r.id = 100 + i; r.when = "2026-11-29 10:0" + std::to_string(i % 10); r.what = Edge512(); r.before = "antes ñ"; r.after = "después";
        r.state = "Falló"; r.can_undo = true; r.manual_hint = "arréglalo a mano";
        h.model.rows.push_back(r);
    }
    return h;
}

gs::ConfigScreenModel FullConfig(size_t groups, size_t rows) {
    gs::ConfigScreenModel m;
    for (size_t g = 0; g < groups; ++g) {
        gs::ConfigGroup grp;
        grp.title = "Grupo ñ" + std::to_string(g); grp.note = Edge512();
        for (size_t r = 0; r < rows; ++r) {
            gs::ConfigRow row;
            row.id = "poll_interval"; row.kind = gs::ConfigRowKind::Toggle; row.name = "Nombre"; row.help = "Ayuda ñ"; row.value = "1,5"; row.unit = "segundos";
            row.on = true; row.chip = "No recomendado"; row.applies_live = false;
            grp.rows.push_back(row);
        }
        m.groups.push_back(grp);
    }
    return m;
}

gs::ProgramsScreenModel FullPrograms(size_t n) {
    gs::ProgramsScreenModel m;
    m.no_exceptions_text = "Sin excepciones"; m.no_games_text = Edge512();
    for (size_t i = 0; i < n; ++i) {
        m.categories.push_back({"music", "Música ñ", "Spotify, otros", vegaflow::ProcessAction::BoostAsGame});
        m.exceptions.push_back({"prog" + std::to_string(i) + ".exe", vegaflow::ProcessAction::Throttle});
        m.games.push_back("juego" + std::to_string(i) + ".exe");
    }
    return m;
}

gs::GamesScreenModel FullGames(size_t n, size_t changes) {
    gs::GamesScreenModel m;
    m.empty_text = "Sin juegos ñ";
    for (size_t i = 0; i < n; ++i) {
        gs::GameRow r;
        r.app_id = 1000 + static_cast<uint32_t>(i); r.name = "Juego ñ" + std::to_string(i); r.engine = "Unity"; r.status = gs::GameStatus::Excluded;
        r.exe = "Game.exe"; r.detail = Edge512(); r.file_hint = "Engine.ini"; r.backup_hint = "Engine.ini.vegaflow.bak";
        for (size_t c = 0; c < changes; ++c) r.changes.push_back("clave" + std::to_string(c) + "=valor");
        r.excluded = true; r.can_apply = true; r.can_restore = true; r.dxvk_installed = true; r.can_dxvk = true; r.dxvk_hint = "Quita DXVK";
        m.rows.push_back(r);
    }
    return m;
}

// ---- generic round-trip / truncation helpers over a pair of Encode/Decode ----
template <typename Model, typename Enc, typename Dec>
void RoundTrip(const char* label, const Model& m, Enc enc, Dec dec, std::string& failures) {
    const auto body = enc(m);
    if (!body) { failures += std::string(label) + ": encode refused; "; return; }
    if (body->empty() || (*body)[0] != sn::kSnapshotVersion) failures += std::string(label) + ": first byte is not the version; ";
    if (body->size() > gs::kMaxBodyBytes) failures += std::string(label) + ": body over the limit; ";
    const auto got = dec(*body);
    if (got.reason != sn::ReadError::None) { failures += std::string(label) + ": decode failed; "; return; }
    const std::string d = Diff(m, got.model);
    if (!d.empty()) failures += std::string(label) + ": field lost or changed: " + d + "; ";
    // Every truncated prefix is refused and never crashes.
    for (size_t n = 0; n < body->size(); ++n) {
        const std::vector<uint8_t> p(body->begin(), body->begin() + static_cast<std::ptrdiff_t>(n));
        if (dec(p).reason == sn::ReadError::None) { failures += std::string(label) + ": prefix " + std::to_string(n) + " accepted; "; break; }
    }
    // A byte too many is TrailingBytes; a different first byte is UnknownVersion.
    auto extra = *body; extra.push_back(0);
    if (dec(extra).reason != sn::ReadError::TrailingBytes) failures += std::string(label) + ": trailing byte not refused; ";
    auto ver = *body; ver[0] = 2;
    if (dec(ver).reason != sn::ReadError::UnknownVersion) failures += std::string(label) + ": version 2 accepted; ";
}

// ---- a rig with the real actions, to drive ControlSurface ----
class FakeGameFiles final : public vegaflow::GameFiles {
public:
    vegaflow::EngineOptimizationReport ApplyEngineUmaPreset(const SteamGameEntry&, const vegaflow::ApuOptimizationPolicy&, uint32_t, bool) override { return {}; }
    vegaflow::EngineOptimizationReport RestoreEngineOriginalConfig(const SteamGameEntry&, bool) override { return {}; }
    bool RemoveDxvk(const std::wstring&, bool, std::string*) override { return true; }
};
class FakeClock final : public vegaflow::Clock {
public:
    std::chrono::steady_clock::time_point now = std::chrono::steady_clock::time_point{} + std::chrono::hours(1);
    std::chrono::steady_clock::time_point Now() const override { return now; }
};

struct Rig {
    FakeTweakControls sys;
    FakeGameFiles files;
    FakeFileSystem fs;
    FakeClock clock;
    std::unique_ptr<vegaflow::app::ConfigStore> store;
    vegaflow::app::AppConfig config;
    std::vector<SteamGameEntry> games;
    std::unique_ptr<gs::SettingsActions> settings;
    std::unique_ptr<gs::ConfigActions> config_actions;
    std::unique_ptr<gs::GameActions> game_actions;
    std::unique_ptr<gs::ControlSurface> surface;

    explicit Rig(gs::ReadSources sources) {
        store = std::make_unique<vegaflow::app::ConfigStore>(fs, L"C:\\VegaFlow\\config.json", true);
        config = store->Load();
        vegaflow::ApuOptimizationPolicy policy{};
        auto log = [](const std::string&) {};
        settings = std::make_unique<gs::SettingsActions>(gs::SettingsActionsDeps{sys, policy, nullptr, log, [](bool) { return std::string("ok"); }});
        config_actions = std::make_unique<gs::ConfigActions>(config, *store, games, log);
        game_actions = std::make_unique<gs::GameActions>(gs::GameActionsDeps{
            files, config, *store, games, policy, [this]() { return games; }, [](const SteamGameEntry& g) { return g; }, log});
        surface = std::make_unique<gs::ControlSurface>(*settings, *config_actions, *game_actions, config, clock, gs::ControlHooks{}, std::move(sources));
    }
    ipc::Response Do(ipc::Op op, ipc::Payload p = ipc::Empty{}) { return surface->Handle(ipc::Request{5, op, std::move(p)}); }
};

// A games model of `n` small rows plus one tuning row whose padding makes the encoded body exactly `target` bytes.
gs::GamesScreenModel GamesOfSize(size_t target, size_t* exact_pad_out) {
    auto make = [](size_t n, size_t pad) {
        gs::GamesScreenModel m;
        for (size_t i = 0; i < n; ++i) {
            gs::GameRow r;
            r.app_id = static_cast<uint32_t>(i + 1); r.name = std::string(150, 'a'); r.detail = std::string(150, 'b');
            m.rows.push_back(r);
        }
        gs::GameRow t;
        t.app_id = 99999;
        std::string* fields[] = {&t.name, &t.engine, &t.exe, &t.detail, &t.file_hint, &t.backup_hint, &t.dxvk_hint};
        for (auto* f : fields) { const size_t take = std::min<size_t>(512, pad); f->assign(take, 'p'); pad -= take; }
        m.rows.push_back(t);
        return m;
    };
    size_t n = 1;
    while (gs::EncodeGames(make(n + 1, 0))) ++n; // largest n that still fits with the tuning row empty
    const auto base = gs::EncodeGames(make(n, 0));
    const size_t pad = target - base->size();
    *exact_pad_out = pad;
    return make(n, pad);
}

uint32_t Lcg(uint32_t& s) { s = s * 1664525u + 1013904223u; return s >> 8; }

} // namespace

void Test176() {
    std::string failures;
    // 1. Round-trip with full samples and lists of 0, 1 and N rows; prefixes, trailing byte and version checked inside.
    RoundTrip("status", FullStatus(), gs::EncodeStatus, gs::DecodeStatus, failures);
    {
        StatusSnapshot empty_lists = FullStatus();
        empty_lists.cpu_sets.clear(); empty_lists.game_cpu_sets.clear(); empty_lists.background_cpu_sets.clear();
        RoundTrip("status/empty lists", empty_lists, gs::EncodeStatus, gs::DecodeStatus, failures);
        RoundTrip("status/default", StatusSnapshot{}, gs::EncodeStatus, gs::DecodeStatus, failures);
    }
    for (size_t n : {size_t{0}, size_t{1}, size_t{5}}) {
        RoundTrip(("settings/" + std::to_string(n)).c_str(), FullSettings(n, n), gs::EncodeSettings, gs::DecodeSettings, failures);
        RoundTrip(("history/" + std::to_string(n)).c_str(), FullHistory(n), gs::EncodeHistory, gs::DecodeHistory, failures);
        RoundTrip(("config/" + std::to_string(n)).c_str(), FullConfig(n, n), gs::EncodeConfig, gs::DecodeConfig, failures);
        RoundTrip(("programs/" + std::to_string(n)).c_str(), FullPrograms(n), gs::EncodePrograms, gs::DecodePrograms, failures);
        RoundTrip(("games/" + std::to_string(n)).c_str(), FullGames(n, n), gs::EncodeGames, gs::DecodeGames, failures);
    }
    // Not-modified history: only the header, and it decodes back as such.
    {
        gs::HistorySnapshot h; h.revision = 42; h.modified = false;
        const auto b = gs::EncodeHistory(h);
        const auto d = b ? gs::DecodeHistory(*b) : gs::Decoded<gs::HistorySnapshot>{sn::ReadError::Truncated, {}};
        if (!b || b->size() != 10 || d.reason != sn::ReadError::None || d.model.modified || d.model.revision != 42 || !d.model.model.rows.empty())
            failures += "history not-modified header; ";
    }
    // 2. Text over 512 bytes is clipped at a character boundary, not refused; invalid bytes are dropped.
    {
        gs::GamesScreenModel m = FullGames(1, 0);
        m.rows[0].detail = Edge512() + "ñ" + "tail";
        m.rows[0].name = std::string("a\0b\xC3", 4);
        const auto b = gs::EncodeGames(m);
        const auto d = b ? gs::DecodeGames(*b) : gs::Decoded<gs::GamesScreenModel>{sn::ReadError::Truncated, {}};
        if (!b || d.reason != sn::ReadError::None || d.model.rows[0].detail != Edge512() || d.model.rows[0].name != "ab") failures += "clip long and invalid text; ";
    }
    // 3. A list over its cap is refused by Encode (nothing partial): games, history is trimmed instead.
    {
        if (gs::EncodeGames(FullGames(gs::kMaxGameRows + 1, 0))) failures += "games over the row cap encoded; ";
        if (gs::EncodeConfig(FullConfig(gs::kMaxConfigGroups + 1, 0))) failures += "config over the group cap encoded; ";
        if (gs::EncodePrograms(FullPrograms(gs::kMaxProgramCategories + 1))) failures += "programs over the category cap encoded; ";
        gs::HistorySnapshot big = FullHistory(gs::kMaxHistoryRows + 30); // more than the cap and too big for one response
        const auto b = gs::EncodeHistory(big);
        const auto d = b ? gs::DecodeHistory(*b) : gs::Decoded<gs::HistorySnapshot>{sn::ReadError::Truncated, {}};
        if (!b || b->size() > gs::kMaxBodyBytes || d.reason != sn::ReadError::None || d.model.model.rows.empty() ||
            d.model.model.rows.size() > gs::kMaxHistoryRows || d.model.model.rows[0].id != 100) // newest first: the first rows are kept
            failures += "history trimmed to the newest rows that fit; ";
    }
    // 4. Forged list counts with a few bytes: refused as TooMany, nothing reserved.
    {
        const std::vector<uint8_t> huge = {1, 0xF0, 0xFF, 0xFF, 0x7F, 0, 0, 0, 0};
        if (gs::DecodeGames(huge).reason != sn::ReadError::TooMany) failures += "games forged count; ";
        if (gs::DecodeConfig(huge).reason != sn::ReadError::TooMany) failures += "config forged count; ";
        if (gs::DecodePrograms(huge).reason != sn::ReadError::TooMany) failures += "programs forged count; ";
        std::vector<uint8_t> hist = {1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xF0, 0xFF, 0xFF, 0x7F};
        if (gs::DecodeHistory(hist).reason != sn::ReadError::TooMany) failures += "history forged count; ";
        std::vector<uint8_t> set = {1, 0, 0xF0, 0xFF, 0xFF, 0x7F};
        if (gs::DecodeSettings(set).reason != sn::ReadError::TooMany) failures += "settings forged count; ";
    }
    // 5. A setting id the client's catalog does not know is refused, not invented.
    {
        auto m = FullSettings(1, 1);
        auto b = gs::EncodeSettings(m);
        if (b) {
            // The id text appears once in the body; corrupt its first letter.
            const std::string id = m.families[0].rows[0].spec->id;
            for (size_t i = 0; i + id.size() <= b->size(); ++i) {
                if (std::string(b->begin() + static_cast<std::ptrdiff_t>(i), b->begin() + static_cast<std::ptrdiff_t>(i + id.size())) == id) { (*b)[i] = 'Z'; break; }
            }
            if (gs::DecodeSettings(*b).reason != sn::ReadError::BadValue) failures += "unknown setting id; ";
        } else failures += "settings encode; ";
    }
    // 6. 1000 seeded random buffers, half starting with the right version: no crash, a closed reason or a decoded model.
    {
        uint32_t seed = 20261129;
        int accepted = 0;
        for (int i = 0; i < 1000; ++i) {
            std::vector<uint8_t> b(Lcg(seed) % 96);
            for (auto& x : b) x = static_cast<uint8_t>(Lcg(seed));
            if (!b.empty() && (i % 2 == 0)) b[0] = 1;
            const sn::ReadError e[] = {gs::DecodeStatus(b).reason, gs::DecodeSettings(b).reason, gs::DecodeHistory(b).reason,
                                       gs::DecodeConfig(b).reason, gs::DecodePrograms(b).reason, gs::DecodeGames(b).reason};
            for (auto r : e) accepted += r == sn::ReadError::None ? 1 : 0;
        }
        (void)accepted; // reaching here without a crash is the check; random bytes rarely form a valid body
    }
    // 7. The 64 KiB limit is exact: 65535 body bytes (the status byte takes the 65536th) pass, one more does not.
    {
        size_t pad = 0;
        const auto fits = GamesOfSize(gs::kMaxBodyBytes, &pad);
        const auto b = gs::EncodeGames(fits);
        if (!b || b->size() != gs::kMaxBodyBytes) failures += "exact-size body not encoded (size " + std::to_string(b ? b->size() : 0) + "); ";
        else if (!ipc::EncodeResponse(ipc::Response{1, ipc::Op::GetGames, true, ipc::Reject::None, *b})) failures += "exact-size body is not a valid response; ";
        auto over = fits;
        over.rows.back().backup_hint += "x";
        if (pad + 1 <= 7 * 512 && gs::EncodeGames(over)) failures += "one byte over the limit was encoded; ";
    }
    // 8. ControlSurface: each read carries the real body; null source = Refused; history unchanged = header only;
    //    a model that does not fit = LimitReached; reads still spend the read bucket.
    {
        int history_since = -1;
        gs::ReadSources src;
        src.status = [] { return FullStatus(); };
        src.settings = [] { return FullSettings(2, 2); };
        src.history = [&](uint64_t since) { history_since = static_cast<int>(since); gs::HistorySnapshot h = FullHistory(3); h.revision = 42; return h; };
        src.config = [] { return FullConfig(2, 2); };
        src.programs = [] { return FullPrograms(2); };
        src.games = [] { return FullGames(3, 2); };
        Rig r(src);
        struct { ipc::Op op; std::function<std::string(const std::vector<uint8_t>&)> check; } reads[] = {
            {ipc::Op::GetStatus, [](const auto& b) { auto d = gs::DecodeStatus(b); return d.reason == sn::ReadError::None ? Diff(FullStatus(), d.model) : "decode"; }},
            {ipc::Op::GetSettings, [](const auto& b) { auto d = gs::DecodeSettings(b); return d.reason == sn::ReadError::None ? Diff(FullSettings(2, 2), d.model) : "decode"; }},
            {ipc::Op::GetConfig, [](const auto& b) { auto d = gs::DecodeConfig(b); return d.reason == sn::ReadError::None ? Diff(FullConfig(2, 2), d.model) : "decode"; }},
            {ipc::Op::GetPrograms, [](const auto& b) { auto d = gs::DecodePrograms(b); return d.reason == sn::ReadError::None ? Diff(FullPrograms(2), d.model) : "decode"; }},
            {ipc::Op::GetGames, [](const auto& b) { auto d = gs::DecodeGames(b); return d.reason == sn::ReadError::None ? Diff(FullGames(3, 2), d.model) : "decode"; }},
        };
        for (auto& row : reads) {
            const auto rsp = r.Do(row.op);
            if (!rsp.ok || rsp.op != row.op || rsp.request_id != 5 || rsp.body.empty() || !row.check(rsp.body).empty()) failures += "read " + std::to_string(static_cast<int>(row.op)) + " body; ";
        }
        const auto h1 = r.Do(ipc::Op::GetHistory, ipc::HistoryArgs{7});
        const auto d1 = gs::DecodeHistory(h1.body);
        if (!h1.ok || history_since != 7 || !d1.model.modified || d1.model.model.rows.size() != 3 || d1.model.revision != 42) failures += "history changed; ";
        const auto h2 = r.Do(ipc::Op::GetHistory, ipc::HistoryArgs{42});
        const auto d2 = gs::DecodeHistory(h2.body);
        if (!h2.ok || h2.body.size() != 10 || d2.model.modified || d2.model.revision != 42) failures += "history not modified; ";
        const auto h3 = r.Do(ipc::Op::GetHistory, ipc::HistoryArgs{0});
        if (!h3.ok || !gs::DecodeHistory(h3.body).model.modified) failures += "history since 0 is always sent in full; ";
    }
    {
        Rig none(gs::ReadSources{});
        for (ipc::Op op : {ipc::Op::GetStatus, ipc::Op::GetSettings, ipc::Op::GetHistory, ipc::Op::GetConfig, ipc::Op::GetPrograms, ipc::Op::GetGames}) {
            const auto rsp = none.Do(op, op == ipc::Op::GetHistory ? ipc::Payload{ipc::HistoryArgs{1}} : ipc::Payload{ipc::Empty{}});
            if (rsp.ok || rsp.reason != ipc::Reject::Refused || !rsp.body.empty()) failures += "null source not refused; ";
        }
        // A null source still spends the read bucket (burst 40).
        int refused = 0;
        for (int i = 0; i < 45; ++i) { const auto rsp = none.Do(ipc::Op::GetStatus); refused += rsp.reason == ipc::Reject::LimitReached ? 1 : 0; }
        if (refused == 0) failures += "refused reads do not spend the bucket; ";
    }
    {
        size_t pad = 0;
        auto exact = GamesOfSize(gs::kMaxBodyBytes, &pad);
        auto over = exact;
        over.rows.back().backup_hint += "x";
        gs::ReadSources src;
        bool use_over = false;
        src.games = [&] { return use_over ? over : exact; };
        src.status = [] { return FullStatus(); };
        Rig r(src);
        const auto ok = r.Do(ipc::Op::GetGames);
        use_over = true;
        const auto big = r.Do(ipc::Op::GetGames);
        if (!ok.ok || ok.body.size() != gs::kMaxBodyBytes) failures += "ControlSurface exact-size body; ";
        if (big.ok || big.reason != ipc::Reject::LimitReached || !big.body.empty()) failures += "ControlSurface oversize body is LimitReached; ";
        // Reads spend the bucket: 40 ok, then LimitReached.
        Rig r2(src);
        int ok_n = 0;
        for (int i = 0; i < 40; ++i) ok_n += r2.Do(ipc::Op::GetStatus).ok ? 1 : 0;
        if (ok_n != 40 || r2.Do(ipc::Op::GetStatus).reason != ipc::Reject::LimitReached) failures += "reads bucket; ";
    }
    // 9. Regression (review): every list accepts N elements with ALL fields empty/zero, N = 0, 1, 2, 5 and its maximum. The
    //    per-element minimum comes from the encoder, so a list of the smallest possible rows must round-trip.
    {
        auto light = [&](const char* label, auto model, auto enc, auto dec) {
            const auto b = enc(model);
            if (!b) { failures += std::string(label) + ": encode refused; "; return; }
            const auto d = dec(*b);
            if (d.reason != sn::ReadError::None) { failures += std::string(label) + ": decode reason " + std::to_string(static_cast<int>(d.reason)) + "; "; return; }
            const std::string diff = Diff(model, d.model);
            if (!diff.empty()) failures += std::string(label) + ": differs in " + diff + "; ";
        };
        const auto& cat = vegaflow::SettingsCatalog();
        auto tag = [](const char* what, size_t n) { return std::string(what) + "/" + std::to_string(n); };
        for (size_t n : {size_t{0}, size_t{1}, size_t{2}, size_t{5}, gs::kMaxCpuSets}) {
            StatusSnapshot a; a.cpu_sets.assign(n, {}); light(tag("status.cpu_sets", n).c_str(), a, gs::EncodeStatus, gs::DecodeStatus);
            StatusSnapshot b; b.game_cpu_sets.assign(n, 0); light(tag("status.game_cpu_sets", n).c_str(), b, gs::EncodeStatus, gs::DecodeStatus);
            StatusSnapshot c; c.background_cpu_sets.assign(n, 0); light(tag("status.background_cpu_sets", n).c_str(), c, gs::EncodeStatus, gs::DecodeStatus);
        }
        for (size_t n : {size_t{0}, size_t{1}, size_t{2}, size_t{5}, gs::kMaxSettingFamilies}) {
            vegaflow::SettingsScreenModel m; m.families.assign(n, {});
            light(tag("settings.families", n).c_str(), m, gs::EncodeSettings, gs::DecodeSettings);
        }
        for (size_t n : {size_t{0}, size_t{1}, size_t{2}, size_t{5}, gs::kMaxSettingRows}) {
            vegaflow::SettingsScreenModel m; m.families.assign(1, {});
            vegaflow::SettingRow row; row.spec = &cat[0];
            m.families[0].rows.assign(n, row);
            light(tag("settings.rows", n).c_str(), m, gs::EncodeSettings, gs::DecodeSettings);
        }
        for (size_t n : {size_t{0}, size_t{1}, size_t{2}, size_t{5}, gs::kMaxHistoryRows}) {
            gs::HistorySnapshot h; h.model.rows.assign(n, {});
            light(tag("history.rows", n).c_str(), h, gs::EncodeHistory, gs::DecodeHistory);
        }
        for (size_t n : {size_t{0}, size_t{1}, size_t{2}, size_t{5}, gs::kMaxConfigGroups}) {
            gs::ConfigScreenModel m; m.groups.assign(n, {});
            light(tag("config.groups", n).c_str(), m, gs::EncodeConfig, gs::DecodeConfig);
        }
        for (size_t n : {size_t{0}, size_t{1}, size_t{2}, size_t{5}, gs::kMaxConfigRows}) {
            gs::ConfigScreenModel m; m.groups.assign(1, {}); m.groups[0].rows.assign(n, {});
            light(tag("config.rows", n).c_str(), m, gs::EncodeConfig, gs::DecodeConfig);
        }
        for (size_t n : {size_t{0}, size_t{1}, size_t{2}, size_t{5}, gs::kMaxProgramCategories}) {
            gs::ProgramsScreenModel m; m.categories.assign(n, {});
            light(tag("programs.categories", n).c_str(), m, gs::EncodePrograms, gs::DecodePrograms);
        }
        for (size_t n : {size_t{0}, size_t{1}, size_t{2}, size_t{5}, gs::kMaxProgramExceptions}) {
            gs::ProgramsScreenModel m; m.exceptions.assign(n, {});
            light(tag("programs.exceptions", n).c_str(), m, gs::EncodePrograms, gs::DecodePrograms);
        }
        for (size_t n : {size_t{0}, size_t{1}, size_t{2}, size_t{5}, gs::kMaxProgramGames}) {
            gs::ProgramsScreenModel m; m.games.assign(n, std::string());
            light(tag("programs.games", n).c_str(), m, gs::EncodePrograms, gs::DecodePrograms);
        }
        for (size_t n : {size_t{0}, size_t{1}, size_t{2}, size_t{5}, gs::kMaxGameRows}) {
            gs::GamesScreenModel m; m.rows.assign(n, {});
            light(tag("games.rows", n).c_str(), m, gs::EncodeGames, gs::DecodeGames);
        }
        for (size_t n : {size_t{0}, size_t{1}, size_t{2}, size_t{5}, gs::kMaxGameChanges}) {
            gs::GamesScreenModel m; m.rows.assign(1, {}); m.rows[0].changes.assign(n, std::string());
            light(tag("games.changes", n).c_str(), m, gs::EncodeGames, gs::DecodeGames);
        }
    }
    // 10. Review: a settings row with no catalog entry is a configuration error (Refused), not a size problem; reads with a
    //     payload other than Empty (built by hand, the decoder would not let it through) are Refused.
    {
        gs::ReadSources src;
        src.settings = [] { auto m = FullSettings(1, 1); m.families[0].rows[0].spec = nullptr; return m; };
        src.status = [] { return FullStatus(); };
        src.config = [] { return FullConfig(1, 1); };
        src.programs = [] { return FullPrograms(1); };
        src.games = [] { return FullGames(1, 0); };
        src.history = [](uint64_t) { return FullHistory(1); };
        Rig r(src);
        const auto bad = r.Do(ipc::Op::GetSettings);
        if (bad.ok || bad.reason != ipc::Reject::Refused || !bad.body.empty()) failures += "null setting spec is Refused; ";
        for (ipc::Op op : {ipc::Op::GetStatus, ipc::Op::GetSettings, ipc::Op::GetConfig, ipc::Op::GetPrograms, ipc::Op::GetGames}) {
            const auto rsp = r.Do(op, ipc::JournalArgs{3});
            if (rsp.ok || rsp.reason != ipc::Reject::Refused || !rsp.body.empty()) failures += "read with args is Refused (op " + std::to_string(static_cast<int>(op)) + "); ";
        }
        const auto h = r.Do(ipc::Op::GetHistory, ipc::Empty{});
        if (h.ok || h.reason != ipc::Reject::Refused) failures += "history without args is Refused; ";
    }
    RecordResult(failures.empty(), "Test 176: the six reads encode and decode a full snapshot field by field, refuse bad bytes and respect 64 KiB", failures);
}

} // namespace vftest
