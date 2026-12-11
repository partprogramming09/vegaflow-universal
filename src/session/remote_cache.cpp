#include "session/remote_cache.hpp"

#include <algorithm>
#include <utility>

#include "session/snapshots.hpp"

namespace vegaflow::session::remote {

namespace {

// Footer words of the remote window: before the first answer, and once the link is up with nothing else to say.
constexpr char kConnectingText[] = "Conectando con el daemon…";
constexpr char kConnectedText[] = "Conectado con el daemon";

// ---- id tables (the screens' text ids <-> the closed enums of the wire) ------------------------------------------------
struct SettingName { const char* text; ipc::SettingId id; };
constexpr SettingName kSettingNames[] = {
    {"vram_reporting", ipc::SettingId::VramReporting},
    {"amd_driver_profile", ipc::SettingId::AmdDriverProfile},
    {"mpo_disabled", ipc::SettingId::MpoDisabled},
    {"memory_compression_off", ipc::SettingId::MemoryCompressionOff},
    {"power_profile", ipc::SettingId::PowerProfile},
    {"mmcss_gaming", ipc::SettingId::MmcssGaming},
    {"priority_separation", ipc::SettingId::PrioritySeparation},
    {"paging_shield", ipc::SettingId::PagingShield},
    {"game_dvr", ipc::SettingId::GameDvr},
    {"engine_presets", ipc::SettingId::EnginePresets},
    {"fse_compat", ipc::SettingId::FseCompat},
};
struct NumberName { const char* text; ipc::ConfigNumberId id; const char* unit; };
constexpr NumberName kNumberNames[] = {
    {"poll_interval", ipc::ConfigNumberId::PollInterval, "segundos"},
    {"min_free_ram", ipc::ConfigNumberId::MinFreeRam, "MB"},
    {"min_standby", ipc::ConfigNumberId::MinStandby, "MB"},
    {"cooldown", ipc::ConfigNumberId::Cooldown, "segundos"},
    {"max_disk_read", ipc::ConfigNumberId::MaxDiskRead, "MB/s"},
    {"unreal_internal_resolution", ipc::ConfigNumberId::InternalResolution, "%"},
};
struct ToggleName { const char* text; ipc::ConfigToggleId id; };
constexpr ToggleName kToggleNames[] = {
    {"restrict_cpu_sets", ipc::ConfigToggleId::RestrictCpuSets},
    {"heavy_work_as_game", ipc::ConfigToggleId::HeavyWorkAsGame},
};
struct CategoryName { const char* text; ipc::Category id; };
constexpr CategoryName kCategoryNames[] = {
    {"recording_streaming", ipc::Category::RecordingStreaming}, {"calls_voice", ipc::Category::CallsVoice},
    {"messaging", ipc::Category::Messaging},                    {"browsers", ipc::Category::Browsers},
    {"stores_launchers", ipc::Category::StoresLaunchers},       {"music", ipc::Category::Music},
    {"cloud_sync", ipc::Category::CloudSync},
};

OrderBuild Fail(std::string why) {
    OrderBuild b;
    b.error = std::move(why);
    return b;
}

OrderBuild Make(ipc::Op op, ipc::Payload payload) {
    ipc::Request r;
    r.op = op;
    r.payload = std::move(payload);
    if (!ipc::EncodeRequest(r)) return Fail("Esa orden no es válida y no se envió");
    OrderBuild b;
    b.request = std::move(r);
    return b;
}

// A decimal text: digits, optionally one comma or dot and up to `max_decimals` digits. Result scaled by 10^max_decimals.
// nullopt for anything else (empty, sign, inner spaces, letters, overflow).
std::optional<uint64_t> ParseScaled(const std::string& raw, int max_decimals) {
    // Spaces and tabs around the number are ignored, as on the local screen; inside it they are not.
    const size_t first = raw.find_first_not_of(" \t");
    if (first == std::string::npos) return std::nullopt;
    const std::string text = raw.substr(first, raw.find_last_not_of(" \t") - first + 1);
    uint64_t whole = 0, frac = 0;
    int frac_digits = 0;
    bool seen_sep = false, any_digit = false;
    for (char c : text) {
        if (c >= '0' && c <= '9') {
            any_digit = true;
            if (!seen_sep) {
                whole = whole * 10 + static_cast<uint64_t>(c - '0');
                if (whole > 100000000ULL) return std::nullopt;
            } else {
                if (frac_digits >= max_decimals) return std::nullopt;
                frac = frac * 10 + static_cast<uint64_t>(c - '0');
                ++frac_digits;
            }
        } else if ((c == ',' || c == '.') && !seen_sep && max_decimals > 0) {
            seen_sep = true;
        } else {
            return std::nullopt;
        }
    }
    if (!any_digit) return std::nullopt;
    uint64_t scale = 1;
    for (int i = 0; i < max_decimals; ++i) scale *= 10;
    for (int i = frac_digits; i < max_decimals; ++i) frac *= 10;
    return whole * scale + frac;
}

} // namespace

// ---- texts --------------------------------------------------------------------------------------------------------------
const char* FailureReason(LinkFailure f) {
    switch (f) {
        case LinkFailure::NotRunning: return "no está iniciado";
        case LinkFailure::Busy: return "está ocupado atendiendo otra conexión";
        case LinkFailure::AccessDenied: return "Windows no dejó abrir la conexión";
        case LinkFailure::ServerNotTrusted: return "quien contesta no es el daemon de VegaFlow de este usuario";
        case LinkFailure::Timeout: return "no contestó a tiempo";
        case LinkFailure::BadReply: return "contestó algo que no se entiende";
        case LinkFailure::Broken: return "se cortó la conexión";
    }
    return "motivo desconocido";
}

std::string BannerText(LinkFailure f) { return std::string("El daemon no está activo: ") + FailureReason(f); }

std::string RejectText(ipc::Reject r) {
    switch (r) {
        case ipc::Reject::None: return "sin motivo";
        case ipc::Reject::BadMagic:
        case ipc::Reject::Truncated:
        case ipc::Reject::TrailingBytes:
        case ipc::Reject::PayloadTooLarge: return "no entendió la orden (mensaje dañado)";
        case ipc::Reject::UnknownVersion: return "la ventana y el daemon son de versiones distintas";
        case ipc::Reject::UnknownOp: return "no conoce esa orden";
        case ipc::Reject::BadEnum: return "la orden trae una opción que no existe";
        case ipc::Reject::OutOfRange: return "el valor está fuera del rango permitido";
        case ipc::Reject::BadName: return "el nombre del programa no es válido";
        case ipc::Reject::TooLong: return "el nombre es demasiado largo";
        case ipc::Reject::Refused: return "no la hizo (no aplica, ya estaba así o no está permitida)";
        case ipc::Reject::LimitReached: return "llegó a un límite o recibió demasiadas órdenes seguidas; espera unos segundos";
    }
    return "motivo desconocido";
}

std::string RejectedText(ipc::Reject r) { return "El daemon lo rechazó: " + RejectText(r); }

std::string DoneText(ipc::Op op) {
    switch (op) {
        // The six reads change nothing: no "done" of their own.
        case ipc::Op::GetStatus:
        case ipc::Op::GetSettings:
        case ipc::Op::GetHistory:
        case ipc::Op::GetConfig:
        case ipc::Op::GetPrograms:
        case ipc::Op::GetGames: return kDone;
        case ipc::Op::SetSetting: return "Hecho: ajuste aplicado.";
        case ipc::Op::PurgeMemory: return "Hecho: memoria liberada.";
        case ipc::Op::IsolateBackground: return "Hecho: segundo plano apartado en un núcleo.";
        case ipc::Op::RestoreAffinity: return "Hecho: afinidad de núcleos restaurada.";
        case ipc::Op::UndoOne: return "Hecho: ese cambio deshecho.";
        case ipc::Op::GiveBackAll: return "Hecho: todo devuelto a como estaba.";
        case ipc::Op::SetConfigNumber: return "Hecho: número de configuración guardado.";
        case ipc::Op::SetConfigToggle: return "Hecho: opción de configuración guardada.";
        case ipc::Op::SetCategoryAction: return "Hecho: categoría del programa guardada.";
        case ipc::Op::EditException: return "Hecho: excepciones guardadas.";
        case ipc::Op::EditManualGame: return "Hecho: lista de juegos guardada.";
        case ipc::Op::SetGameInternalResolution: return "Hecho: resolución interna del juego guardada.";
        case ipc::Op::RescanGames: return "Hecho: biblioteca de juegos revisada.";
        case ipc::Op::ApplyEnginePreset: return "Hecho: ajuste del motor aplicado.";
        case ipc::Op::RestoreGame: return "Hecho: configuración del juego restaurada.";
        case ipc::Op::ExcludeGame: return "Hecho: juego excluido.";
        case ipc::Op::IncludeGame: return "Hecho: juego incluido.";
        case ipc::Op::RemoveDxvk: return "Hecho: DXVK cambiado en el juego.";
        case ipc::Op::ResolvePendingJournal: return "Hecho: decisión del arranque guardada.";
        case ipc::Op::AnswerRestorePointOffer: return "Hecho: respuesta al punto de restauración guardada.";
        case ipc::Op::FactoryResetConfig: return "Hecho: configuración de fábrica restablecida.";
        case ipc::Op::ShutdownDaemon: return "Hecho: daemon apagado.";
        default: return kDone; // a wire value with no order yet: the plain text, never an empty line
    }
}

std::string OrderFailedText(LinkFailure f) {
    switch (f) {
        case LinkFailure::Timeout:
        case LinkFailure::BadReply:
        case LinkFailure::Broken:
            return std::string("El daemon ") + FailureReason(f) + ": no se sabe si la orden se aplicó";
        default: return std::string(kNoConnection) + ": la orden no se envió";
    }
}

std::string FormatSeconds(uint32_t ms) {
    std::string out = std::to_string(ms / 1000);
    if (const uint32_t rest = ms % 1000) {
        std::string frac = std::to_string(rest);
        frac.insert(0, 3 - frac.size(), '0');
        while (!frac.empty() && frac.back() == '0') frac.pop_back();
        out += "," + frac;
    }
    return out;
}

// ---- callbacks -> orders --------------------------------------------------------------------------------------------------
OrderBuild BuildSetSetting(const std::string& id, bool on) {
    for (const auto& n : kSettingNames) {
        if (id == n.text) return Make(ipc::Op::SetSetting, ipc::SettingArgs{n.id, on});
    }
    return Fail("Este ajuste no tiene interruptor");
}

OrderBuild BuildConfigNumber(const std::string& id, const std::string& text) {
    for (const auto& n : kNumberNames) {
        if (id != n.text) continue;
        const bool seconds_with_decimals = n.id == ipc::ConfigNumberId::PollInterval;
        const auto scaled = ParseScaled(text, seconds_with_decimals ? 3 : 0);
        if (!scaled) return Fail(seconds_with_decimals ? "Escribe los segundos como número (por ejemplo 1,5)" : "Escribe un número entero");
        const uint64_t value = *scaled;
        if (value > UINT32_MAX || !ipc::NumberAllowed(n.id, static_cast<uint32_t>(value))) {
            if (n.id == ipc::ConfigNumberId::InternalResolution) return Fail("Ese valor no sirve: 0 (apagado) o entre 50 y 100 %");
            const ipc::NumberLimits range = ipc::NumberRange(n.id);
            auto show = [&](uint32_t v) { return seconds_with_decimals ? FormatSeconds(v) : std::to_string(v); };
            return Fail("Ese valor no sirve: debe estar entre " + show(range.min) + " y " + show(range.max) + " " + n.unit);
        }
        return Make(ipc::Op::SetConfigNumber, ipc::ConfigNumberArgs{n.id, static_cast<uint32_t>(value)});
    }
    return Fail("Esa opción de configuración no existe");
}

OrderBuild BuildConfigToggle(const std::string& id, bool on) {
    for (const auto& n : kToggleNames) {
        if (id == n.text) return Make(ipc::Op::SetConfigToggle, ipc::ConfigToggleArgs{n.id, on});
    }
    return Fail("Esa opción de configuración no existe");
}

OrderBuild BuildCategoryAction(const std::string& id, int action) {
    if (action < 0 || action >= ipc::kActionCount) return Fail("Esa acción no se puede pedir desde la ventana");
    for (const auto& n : kCategoryNames) {
        if (id == n.text) return Make(ipc::Op::SetCategoryAction, ipc::CategoryActionArgs{n.id, static_cast<ipc::Action>(action)});
    }
    return Fail("Esa categoría de programas no existe");
}

OrderBuild BuildException(const std::string& exe, ipc::Action action, bool remove) {
    return Make(ipc::Op::EditException, ipc::ExceptionArgs{exe, action, remove});
}

OrderBuild BuildManualGame(const std::string& exe, bool remove) { return Make(ipc::Op::EditManualGame, ipc::ManualGameArgs{exe, remove}); }

OrderBuild BuildGameResolution(const std::string& exe, const std::string& text) {
    const auto start = text.find_first_not_of(" \t");
    const std::string t = start == std::string::npos ? std::string() : text.substr(start, text.find_last_not_of(" \t") - start + 1);
    if (t.empty() || t.rfind("global", 0) == 0) return Make(ipc::Op::SetGameInternalResolution, ipc::GameResolutionArgs{exe, 0, true});
    const auto value = ParseScaled(t, 0);
    if (!value) return Fail("Escribe un número entero, o «global» para volver al valor general");
    if (*value > UINT32_MAX || !ipc::NumberAllowed(ipc::ConfigNumberId::InternalResolution, static_cast<uint32_t>(*value)))
        return Fail("Ese valor no sirve: 0 (apagado) o entre 50 y 100 %");
    return Make(ipc::Op::SetGameInternalResolution, ipc::GameResolutionArgs{exe, static_cast<uint8_t>(*value), false});
}

OrderBuild BuildGameOrder(ipc::Op op, uint32_t app_id) {
    switch (op) {
        case ipc::Op::ApplyEnginePreset:
        case ipc::Op::RestoreGame:
        case ipc::Op::ExcludeGame:
        case ipc::Op::IncludeGame:
        case ipc::Op::RemoveDxvk:
            if (app_id == 0) return Fail("Ese juego no tiene número de Steam");
            return Make(op, ipc::AppArgs{app_id});
        default: return Fail("Esa orden no es de juegos");
    }
}

OrderBuild BuildNoArgs(ipc::Op op) {
    switch (op) {
        case ipc::Op::PurgeMemory:
        case ipc::Op::IsolateBackground:
        case ipc::Op::RestoreAffinity:
        case ipc::Op::RescanGames:
        case ipc::Op::GiveBackAll:
        case ipc::Op::FactoryResetConfig: return Make(op, ipc::Empty{});
        default: return Fail("Esa orden lleva argumentos");
    }
}

OrderBuild BuildUndoOne(uint64_t journal_id) {
    if (journal_id == 0) return Fail("Ese cambio no tiene número en el historial");
    return Make(ipc::Op::UndoOne, ipc::JournalArgs{journal_id});
}

OrderBuild BuildToggleFromStatus(ipc::SettingId id, const StatusSnapshot& s) {
    bool target = false;
    switch (id) {
        case ipc::SettingId::VramReporting: target = !s.amd_vram_override_active; break;
        case ipc::SettingId::AmdDriverProfile: target = !s.amd_shader_cache_forced; break;
        case ipc::SettingId::MpoDisabled: target = !s.mpo_disabled; break;
        case ipc::SettingId::MemoryCompressionOff: target = s.mem_compression_enabled; break; // on = compression off
        case ipc::SettingId::PowerProfile: target = !s.apu_gpu_priority_active; break;
        case ipc::SettingId::MmcssGaming: target = !s.mmcss_gaming_optimized; break;
        default: return Fail("Ese ajuste no se alterna desde aquí");
    }
    return Make(ipc::Op::SetSetting, ipc::SettingArgs{id, target});
}

// ---- snapshots ------------------------------------------------------------------------------------------------------------
ipc::Op ReadOp(Snap s) {
    switch (s) {
        case Snap::Status: return ipc::Op::GetStatus;
        case Snap::Settings: return ipc::Op::GetSettings;
        case Snap::History: return ipc::Op::GetHistory;
        case Snap::Config: return ipc::Op::GetConfig;
        case Snap::Programs: return ipc::Op::GetPrograms;
        case Snap::Games: return ipc::Op::GetGames;
    }
    return ipc::Op::GetStatus;
}

std::optional<Snap> SnapOf(ipc::Op op) {
    for (size_t i = 0; i < kSnapCount; ++i) {
        if (ReadOp(static_cast<Snap>(i)) == op) return static_cast<Snap>(i);
    }
    return std::nullopt;
}

uint8_t AffectedSnaps(ipc::Op op) {
    constexpr uint8_t St = SnapBit(Snap::Status), Se = SnapBit(Snap::Settings), Hi = SnapBit(Snap::History),
                      Co = SnapBit(Snap::Config), Pr = SnapBit(Snap::Programs), Ga = SnapBit(Snap::Games);
    switch (op) {
        case ipc::Op::SetSetting: return St | Se | Hi;
        case ipc::Op::PurgeMemory:
        case ipc::Op::IsolateBackground:
        case ipc::Op::RestoreAffinity: return St;
        case ipc::Op::UndoOne:
        case ipc::Op::GiveBackAll: return St | Se | Hi | Ga;
        case ipc::Op::SetConfigNumber:
        case ipc::Op::SetConfigToggle: return St | Co;
        case ipc::Op::SetCategoryAction: return St | Pr;
        case ipc::Op::EditException: return Pr;
        case ipc::Op::EditManualGame: return Pr | Ga;
        case ipc::Op::SetGameInternalResolution: return St | Co;
        case ipc::Op::FactoryResetConfig: return St | Co | Pr;
        case ipc::Op::RescanGames:
        case ipc::Op::ApplyEnginePreset:
        case ipc::Op::RestoreGame:
        case ipc::Op::ExcludeGame:
        case ipc::Op::IncludeGame:
        case ipc::Op::RemoveDxvk: return Ga | Hi;
        case ipc::Op::ResolvePendingJournal:
        case ipc::Op::AnswerRestorePointOffer: return St | Hi;
        default: return 0; // reads and ShutdownDaemon
    }
}

// ---- RemoteCache ------------------------------------------------------------------------------------------------------------
StatusSnapshot RemoteCache::Status() const { std::lock_guard<std::mutex> l(m_); return status_; }
bool RemoteCache::HasStatus() const { std::lock_guard<std::mutex> l(m_); return has_status_; }
std::optional<StatusSnapshot> RemoteCache::StatusIfKnown() const {
    std::lock_guard<std::mutex> l(m_);
    if (!has_status_) return std::nullopt;
    return status_;
}
SettingsScreenModel RemoteCache::Settings() const { std::lock_guard<std::mutex> l(m_); return settings_; }
HistoryScreenModel RemoteCache::History() const { std::lock_guard<std::mutex> l(m_); return history_; }
ConfigScreenModel RemoteCache::Config() const { std::lock_guard<std::mutex> l(m_); return config_; }
ProgramsScreenModel RemoteCache::Programs() const { std::lock_guard<std::mutex> l(m_); return programs_; }
GamesScreenModel RemoteCache::Games() const { std::lock_guard<std::mutex> l(m_); return games_; }
bool RemoteCache::LinkUp() const { std::lock_guard<std::mutex> l(m_); return link_up_; }
std::optional<LinkFailure> RemoteCache::LinkDownReason() const {
    std::lock_guard<std::mutex> l(m_);
    if (link_up_ || !ever_failed_) return std::nullopt;
    return failure_;
}
size_t RemoteCache::QueuedOrders() const { std::lock_guard<std::mutex> l(m_); return queue_.size(); }

std::string RemoteCache::BannerLocked() const {
    std::string text = ever_failed_ ? BannerText(failure_) : std::string(kConnectingText);
    if (dropped_orders_ > 0) text += " (" + std::to_string(dropped_orders_) + (dropped_orders_ == 1 ? " orden no se envió)" : " órdenes no se enviaron)");
    return text;
}

std::string RemoteCache::Banner() const {
    std::lock_guard<std::mutex> l(m_);
    return link_up_ ? std::string() : BannerLocked();
}

void RemoteCache::NoteUiPoll(Snap snap, uint64_t now_ms) {
    std::lock_guard<std::mutex> l(m_);
    SnapState& s = state_[static_cast<size_t>(snap)];
    // A screen that was not polled for a while was closed: opening it again reads it again.
    if (snap != Snap::Status && s.polled && now_ms >= s.last_poll_ms && now_ms - s.last_poll_ms > kActiveWindowMs) {
        s.dirty = true;
        s.retry_at_ms = 0; // a screen opened again is a new request: no old pause, no spent retries
        s.failures = 0;
        s.bad_bodies = 0;
    }
    s.polled = true;
    s.last_poll_ms = now_ms;
}

void RemoteCache::SetNoticeLocked(const std::string& text, uint64_t now_ms) {
    notice_ = text;
    notice_until_ms_ = now_ms + kNoticeMs;
}

void RemoteCache::Note(const std::string& text, uint64_t now_ms) {
    std::lock_guard<std::mutex> l(m_);
    SetNoticeLocked(text, now_ms);
}

std::string RemoteCache::StatusLine(uint64_t now_ms) const {
    std::lock_guard<std::mutex> l(m_);
    if (!link_up_) return uncertain_.empty() ? BannerLocked() : uncertain_ + " · " + BannerLocked();
    if (!uncertain_.empty()) return uncertain_;
    if (!notice_.empty() && now_ms < notice_until_ms_) return notice_;
    // The window keeps its previous footer text when a new one is empty, so an empty line would leave the first-poll banner there for good.
    if (has_status_ && !status_.last_action_status.empty()) return status_.last_action_status;
    return kConnectedText;
}

RemoteCache::SubmitResult RemoteCache::Submit(const OrderBuild& order, uint64_t now_ms) {
    std::lock_guard<std::mutex> l(m_);
    return SubmitLocked(order, now_ms);
}

RemoteCache::SubmitResult RemoteCache::SubmitToggle(ipc::SettingId id, uint64_t now_ms) {
    std::lock_guard<std::mutex> l(m_);
    if (!link_up_) {
        SetNoticeLocked(kNoConnection, now_ms);
        return {false, kNoConnection};
    }
    const bool fresh = has_status_ && status_fresh_ && now_ms >= status_at_ms_ && now_ms - status_at_ms_ <= kStatusFreshMs;
    if (!fresh) {
        SetNoticeLocked(kNoRecentData, now_ms);
        return {false, kNoRecentData};
    }
    return SubmitLocked(BuildToggleFromStatus(id, status_), now_ms);
}

RemoteCache::SubmitResult RemoteCache::SubmitLocked(const OrderBuild& order, uint64_t now_ms) {
    SubmitResult out;
    if (!order.request) {
        out.text = order.error.empty() ? std::string("Esa orden no es válida y no se envió") : order.error;
        SetNoticeLocked(out.text, now_ms);
        return out;
    }
    if (!link_up_) {
        out.text = kNoConnection;
        SetNoticeLocked(out.text, now_ms);
        return out;
    }
    const auto* setting = order.request->op == ipc::Op::SetSetting ? std::get_if<ipc::SettingArgs>(&order.request->payload) : nullptr;
    const uint32_t bit = setting ? (1u << static_cast<unsigned>(setting->id)) : 0;
    if (bit && (inflight_settings_ & bit)) { // a double click: the first order is still on its way
        out.text = kAlreadyInFlight;
        return out;
    }
    if (queue_.size() >= kQueueCapacity) {
        out.text = kQueueFull;
        SetNoticeLocked(out.text, now_ms);
        return out;
    }
    inflight_settings_ |= bit;
    queue_.push_back(*order.request);
    // The status shown is about to be outdated by this write: a toggle computed from it now would flip the OLD value. A SetSetting
    // is the exception: it changes only its own setting, which the in-flight bit above already guards (other toggles stay valid).
    if (!setting && (AffectedSnaps(order.request->op) & SnapBit(Snap::Status))) status_fresh_ = false;
    out.accepted = true;
    out.text = kSent;
    SetNoticeLocked(out.text, now_ms);
    return out;
}

void RemoteCache::ReleaseLocked(const ipc::Request& request) {
    if (request.op != ipc::Op::SetSetting) return;
    if (const auto* a = std::get_if<ipc::SettingArgs>(&request.payload)) inflight_settings_ &= ~(1u << static_cast<unsigned>(a->id));
}

std::optional<ipc::Request> RemoteCache::NextOrder() {
    std::lock_guard<std::mutex> l(m_);
    if (queue_.empty()) return std::nullopt;
    ipc::Request r = std::move(queue_.front());
    queue_.pop_front();
    return r;
}

bool RemoteCache::DueLocked(Snap snap, uint64_t now_ms) const {
    const SnapState& s = state_[static_cast<size_t>(snap)];
    const bool clock_back = now_ms < s.last_fetch_ms;
    const uint64_t since_fetch = clock_back ? 0 : now_ms - s.last_fetch_ms;
    const bool recently_polled = s.polled && now_ms >= s.last_poll_ms && now_ms - s.last_poll_ms <= kActiveWindowMs;
    if (snap == Snap::Status) {
        const uint64_t interval = recently_polled ? kStatusVisibleMs : kStatusHiddenMs;
        return !s.fetched || s.dirty || since_fetch >= interval;
    }
    if (!recently_polled) return false;
    // A failed read's pause (a clock that went back far enough counts as over).
    if (now_ms < s.retry_at_ms && s.retry_at_ms - now_ms <= kRefusedWaitMs + kReadRetryMaxMs) return false;
    if (!s.fetched || s.dirty) return true;
    return snap == Snap::History && since_fetch >= kHistoryPeriodMs;
}

std::optional<ipc::Request> RemoteCache::NextRead(uint64_t now_ms) {
    std::lock_guard<std::mutex> l(m_);
    for (size_t i = 0; i < kSnapCount; ++i) {
        const Snap snap = static_cast<Snap>(i);
        if (snap != Snap::Status && !link_up_) break; // nothing but the status is tried without a link
        if (!DueLocked(snap, now_ms)) continue;
        SnapState& s = state_[i];
        s.fetched = true;
        s.dirty = false;
        s.last_fetch_ms = now_ms;
        ipc::Request r;
        r.op = ReadOp(snap);
        if (snap == Snap::History) r.payload = ipc::HistoryArgs{history_revision_};
        return r;
    }
    return std::nullopt;
}

bool RemoteCache::StoreRead(Snap snap, const std::vector<uint8_t>& body, uint64_t now_ms) {
    std::lock_guard<std::mutex> l(m_);
    bool ok = false;
    switch (snap) {
        case Snap::Status: {
            auto d = DecodeStatus(body);
            if ((ok = d.reason == snapshot::ReadError::None)) {
                status_ = std::move(d.model);
                has_status_ = true;
                LinkUpLocked(); // an answer that decoded proves the link, whoever forgot to say so: no "Conectando" over data
                status_fresh_ = true;
                status_at_ms_ = now_ms;
                if (notice_ == uncertain_) notice_.clear();
                uncertain_.clear(); // the state is known again
            }
            break;
        }
        case Snap::Settings: {
            auto d = DecodeSettings(body);
            if ((ok = d.reason == snapshot::ReadError::None)) settings_ = std::move(d.model);
            break;
        }
        case Snap::History: {
            auto d = DecodeHistory(body);
            if ((ok = d.reason == snapshot::ReadError::None)) {
                history_revision_ = d.model.revision;
                if (d.model.modified) history_ = std::move(d.model.model);
            }
            break;
        }
        case Snap::Config: {
            auto d = DecodeConfig(body);
            if ((ok = d.reason == snapshot::ReadError::None)) config_ = std::move(d.model);
            break;
        }
        case Snap::Programs: {
            auto d = DecodePrograms(body);
            if ((ok = d.reason == snapshot::ReadError::None)) programs_ = std::move(d.model);
            break;
        }
        case Snap::Games: {
            auto d = DecodeGames(body);
            if ((ok = d.reason == snapshot::ReadError::None)) games_ = std::move(d.model);
            break;
        }
    }
    SnapState& st = state_[static_cast<size_t>(snap)];
    if (ok) {
        st.failures = 0;
        st.bad_bodies = 0;
        st.retry_at_ms = 0;
        return true;
    }
    SetNoticeLocked(kBadSnapshot, now_ms);
    // Not a closed door: ask again, paused and a bounded number of times; after that the screen has to be opened again.
    if (snap != Snap::Status && st.bad_bodies < kBadBodyRetries) {
        ++st.bad_bodies;
        ReadFailedLocked(snap, ReadFailure::NoAnswer, now_ms);
    }
    return false;
}

void RemoteCache::ReadFailedLocked(Snap snap, ReadFailure why, uint64_t now_ms) {
    if (snap == Snap::Status) return; // the status retries on its own period
    SnapState& s = state_[static_cast<size_t>(snap)];
    s.dirty = true;
    uint64_t wait = kRefusedWaitMs;
    if (why == ReadFailure::NoAnswer) {
        wait = kReadRetryBaseMs << std::min(s.failures, 10u);
        wait = std::min(wait, kReadRetryMaxMs);
        ++s.failures;
    }
    s.retry_at_ms = now_ms + wait;
}

void RemoteCache::OnReadFailed(Snap snap, ReadFailure why, uint64_t now_ms) {
    std::lock_guard<std::mutex> l(m_);
    ReadFailedLocked(snap, why, now_ms);
}

void RemoteCache::MarkDirtyLocked(uint8_t mask) {
    for (size_t i = 0; i < kSnapCount; ++i) {
        if (mask & (1u << i)) state_[i].dirty = true;
    }
}

void RemoteCache::OnOrderAnswered(const ipc::Request& request, const ipc::Response& response, uint64_t now_ms) {
    std::lock_guard<std::mutex> l(m_);
    ReleaseLocked(request);
    if (response.ok) {
        SetNoticeLocked(DoneText(request.op), now_ms);
        MarkDirtyLocked(AffectedSnaps(request.op));
        if (AffectedSnaps(request.op) & SnapBit(Snap::Status)) status_fresh_ = false; // the status shown predates this write
    } else {
        SetNoticeLocked(RejectedText(response.reason), now_ms);
    }
}

void RemoteCache::OnOrderFailed(const ipc::Request& request, LinkFailure failure, uint64_t now_ms) {
    std::lock_guard<std::mutex> l(m_);
    OrderFailedLocked(request, failure, now_ms);
}

void RemoteCache::OnOrderLost(const ipc::Request& request, LinkFailure failure, uint64_t now_ms) {
    std::lock_guard<std::mutex> l(m_);
    OrderFailedLocked(request, failure, now_ms);
    LinkDownLocked(failure);
}

void RemoteCache::OrderFailedLocked(const ipc::Request& request, LinkFailure failure, uint64_t now_ms) {
    ReleaseLocked(request);
    SetNoticeLocked(OrderFailedText(failure), now_ms);
    if (failure == LinkFailure::Timeout || failure == LinkFailure::BadReply || failure == LinkFailure::Broken) {
        MarkDirtyLocked(AffectedSnaps(request.op));
        status_fresh_ = false;
        uncertain_ = OrderFailedText(failure); // stays visible over the banner until a fresh status says what really happened
    }
}

void RemoteCache::OnLinkUp(uint64_t /*now_ms*/) {
    std::lock_guard<std::mutex> l(m_);
    LinkUpLocked();
}

void RemoteCache::LinkUpLocked() {
    if (!link_up_) { // a new link: everything shown may be old, and any pause of a read that failed on the old one is over
        MarkDirtyLocked(0x3F);
        for (SnapState& st : state_) { st.retry_at_ms = 0; st.failures = 0; }
    }
    link_up_ = true;
    dropped_orders_ = 0;
}

void RemoteCache::OnLinkDown(LinkFailure failure, uint64_t /*now_ms*/) {
    std::lock_guard<std::mutex> l(m_);
    LinkDownLocked(failure);
}

void RemoteCache::LinkDownLocked(LinkFailure failure) {
    link_up_ = false;
    ever_failed_ = true;
    failure_ = failure;
    dropped_orders_ += queue_.size();
    queue_.clear();
    inflight_settings_ = 0;
}

} // namespace vegaflow::session::remote
