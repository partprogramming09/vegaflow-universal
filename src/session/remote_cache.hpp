#pragma once
// F6.4b: the pure half of the GUI as a pipe CLIENT (`--gui --ipc`). No Windows, no pipe, no threads of its own: it holds what
// the window shows (the last snapshots), the orders the window has asked for, the texts that say what happened, and the rules
// of WHEN each snapshot is read. app/gui_remote_mode runs the transport thread and the Win32 window around it.
//
// THREADS: two sides share one RemoteCache and every method locks its own mutex for a short, bounded time (no I/O inside).
//   - window thread (never waits for the pipe): Status()/Settings()/... copy the last snapshot, NoteUiPoll() says which
//     screen is being looked at, Submit() queues an order and answers at once with a sentence, StatusLine() is the text of
//     the status bar.
//   - transport thread (the ONLY one that calls IpcPipeClient): NextOrder()/NextRead() say what to send next, StoreRead() /
//     OnOrderDone() / OnLinkUp() / OnLinkDown() hand back what came.
// Time is always the caller's (`now_ms`, any monotonic origin), so tests drive it with a fake clock.
//
// ORDERS: bounded queue (kQueueCapacity); a full queue answers "cola llena" and drops nothing already queued. With no link,
// Submit answers "Sin conexión con el daemon" at once and queues nothing: a person is told, nothing is lost silently. An order
// whose answer never comes (Timeout) is reported as "no se sabe si se aplicó"; writes are never retried by themselves.
// READS: Status about every second while the window is being polled (kStatusVisibleMs), every 30 s when it is not; the other
// five snapshots only while their screen is polled, once when it opens and again after every order that can change them.
// History also refreshes every kHistoryPeriodMs while open, because the daemon writes the journal on its own.

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "model/ipc_protocol.hpp"
#include "model/status_snapshot.hpp"
#include "session/config_screen.hpp"
#include "session/games_screen.hpp"
#include "session/history_screen.hpp"
#include "session/programs_screen.hpp"
#include "session/settings_screen.hpp"

namespace vegaflow::session::remote {

// ---- Texts (Spanish, shown in the status bar) ------------------------------------------------------------------------
inline constexpr const char* kNoConnection = "Sin conexión con el daemon";
inline constexpr const char* kSent = "Enviado…";
inline constexpr const char* kDone = "Hecho.";
inline constexpr const char* kQueueFull = "Hay demasiadas órdenes esperando al daemon: espera un momento y repite";
inline constexpr const char* kNoRecentData = "Sin datos recientes del daemon";
inline constexpr const char* kAlreadyInFlight = "Ya enviado: esperando la respuesta del daemon";
inline constexpr const char* kBadSnapshot = "El daemon envió datos que la ventana no pudo leer";

// Why the transport could not talk to the daemon: the closed set of windows/ipc_pipe_client's errors, without Windows.
enum class LinkFailure { NotRunning, Busy, AccessDenied, ServerNotTrusted, Timeout, BadReply, Broken };

// The sentence of the "no active daemon" banner: "El daemon no está activo: <reason>".
std::string BannerText(LinkFailure failure);
// Only the reason ("no está iniciado", ...), for the tests and for logs.
const char* FailureReason(LinkFailure failure);
// "El daemon lo rechazó: <reason in Spanish>" for a refused answer; one sentence per Reject, none empty.
std::string RejectText(ipc::Reject reason);
std::string RejectedText(ipc::Reject reason);
// "Hecho: <what was done>" for every write order: two orders must never leave the same text, so the line says which one finished.
std::string DoneText(ipc::Op op);
// What an order that did not get an answer says, by why.
std::string OrderFailedText(LinkFailure failure);

// ---- GUI callbacks -> orders (pure) ------------------------------------------------------------------------------------
// Either a request or a sentence that says why it cannot be sent. Nothing here sends anything or touches the cache.
struct OrderBuild {
    std::optional<ipc::Request> request;
    std::string error; // meaningful when !request
};

OrderBuild BuildSetSetting(const std::string& setting_id, bool on);
OrderBuild BuildConfigNumber(const std::string& id, const std::string& text); // poll_interval: seconds with up to 3 decimals; the others whole numbers
OrderBuild BuildConfigToggle(const std::string& id, bool on);
OrderBuild BuildCategoryAction(const std::string& id, int action); // 0 do not touch, 1 eco only, 2 throttle
OrderBuild BuildException(const std::string& exe, ipc::Action action, bool remove);
OrderBuild BuildManualGame(const std::string& exe, bool remove);
// What the person typed in the per-game resolution row: a whole percent (0 or 50..100), or "global" / nothing to remove the entry.
OrderBuild BuildGameResolution(const std::string& exe, const std::string& text);
OrderBuild BuildGameOrder(ipc::Op op, uint32_t app_id);
OrderBuild BuildNoArgs(ipc::Op op); // purge, isolate, restore affinity, give back all, factory reset, rescan games
OrderBuild BuildUndoOne(uint64_t journal_id);

// The old "toggle" buttons, as "set to the opposite of what the last status shows".
OrderBuild BuildToggleFromStatus(ipc::SettingId id, const StatusSnapshot& status);

// ---- Snapshots --------------------------------------------------------------------------------------------------------
enum class Snap : uint8_t { Status = 0, Settings, History, Config, Programs, Games };
inline constexpr size_t kSnapCount = 6;
ipc::Op ReadOp(Snap snap);
// The inverse of ReadOp: the snapshot a read order answers, nullopt for any op that is not a read.
std::optional<Snap> SnapOf(ipc::Op op);

// What an order can change, so those snapshots are read again after it: a bit per Snap.
uint8_t AffectedSnaps(ipc::Op op);
inline constexpr uint8_t SnapBit(Snap s) { return static_cast<uint8_t>(1u << static_cast<unsigned>(s)); }

// Closing the window: the UI thread may not wait for the pipe (a request can take up to its 8 s deadline). Pure rule:
// join if the thread already ended, wait while under the bound, then let it go (it owns only shared state, never the window's).
inline constexpr uint64_t kShutdownJoinMs = 1000; // closing the window waits at most this for the transport thread
enum class ShutdownStep { Join, Wait, Detach };
inline constexpr ShutdownStep ShutdownAction(bool thread_done, uint64_t waited_ms) {
    return thread_done ? ShutdownStep::Join : (waited_ms < kShutdownJoinMs ? ShutdownStep::Wait : ShutdownStep::Detach);
}

// ---- Constants ---------------------------------------------------------------------------------------------------------
inline constexpr size_t kQueueCapacity = 16;
inline constexpr uint64_t kActiveWindowMs = 5000;   // a screen polled within this long is "open"
inline constexpr uint64_t kStatusVisibleMs = 1000;
inline constexpr uint64_t kStatusHiddenMs = 30000;
inline constexpr uint64_t kHistoryPeriodMs = 5000;
inline constexpr uint64_t kStatusFreshMs = 5000;    // a toggle is computed only from a status newer than this
inline constexpr uint64_t kNoticeMs = 30000;         // how long the answer to an order keeps the status bar
// A read that failed is not asked again at once (a daemon that refuses would be hammered in a tight loop).
inline constexpr uint64_t kReadRetryBaseMs = 250;    // first pause after "no answer"; doubles each time
inline constexpr uint64_t kReadRetryMaxMs = 5000;    // the longest pause
inline constexpr uint64_t kRefusedWaitMs = 5000;     // the daemon said no (Refused, LimitReached...): wait this long
inline constexpr unsigned kBadBodyRetries = 3;       // a body that does not decode is asked again at most this many times

// Why a read did not give a snapshot (BadBody is decided inside StoreRead).
enum class ReadFailure { NoAnswer, Refused };

// Seconds with up to 3 decimals for a millisecond value ("1,05", "1,5", "1"), as the local Configuración screen shows them.
std::string FormatSeconds(uint32_t ms);

class RemoteCache {
public:
    // --- window thread
    StatusSnapshot Status() const;
    bool HasStatus() const;
    // The status in ONE lock: nothing before the first one arrived. Prefer it to HasStatus() + Status() (two takes can disagree).
    std::optional<StatusSnapshot> StatusIfKnown() const;
    SettingsScreenModel Settings() const;
    HistoryScreenModel History() const;
    ConfigScreenModel Config() const;
    ProgramsScreenModel Programs() const;
    GamesScreenModel Games() const;

    // The window looked at this snapshot now (its tab is open, or it is the telemetry tick).
    void NoteUiPoll(Snap snap, uint64_t now_ms);
    // Sentence for the status bar: the "daemon not active" banner while there is no link, else the latest local notice
    // (an order's answer), else the status the daemon reported. Never empty once the link is up and a status arrived.
    std::string StatusLine(uint64_t now_ms) const;
    // A view's own notice (NoteStatus): shown like an order's answer.
    void Note(const std::string& text, uint64_t now_ms);

    struct SubmitResult {
        bool accepted = false;
        std::string text; // what to answer the window at once
    };
    SubmitResult Submit(const OrderBuild& order, uint64_t now_ms);
    // The old toggle buttons: SetSetting with the opposite of the status. Nothing is sent without a status newer than
    // kStatusFreshMs that no write has outdated since (kNoRecentData); a second click while an order for the same setting
    // is queued or unanswered is ignored (kAlreadyInFlight).
    SubmitResult SubmitToggle(ipc::SettingId id, uint64_t now_ms);
    bool LinkUp() const;
    // Why the link is down (nullopt while it is up or before the first failure): what the activation logic needs.
    std::optional<LinkFailure> LinkDownReason() const;
    // The banner text when the link is not up, "" when it is.
    std::string Banner() const;

    // --- transport thread
    std::optional<ipc::Request> NextOrder();                       // FIFO; nullopt when none is waiting
    std::optional<ipc::Request> NextRead(uint64_t now_ms);          // the one read that is due, if any
    // A read answered ok: `body` is the snapshot. False when it could not be decoded (the previous snapshot stays).
    bool StoreRead(Snap snap, const std::vector<uint8_t>& body, uint64_t now_ms);
    // No answer or refused: it stays due, but only after a pause (NoAnswer backs off 250 ms, 500 ms ... up to the cap; Refused waits
    // kRefusedWaitMs). A Status read just goes on its own period.
    void OnReadFailed(Snap snap, ReadFailure why, uint64_t now_ms);
    // The answer to an order: a response (ok or rejected) ...
    void OnOrderAnswered(const ipc::Request& request, const ipc::Response& response, uint64_t now_ms);
    // ... or none (the link failed first). Timeout and BadReply mean "may have been applied"; the others "was not sent".
    void OnOrderFailed(const ipc::Request& request, LinkFailure failure, uint64_t now_ms);
    // An order that got no answer AND the link that failed with it, as one step under one lock (a window thread must never see the
    // link up with the order already forgotten).
    void OnOrderLost(const ipc::Request& request, LinkFailure failure, uint64_t now_ms);
    void OnLinkUp(uint64_t now_ms);
    // The link is down: the banner shows, queued orders are dropped with a sentence each (the last one stays in the bar).
    void OnLinkDown(LinkFailure failure, uint64_t now_ms);
    size_t QueuedOrders() const;

private:
    struct SnapState {
        bool polled = false;
        uint64_t last_poll_ms = 0;
        bool fetched = false;
        uint64_t last_fetch_ms = 0;
        bool dirty = true;
        uint64_t retry_at_ms = 0;  // not asked again before this (a failed read's pause)
        unsigned failures = 0;     // consecutive failed reads: the exponent of the pause
        unsigned bad_bodies = 0;   // consecutive bodies that did not decode
    };

    SubmitResult SubmitLocked(const OrderBuild& order, uint64_t now_ms);
    void ReleaseLocked(const ipc::Request& request);
    void SetNoticeLocked(const std::string& text, uint64_t now_ms);
    void MarkDirtyLocked(uint8_t mask);
    void ReadFailedLocked(Snap snap, ReadFailure why, uint64_t now_ms);
    void OrderFailedLocked(const ipc::Request& request, LinkFailure failure, uint64_t now_ms);
    void LinkDownLocked(LinkFailure failure);
    bool DueLocked(Snap snap, uint64_t now_ms) const;
    std::string BannerLocked() const;

    mutable std::mutex m_;
    SnapState state_[kSnapCount];
    bool link_up_ = false;
    void LinkUpLocked();
    bool ever_failed_ = false;
    size_t dropped_orders_ = 0; // orders dropped while the link was down, for the banner
    LinkFailure failure_ = LinkFailure::NotRunning;
    std::deque<ipc::Request> queue_;
    std::string notice_;
    std::string uncertain_;          // "no se sabe si la orden se aplicó": outranks everything until the status is re-read
    uint32_t inflight_settings_ = 0; // bit per SettingId: queued or sent without an answer yet
    bool status_fresh_ = false;      // false from the answer of a write until the next status is stored
    uint64_t status_at_ms_ = 0;
    uint64_t notice_until_ms_ = 0;

    bool has_status_ = false;
    StatusSnapshot status_;
    SettingsScreenModel settings_;
    HistoryScreenModel history_;
    uint64_t history_revision_ = 0;
    ConfigScreenModel config_;
    ProgramsScreenModel programs_;
    GamesScreenModel games_;
};

} // namespace vegaflow::session::remote
