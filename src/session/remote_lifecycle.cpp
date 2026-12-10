#include "session/remote_lifecycle.hpp"

namespace vegaflow::session::remote {

namespace {

OrderBuild MakeOrder(ipc::Op op, ipc::Payload payload) {
    ipc::Request r;
    r.op = op;
    r.payload = std::move(payload);
    OrderBuild b;
    if (!ipc::EncodeRequest(r)) {
        b.error = "Esa orden no es válida y no se envió";
        return b;
    }
    b.request = std::move(r);
    return b;
}

uint8_t BitOf(NoticeKind k) { return static_cast<uint8_t>(1u << static_cast<unsigned>(k)); }

} // namespace

// ---- OrderPacer -------------------------------------------------------------------------------------------------------

uint64_t OrderPacer::DelayMs(ipc::Op op, uint64_t now_ms) const {
    for (const auto& e : last_sent_) {
        if (e.first != op) continue;
        if (now_ms < e.second) return 0;
        const uint64_t since = now_ms - e.second;
        return since >= kSameOpGapMs ? 0 : kSameOpGapMs - since;
    }
    return 0;
}

void OrderPacer::OnSent(ipc::Op op, uint64_t now_ms) {
    for (auto& e : last_sent_) {
        if (e.first == op) { e.second = now_ms; return; }
    }
    last_sent_.emplace_back(op, now_ms);
}

bool OrderPacer::ShouldRetry(const ipc::Response& response, bool already_retried) {
    return !already_retried && !response.ok && response.reason == ipc::Reject::LimitReached;
}

// ---- DaemonLifecycle --------------------------------------------------------------------------------------------------

void DaemonLifecycle::Observe(bool link_up, std::optional<LinkFailure> failure, uint64_t now_ms) {
    if (link_up) {
        auto_done_ = true; // the daemon is up (or was when the window opened): nothing to start on its own
        state_ = DaemonState::Connected;
        deadline_ms_.reset();
        launch_failed_ = false;
        return;
    }
    if (failure) {
        observed_ = true;
        not_running_ = *failure == LinkFailure::NotRunning;
    }
    // A hiccup (busy, timeout) of a connected daemon keeps "connected"; only a pipe that is gone means it stopped.
    if (state_ == DaemonState::Connected && failure == LinkFailure::NotRunning) state_ = DaemonState::NoDaemon;
    if (state_ == DaemonState::Launching && deadline_ms_ && now_ms >= *deadline_ms_) {
        state_ = DaemonState::TimedOut;
        deadline_ms_.reset();
    }
}

bool DaemonLifecycle::BeginActivate() {
    if (ButtonLabel().empty()) return false;
    state_ = DaemonState::Launching;
    auto_done_ = true;
    deadline_ms_.reset(); // the wait starts when the launcher reports Started, not while the UAC prompt is open
    launch_failed_ = false;
    return true;
}

bool DaemonLifecycle::ShouldAutoActivate(bool observe_only) {
    if (observe_only || auto_done_) return false;
    return BeginActivate(); // marks auto_done_ itself: a second call is always false
}

void DaemonLifecycle::OnLaunchResult(ports::LaunchOutcome outcome, uint64_t now_ms) {
    if (state_ != DaemonState::Launching) return;
    switch (outcome) {
        case ports::LaunchOutcome::Started: deadline_ms_ = now_ms + kLaunchWaitMs; break;
        case ports::LaunchOutcome::Cancelled: state_ = DaemonState::Cancelled; break;
        case ports::LaunchOutcome::Failed:
            state_ = DaemonState::NoDaemon;
            launch_failed_ = true;
            break;
    }
}

std::string DaemonLifecycle::Message() const {
    switch (state_) {
        case DaemonState::Connected: return {};
        case DaemonState::Launching: return kDaemonLaunching;
        case DaemonState::Cancelled: return kActivationCancelled;
        case DaemonState::TimedOut: return kActivationTimedOut;
        case DaemonState::NoDaemon: return launch_failed_ ? kActivationFailed : (observed_ ? kDaemonInactive : "");
    }
    return {};
}

std::string DaemonLifecycle::ButtonLabel() const {
    const bool idle = state_ == DaemonState::NoDaemon || state_ == DaemonState::Cancelled || state_ == DaemonState::TimedOut;
    return idle && observed_ && not_running_ ? kActivateLabel : "";
}

// ---- Closing ----------------------------------------------------------------------------------------------------------

CloseDecision DecideClose(bool daemon_connected, bool launch_in_progress, const GuiPrefs& prefs) {
    (void)prefs;
    // The user's decision (2026-12-10): closing the window always stops the daemon and gives everything back, so an old saved
    // close=keep no longer applies.
    return (daemon_connected || launch_in_progress) ? CloseDecision::GiveBackAndClose : CloseDecision::CloseNow;
}

OrderBuild BuildShutdown(bool revert_all) { return MakeOrder(ipc::Op::ShutdownDaemon, ipc::FlagArgs{revert_all}); }

std::vector<OrderBuild> CloseOrders(CloseMode mode) {
    if (mode == CloseMode::Keep) return {};
    return {BuildShutdown(true)}; // revert_all reverts inside the daemon; no GiveBackAll before it
}

bool LoadExperimentalMark(FileSystem& fs, const std::wstring& path) {
    if (path.empty()) return false;
    std::string text;
    return fs.Read(path, text) && text == kExperimentalMarkContent;
}

std::wstring JoinLocalPref(const std::wstring& local_app_data, const std::wstring& name) {
    const size_t end = local_app_data.find_last_not_of(L"\\/");
    if (end == std::wstring::npos) return {};
    return local_app_data.substr(0, end + 1) + L"\\VegaFlow\\" + name;
}

// ---- Start-up notices -------------------------------------------------------------------------------------------------

OrderBuild BuildPendingJournalChoice(ipc::JournalChoice choice) { return MakeOrder(ipc::Op::ResolvePendingJournal, ipc::JournalChoiceArgs{choice}); }
OrderBuild BuildRestorePointAnswer(bool accepted) { return MakeOrder(ipc::Op::AnswerRestorePointOffer, ipc::FlagArgs{accepted}); }

std::optional<StartupNotice> StartupNoticeTracker::Next(const StartupPending& s) {
    auto take = [&](NoticeKind k) {
        if (shown_ & BitOf(k)) return false;
        shown_ |= BitOf(k);
        return true;
    };
    if (s.unclean_journal_count > 0 && take(NoticeKind::PendingJournal)) {
        StartupNotice n;
        n.kind = NoticeKind::PendingJournal;
        n.title = "Cierre anterior no limpio";
        n.body = "Se detectó un cierre anterior no limpio (" + std::to_string(s.unclean_journal_count) + " cambios sin cerrar en el diario).";
        if (s.safe_mode) {
            n.body += "\n\nModo Seguro activado tras 2+ cierres anormales.";
            shown_ |= BitOf(NoticeKind::SafeMode); // told here: not a second dialog
        }
        n.body += "\n\n¿Deseas devolver todos esos cambios a como estaban antes ahora?";
        n.choices.push_back({"Devolver esos cambios", BuildPendingJournalChoice(ipc::JournalChoice::RevertAll).request});
        n.choices.push_back({"Descartar el aviso", BuildPendingJournalChoice(ipc::JournalChoice::Discard).request});
        n.choices.push_back({"Decidir después", std::nullopt});
        return n;
    }
    if (s.offer_restore_point && take(NoticeKind::RestorePointOffer)) {
        StartupNotice n;
        n.kind = NoticeKind::RestorePointOffer;
        n.title = "Punto de restauración opcional";
        n.body = "¿Quieres crear un punto de restauración de Windows antes de que VegaFlow realice el primer cambio en el registro?";
        n.choices.push_back({"Crear el punto", BuildRestorePointAnswer(true).request});
        n.choices.push_back({"No crearlo", BuildRestorePointAnswer(false).request});
        n.choices.push_back({"Decidir después", std::nullopt});
        return n;
    }
    if (!s.config_warning.empty() && take(NoticeKind::ConfigWarning)) {
        StartupNotice n;
        n.kind = NoticeKind::ConfigWarning;
        n.title = "config.json necesita tu atención";
        n.body = s.config_warning;
        n.choices.push_back({"Entendido", std::nullopt});
        return n;
    }
    if (s.safe_mode && take(NoticeKind::SafeMode)) {
        StartupNotice n;
        n.kind = NoticeKind::SafeMode;
        n.title = "Modo Seguro";
        n.body = "Modo Seguro activo: VegaFlow no detecta ni cambia nada por su cuenta.";
        n.choices.push_back({"Entendido", std::nullopt});
        return n;
    }
    return std::nullopt;
}

} // namespace vegaflow::session::remote
