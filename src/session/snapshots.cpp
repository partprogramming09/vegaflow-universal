#include "session/snapshots.hpp"

#include <cmath>
#include <limits>
#include <utility>

#include "session/settings_catalog.hpp"

namespace vegaflow::session {

using snapshot::Clip;
using snapshot::ReadError;
using snapshot::Reader;
using snapshot::Writer;

namespace {

void Text(Writer& w, const std::string& s) { w.Str(Clip(s)); }

// Closes a body: nullopt when anything was refused by the writer or the body does not fit one response.
Body Finish(Writer& w) {
    if (w.failed() || w.size() > kMaxBodyBytes) return std::nullopt;
    return w.Take();
}

uint32_t ToPpm(double v) {
    if (!(v > 0.0)) return 0; // also NaN
    const double ppm = std::round(v * 1e6);
    return ppm >= static_cast<double>(std::numeric_limits<uint32_t>::max()) ? std::numeric_limits<uint32_t>::max() : static_cast<uint32_t>(ppm);
}

// The smallest an element can be on the wire, MEASURED from the same writer the encoder uses (never typed by hand), so a
// list of the smallest possible elements always passes the "count fits the remaining bytes" check of the reader.
template <typename F>
size_t MinBytes(F write_default) {
    Writer w;
    write_default(w);
    return w.size();
}

void PutCpuSet(Writer& w, const StatusCpuSet& c) { w.U32(c.id); w.U32(c.core); w.U32(c.group); }
void PutSettingFamilyHead(Writer& w, const SettingsFamilyModel& f) { w.U8(static_cast<uint8_t>(f.family)); Text(w, f.title); Text(w, f.scope); w.Count(0, 0); }
// `id` is the catalog id (any text for the measurement: only its length prefix counts, so the minimum assumes an empty id).
void PutSettingRow(Writer& w, const SettingRow& row, const std::string& id) {
    w.Str(id);
    w.Bool(row.on); Text(w, row.evidence_label); Text(w, row.tip); Text(w, row.preview); w.Bool(row.discouraged); w.Bool(row.needs_confirm);
}
void PutHistoryRow(Writer& w, const HistoryRow& r) {
    w.U64(r.id); Text(w, r.when); Text(w, r.what); Text(w, r.before); Text(w, r.after); Text(w, r.state); w.Bool(r.can_undo); Text(w, r.manual_hint);
}
void PutConfigGroupHead(Writer& w, const ConfigGroup& g) { Text(w, g.title); Text(w, g.note); w.Count(0, 0); }
void PutConfigRow(Writer& w, const ConfigRow& r) {
    Text(w, r.id); w.U8(static_cast<uint8_t>(r.kind)); Text(w, r.name); Text(w, r.help); Text(w, r.value); Text(w, r.unit);
    w.Bool(r.on); Text(w, r.chip); w.Bool(r.applies_live);
}
void PutCategory(Writer& w, const ProgramCategoryRow& c) { Text(w, c.id); Text(w, c.title); Text(w, c.apps); w.U8(static_cast<uint8_t>(c.action)); }
void PutException(Writer& w, const ProgramExceptionRow& e) { Text(w, e.exe); w.U8(static_cast<uint8_t>(e.action)); }
void PutGameHead(Writer& w, const GameRow& g) { // everything before the changes list items
    w.U32(g.app_id); Text(w, g.name); Text(w, g.engine); w.U8(static_cast<uint8_t>(g.status)); Text(w, g.exe); Text(w, g.detail);
    Text(w, g.file_hint); Text(w, g.backup_hint);
}
void PutGameTail(Writer& w, const GameRow& g) {
    w.Bool(g.excluded); w.Bool(g.can_apply); w.Bool(g.can_restore); w.Bool(g.dxvk_installed); w.Bool(g.can_dxvk); Text(w, g.dxvk_hint);
}
void PutGame(Writer& w, const GameRow& g) { // a game with no changes
    PutGameHead(w, g); w.Count(g.changes.size(), kMaxGameChanges);
    for (const auto& c : g.changes) Text(w, c);
    PutGameTail(w, g);
}

template <typename T>
Decoded<T> Done(Reader& r, T&& model) {
    r.Finish();
    Decoded<T> out;
    out.reason = r.error();
    if (r.ok()) out.model = std::move(model);
    return out;
}

} // namespace

// ---- Status -------------------------------------------------------------------------------------------------------
Body EncodeStatus(const StatusSnapshot& s) {
    Writer w;
    w.U8(snapshot::kSnapshotVersion);
    w.Bool(s.is_elevated); Text(w, s.cpu_summary); Text(w, s.gpu_summary); w.U32(s.physical_cores); w.U32(s.logical_processors);
    w.Count(s.cpu_sets.size(), kMaxCpuSets);
    for (const auto& c : s.cpu_sets) PutCpuSet(w, c);
    w.Count(s.game_cpu_sets.size(), kMaxCpuSets);
    for (uint32_t v : s.game_cpu_sets) w.U32(v);
    w.Count(s.background_cpu_sets.size(), kMaxCpuSets);
    for (uint32_t v : s.background_cpu_sets) w.U32(v);
    w.U64(s.total_ram_mb); w.U64(s.free_ram_mb); w.U64(s.standby_ram_mb); w.U64(s.modified_ram_mb);
    w.U64(s.vram_local_used_mb); w.U64(s.vram_local_budget_mb);
    w.U64(s.last_purge_before_free_mb); w.U64(s.last_purge_after_free_mb);
    w.U32(s.last_trimmed_processes); w.U32(s.noisy_bg_processes_count); w.U32(s.isolated_bg_processes_count);
    w.Bool(s.mpo_disabled); w.Bool(s.mem_compression_enabled); w.Bool(s.has_amd_driver); w.Bool(s.has_power_mode); w.Bool(s.amd_shader_cache_forced);
    w.Bool(s.game_active); w.Bool(s.game_is_foreground); Text(w, s.active_game_name); Text(w, s.active_game_api); w.U32(s.active_game_pid);
    w.U32(s.ecoqos_processes_count); w.Bool(s.io_priority_active); w.Bool(s.directflip_active);
    w.U64(s.daemon_private_ws_kb); Text(w, s.last_action_status);
    w.U32(s.running_steam_app_id); Text(w, s.active_game_engine); w.Bool(s.has_steam_games);
    w.Bool(s.restrict_game_cpu_sets); w.Bool(s.mmcss_gaming_optimized); w.Bool(s.amd_dx11_uma_boost); w.U32(s.win32_priority_separation);
    w.Bool(s.apu_gpu_priority_active);
    w.Bool(s.kernel_paging_shield_active); w.U32(s.amd_tessellation_max);
    w.Bool(s.mmcss_task_active); w.Bool(s.apu_shadows_active); w.Bool(s.amd_vram_override_active); w.U32(s.amd_vram_reported_mb);
    w.U64(s.sandbox_violations); w.Bool(s.sandbox_guard_active);
    w.U32(ToPpm(s.dxgi_pressure_ratio)); w.U32(ToPpm(s.dxgi_pressure_threshold)); w.U32(s.uma_guard_interventions);
    w.Bool(s.uma_guard_triggered_live); w.Bool(s.automatic); w.Bool(s.uma_guard_enabled);
    w.U32(s.startup.unclean_journal_count); w.Bool(s.startup.safe_mode); w.Bool(s.startup.offer_restore_point); Text(w, s.startup.config_warning);
    return Finish(w);
}

Decoded<StatusSnapshot> DecodeStatus(const std::vector<uint8_t>& b) {
    static const size_t kCpuSetMin = MinBytes([](Writer& w) { PutCpuSet(w, {}); });
    static const size_t kU32Min = MinBytes([](Writer& w) { w.U32(0); });
    Reader r(b);
    StatusSnapshot s;
    r.Version();
    s.is_elevated = r.Bool(); s.cpu_summary = r.Str(); s.gpu_summary = r.Str(); s.physical_cores = r.U32(); s.logical_processors = r.U32();
    for (uint32_t i = 0, n = r.Count(kMaxCpuSets, kCpuSetMin); i < n && r.ok(); ++i) { StatusCpuSet c; c.id = r.U32(); c.core = r.U32(); c.group = r.U32(); s.cpu_sets.push_back(c); }
    for (uint32_t i = 0, n = r.Count(kMaxCpuSets, kU32Min); i < n && r.ok(); ++i) s.game_cpu_sets.push_back(r.U32());
    for (uint32_t i = 0, n = r.Count(kMaxCpuSets, kU32Min); i < n && r.ok(); ++i) s.background_cpu_sets.push_back(r.U32());
    s.total_ram_mb = r.U64(); s.free_ram_mb = r.U64(); s.standby_ram_mb = r.U64(); s.modified_ram_mb = r.U64();
    s.vram_local_used_mb = r.U64(); s.vram_local_budget_mb = r.U64();
    s.last_purge_before_free_mb = r.U64(); s.last_purge_after_free_mb = r.U64();
    s.last_trimmed_processes = r.U32(); s.noisy_bg_processes_count = r.U32(); s.isolated_bg_processes_count = r.U32();
    s.mpo_disabled = r.Bool(); s.mem_compression_enabled = r.Bool(); s.has_amd_driver = r.Bool(); s.has_power_mode = r.Bool(); s.amd_shader_cache_forced = r.Bool();
    s.game_active = r.Bool(); s.game_is_foreground = r.Bool(); s.active_game_name = r.Str(); s.active_game_api = r.Str(); s.active_game_pid = r.U32();
    s.ecoqos_processes_count = r.U32(); s.io_priority_active = r.Bool(); s.directflip_active = r.Bool();
    s.daemon_private_ws_kb = r.U64(); s.last_action_status = r.Str();
    s.running_steam_app_id = r.U32(); s.active_game_engine = r.Str(); s.has_steam_games = r.Bool();
    s.restrict_game_cpu_sets = r.Bool(); s.mmcss_gaming_optimized = r.Bool(); s.amd_dx11_uma_boost = r.Bool(); s.win32_priority_separation = r.U32();
    s.apu_gpu_priority_active = r.Bool();
    s.kernel_paging_shield_active = r.Bool(); s.amd_tessellation_max = r.U32();
    s.mmcss_task_active = r.Bool(); s.apu_shadows_active = r.Bool(); s.amd_vram_override_active = r.Bool(); s.amd_vram_reported_mb = r.U32();
    s.sandbox_violations = static_cast<size_t>(r.U64()); s.sandbox_guard_active = r.Bool();
    s.dxgi_pressure_ratio = r.U32() / 1e6; s.dxgi_pressure_threshold = r.U32() / 1e6; s.uma_guard_interventions = r.U32();
    s.uma_guard_triggered_live = r.Bool(); s.automatic = r.Bool(); s.uma_guard_enabled = r.Bool();
    s.startup.unclean_journal_count = r.U32(); s.startup.safe_mode = r.Bool(); s.startup.offer_restore_point = r.Bool(); s.startup.config_warning = r.Str();
    return Done(r, std::move(s));
}

// ---- Settings -----------------------------------------------------------------------------------------------------
namespace {
// The inputs the Ajustes screen is built from (never show_experimental: that one is the viewer's). Enums as one byte each.
void PutSettingsInputs(Writer& w, const SettingsScreenInputs& in) {
    const auto& t = in.tweaks;
    w.U8(static_cast<uint8_t>(in.compression_advice)); w.U8(static_cast<uint8_t>(in.device.vendor)); w.U8(static_cast<uint8_t>(in.device.connection));
    w.Bool(in.device.driver_tweaks_allowed); w.Bool(in.auto_engine_presets); w.Bool(in.memory_guard_active); w.Bool(in.elevated);
    w.Bool(t.mpo_disabled); w.Bool(t.amd_shader_cache_forced); w.Bool(t.memory_compression_enabled); w.Bool(t.mmcss_gaming_optimized);
    w.Bool(t.gamedvr_disabled); w.Bool(t.fse_disabled); w.Bool(t.apu_power_optimized); w.Bool(t.kernel_paging_shield_active); w.Bool(t.amd_vram_override_active);
    w.U32(t.win32_priority_separation);
}
SettingsScreenInputs ReadSettingsInputs(Reader& r) {
    SettingsScreenInputs in;
    auto& t = in.tweaks;
    const uint8_t advice = r.U8(), vendor = r.U8(), conn = r.U8();
    if (advice > static_cast<uint8_t>(CompressionAdvice::Unknown) || vendor > static_cast<uint8_t>(GpuVendor::NVIDIA) ||
        conn > static_cast<uint8_t>(GpuConnection::External)) r.Fail(ReadError::BadValue);
    in.compression_advice = static_cast<CompressionAdvice>(advice); in.device.vendor = static_cast<GpuVendor>(vendor); in.device.connection = static_cast<GpuConnection>(conn);
    in.device.driver_tweaks_allowed = r.Bool(); in.auto_engine_presets = r.Bool(); in.memory_guard_active = r.Bool(); in.elevated = r.Bool();
    t.mpo_disabled = r.Bool(); t.amd_shader_cache_forced = r.Bool(); t.memory_compression_enabled = r.Bool(); t.mmcss_gaming_optimized = r.Bool();
    t.gamedvr_disabled = r.Bool(); t.fse_disabled = r.Bool(); t.apu_power_optimized = r.Bool(); t.kernel_paging_shield_active = r.Bool(); t.amd_vram_override_active = r.Bool();
    t.win32_priority_separation = r.U32();
    return in;
}
} // namespace

Body EncodeSettings(const SettingsScreenModel& m) {
    Writer w;
    w.U8(snapshot::kSnapshotVersion);
    w.Bool(m.experimental_notice);
    w.Count(m.families.size(), kMaxSettingFamilies);
    for (const auto& f : m.families) {
        w.U8(static_cast<uint8_t>(f.family)); Text(w, f.title); Text(w, f.scope);
        w.Count(f.rows.size(), kMaxSettingRows);
        for (const auto& row : f.rows) {
            if (!row.spec) return std::nullopt; // a row with no catalog entry cannot be named
            PutSettingRow(w, row, row.spec->id); // ids are short ASCII from the catalog
        }
    }
    PutSettingsInputs(w, m.inputs);
    return Finish(w);
}

Decoded<SettingsScreenModel> DecodeSettings(const std::vector<uint8_t>& b) {
    static const size_t kFamilyMin = MinBytes([](Writer& w) { PutSettingFamilyHead(w, {}); });
    static const size_t kRowMin = MinBytes([](Writer& w) { PutSettingRow(w, {}, std::string()); });
    Reader r(b);
    SettingsScreenModel m;
    r.Version();
    m.experimental_notice = r.Bool();
    for (uint32_t i = 0, n = r.Count(kMaxSettingFamilies, kFamilyMin); i < n && r.ok(); ++i) {
        SettingsFamilyModel f;
        const uint8_t fam = r.U8();
        if (fam > static_cast<uint8_t>(SettingFamily::Windows)) r.Fail(ReadError::BadValue);
        f.family = static_cast<SettingFamily>(fam);
        f.title = r.Str(); f.scope = r.Str();
        for (uint32_t k = 0, c = r.Count(kMaxSettingRows, kRowMin); k < c && r.ok(); ++k) {
            SettingRow row;
            row.spec = FindSetting(r.Str());
            if (!row.spec && r.ok()) r.Fail(ReadError::BadValue);
            row.on = r.Bool(); row.evidence_label = r.Str(); row.tip = r.Str(); row.preview = r.Str(); row.discouraged = r.Bool(); row.needs_confirm = r.Bool();
            f.rows.push_back(std::move(row));
        }
        m.families.push_back(std::move(f));
    }
    m.inputs = ReadSettingsInputs(r);
    return Done(r, std::move(m));
}

// ---- History ------------------------------------------------------------------------------------------------------
namespace {
Body EncodeHistoryRows(const HistorySnapshot& h, size_t rows) {
    Writer w;
    w.U8(snapshot::kSnapshotVersion);
    w.Bool(h.modified);
    w.U64(h.revision);
    if (h.modified) {
        Text(w, h.model.empty_text);
        w.Count(rows, kMaxHistoryRows);
        for (size_t i = 0; i < rows; ++i) {
            PutHistoryRow(w, h.model.rows[i]);
        }
    }
    return Finish(w);
}
} // namespace

Body EncodeHistory(const HistorySnapshot& h) {
    // The rows come newest first: keep the newest kMaxHistoryRows and, if they do not fit one response, drop the oldest.
    size_t rows = h.modified ? std::min(h.model.rows.size(), kMaxHistoryRows) : 0;
    for (;;) {
        if (Body b = EncodeHistoryRows(h, rows)) return b;
        if (rows == 0) return std::nullopt;
        --rows;
    }
}

Decoded<HistorySnapshot> DecodeHistory(const std::vector<uint8_t>& b) {
    static const size_t kRowMin = MinBytes([](Writer& w) { PutHistoryRow(w, {}); });
    Reader r(b);
    HistorySnapshot h;
    r.Version();
    h.modified = r.Bool();
    h.revision = r.U64();
    if (h.modified) {
        h.model.empty_text = r.Str();
        for (uint32_t i = 0, n = r.Count(kMaxHistoryRows, kRowMin); i < n && r.ok(); ++i) {
            HistoryRow row;
            row.id = r.U64(); row.when = r.Str(); row.what = r.Str(); row.before = r.Str(); row.after = r.Str(); row.state = r.Str();
            row.can_undo = r.Bool(); row.manual_hint = r.Str();
            h.model.rows.push_back(std::move(row));
        }
    }
    return Done(r, std::move(h));
}

// ---- Config -------------------------------------------------------------------------------------------------------
Body EncodeConfig(const ConfigScreenModel& m) {
    Writer w;
    w.U8(snapshot::kSnapshotVersion);
    w.Count(m.groups.size(), kMaxConfigGroups);
    for (const auto& g : m.groups) {
        Text(w, g.title); Text(w, g.note);
        w.Count(g.rows.size(), kMaxConfigRows);
        for (const auto& r : g.rows) PutConfigRow(w, r);
    }
    return Finish(w);
}

Decoded<ConfigScreenModel> DecodeConfig(const std::vector<uint8_t>& b) {
    static const size_t kGroupMin = MinBytes([](Writer& w) { PutConfigGroupHead(w, {}); });
    static const size_t kRowMin = MinBytes([](Writer& w) { PutConfigRow(w, {}); });
    Reader r(b);
    ConfigScreenModel m;
    r.Version();
    for (uint32_t i = 0, n = r.Count(kMaxConfigGroups, kGroupMin); i < n && r.ok(); ++i) {
        ConfigGroup g;
        g.title = r.Str(); g.note = r.Str();
        for (uint32_t k = 0, c = r.Count(kMaxConfigRows, kRowMin); k < c && r.ok(); ++k) {
            ConfigRow row;
            row.id = r.Str();
            const uint8_t kind = r.U8();
            if (kind > static_cast<uint8_t>(ConfigRowKind::Number)) r.Fail(ReadError::BadValue);
            row.kind = static_cast<ConfigRowKind>(kind);
            row.name = r.Str(); row.help = r.Str(); row.value = r.Str(); row.unit = r.Str();
            row.on = r.Bool(); row.chip = r.Str(); row.applies_live = r.Bool();
            g.rows.push_back(std::move(row));
        }
        m.groups.push_back(std::move(g));
    }
    return Done(r, std::move(m));
}

// ---- Programs -----------------------------------------------------------------------------------------------------
namespace {
ProcessAction ReadAction(Reader& r) {
    const uint8_t a = r.U8();
    if (a > static_cast<uint8_t>(ProcessAction::BoostAsGame)) r.Fail(ReadError::BadValue);
    return static_cast<ProcessAction>(a);
}
} // namespace

Body EncodePrograms(const ProgramsScreenModel& m) {
    Writer w;
    w.U8(snapshot::kSnapshotVersion);
    w.Count(m.categories.size(), kMaxProgramCategories);
    for (const auto& c : m.categories) PutCategory(w, c);
    w.Count(m.exceptions.size(), kMaxProgramExceptions);
    for (const auto& e : m.exceptions) PutException(w, e);
    w.Count(m.games.size(), kMaxProgramGames);
    for (const auto& g : m.games) Text(w, g);
    Text(w, m.no_exceptions_text); Text(w, m.no_games_text);
    return Finish(w);
}

Decoded<ProgramsScreenModel> DecodePrograms(const std::vector<uint8_t>& b) {
    static const size_t kCategoryMin = MinBytes([](Writer& w) { PutCategory(w, {}); });
    static const size_t kExceptionMin = MinBytes([](Writer& w) { PutException(w, {}); });
    static const size_t kStringMin = MinBytes([](Writer& w) { Text(w, std::string()); });
    Reader r(b);
    ProgramsScreenModel m;
    r.Version();
    for (uint32_t i = 0, n = r.Count(kMaxProgramCategories, kCategoryMin); i < n && r.ok(); ++i) {
        ProgramCategoryRow c;
        c.id = r.Str(); c.title = r.Str(); c.apps = r.Str(); c.action = ReadAction(r);
        m.categories.push_back(std::move(c));
    }
    for (uint32_t i = 0, n = r.Count(kMaxProgramExceptions, kExceptionMin); i < n && r.ok(); ++i) {
        ProgramExceptionRow e;
        e.exe = r.Str(); e.action = ReadAction(r);
        m.exceptions.push_back(std::move(e));
    }
    for (uint32_t i = 0, n = r.Count(kMaxProgramGames, kStringMin); i < n && r.ok(); ++i) m.games.push_back(r.Str());
    m.no_exceptions_text = r.Str(); m.no_games_text = r.Str();
    return Done(r, std::move(m));
}

// ---- Games --------------------------------------------------------------------------------------------------------
Body EncodeGames(const GamesScreenModel& m) {
    Writer w;
    w.U8(snapshot::kSnapshotVersion);
    w.Count(m.rows.size(), kMaxGameRows);
    for (const auto& g : m.rows) {
        PutGame(w, g);
    }
    Text(w, m.empty_text);
    return Finish(w);
}

Decoded<GamesScreenModel> DecodeGames(const std::vector<uint8_t>& b) {
    static const size_t kRowMin = MinBytes([](Writer& w) { PutGame(w, {}); });
    static const size_t kStringMin = MinBytes([](Writer& w) { Text(w, std::string()); });
    Reader r(b);
    GamesScreenModel m;
    r.Version();
    for (uint32_t i = 0, n = r.Count(kMaxGameRows, kRowMin); i < n && r.ok(); ++i) {
        GameRow g;
        g.app_id = r.U32(); g.name = r.Str(); g.engine = r.Str();
        const uint8_t st = r.U8();
        if (st > static_cast<uint8_t>(GameStatus::Excluded)) r.Fail(ReadError::BadValue);
        g.status = static_cast<GameStatus>(st);
        g.exe = r.Str(); g.detail = r.Str(); g.file_hint = r.Str(); g.backup_hint = r.Str();
        for (uint32_t k = 0, c = r.Count(kMaxGameChanges, kStringMin); k < c && r.ok(); ++k) g.changes.push_back(r.Str());
        g.excluded = r.Bool(); g.can_apply = r.Bool(); g.can_restore = r.Bool(); g.dxvk_installed = r.Bool(); g.can_dxvk = r.Bool(); g.dxvk_hint = r.Str();
        m.rows.push_back(std::move(g));
    }
    m.empty_text = r.Str();
    return Done(r, std::move(m));
}

} // namespace vegaflow::session
