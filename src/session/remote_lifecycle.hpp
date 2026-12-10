#pragma once
// F6.4c: the pure half of the pipe GUI's life around the daemon: starting it, asking what to do on close, start-up notices.
// No Windows, no threads, no I/O: the window and app/gui_remote_mode call it, and tests drive it with a fake clock.
//
//   Starting the daemon   DaemonLifecycle (states NoDaemon / Launching / Connected / Cancelled / TimedOut). One click on "Activar"
//                         = one launch attempt (BeginActivate returns true once); no retry loop. After a successful launch the
//                         transport's own status reads are the probe: the lifecycle waits kLaunchWaitMs for the link and then gives up.
//   Closing               DecideClose + CloseOrders: with no daemon the window just closes; with one it always gives everything back
//                         and shuts it down, without asking; "give everything back" = ShutdownDaemon(revert_all=true) ALONE (it reverts by itself; a
//                         GiveBackAll before it could take >1 s and the shutdown would never leave). DrainAction bounds how
//                         long the close waits for those orders to leave (the UI thread never waits for the pipe longer than 1 s).
//   Start-up notices      StartupNoticeTracker: what GetStatus says is pending (journal, restore point, config warning), each shown
//                         once per session with the order its buttons send.

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "model/ipc_protocol.hpp"
#include "model/status_snapshot.hpp"
#include "ports/daemon_launcher.hpp"
#include "ports/file_system.hpp"
#include "session/gui_prefs.hpp"
#include "session/remote_cache.hpp"

namespace vegaflow::session::remote {

// ---- The transport thread's idle wait ---------------------------------------------------------------------------------
// Wake() sets a flag that the wait's predicate reads (a bare notify would be ignored: the predicate was still false), so a wake that
// comes before the wait is not lost either. One waiter.
class IdleWait {
public:
    void Wake() {
        { std::lock_guard<std::mutex> l(m_); woken_ = true; }
        cv_.notify_all();
    }
    void Stop() {
        { std::lock_guard<std::mutex> l(m_); stopped_ = true; }
        cv_.notify_all();
    }
    bool Stopped() const { std::lock_guard<std::mutex> l(m_); return stopped_; }
    // Returns when woken or stopped, or after `tick`; consumes the wake.
    void Wait(std::chrono::milliseconds tick) {
        std::unique_lock<std::mutex> l(m_);
        cv_.wait_for(l, tick, [&] { return woken_ || stopped_; });
        woken_ = false;
    }

private:
    mutable std::mutex m_;
    std::condition_variable cv_;
    bool woken_ = false;
    bool stopped_ = false;
};

// ---- The pace of the write orders ---------------------------------------------------------------------------------------
// The daemon refuses a write order that follows an equal one within 100 ms (Reject::LimitReached, ControlSurface kCooldownWrite), so
// the transport spaces two writes of the SAME op by kSameOpGapMs and, if the daemon still answers LimitReached, asks again ONCE after
// kLimitRetryMs instead of dropping the order. Pure: the clock is a parameter.
inline constexpr uint64_t kSameOpGapMs = 110;
inline constexpr uint64_t kLimitRetryMs = 250;

class OrderPacer {
public:
    // How long until a write of `op` may leave (0 = now). A clock that went back counts as "waited long enough".
    uint64_t DelayMs(ipc::Op op, uint64_t now_ms) const;
    void OnSent(ipc::Op op, uint64_t now_ms);
    // True when the answer is the daemon's cooldown/rate limit and the order was not retried yet.
    static bool ShouldRetry(const ipc::Response& response, bool already_retried);

private:
    std::vector<std::pair<ipc::Op, uint64_t>> last_sent_;
};

// The ONE order that got LimitReached and waits for its second try. While it waits the transport takes no other order from the queue:
// a second LimitReached would otherwise overwrite it and the first order would never be answered (stuck "in flight").
class LimitRetryHold {
public:
    struct Held { ipc::Request req; ipc::Response last; uint64_t due_ms = 0; };
    bool CanTakeOrder() const { return !held_.has_value(); }
    bool Pending() const { return held_.has_value(); }
    void Hold(const ipc::Request& req, const ipc::Response& last, uint64_t due_ms) { held_ = Held{req, last, due_ms}; }
    // The held order once its time has come (and releases it); nullopt before that or when nothing is held.
    std::optional<Held> TakeDue(uint64_t now_ms) {
        if (!held_ || now_ms < held_->due_ms) return std::nullopt;
        std::optional<Held> out = std::move(held_);
        held_.reset();
        return out;
    }
    // Closing: the held order, whatever its time.
    std::optional<Held> Drain() { std::optional<Held> out = std::move(held_); held_.reset(); return out; }

private:
    std::optional<Held> held_;
};

// ---- The window's own "experimental" choice: %LOCALAPPDATA%\VegaFlow\experimental.on ----------------------------------------
inline constexpr const char* kExperimentalMarkContent = "on\n";
// ON only when the file reads (through the sandboxed read) with exactly that content; missing, empty, "off", garbage, a directory,
// a file that cannot be read = OFF.
bool LoadExperimentalMark(FileSystem& fs, const std::wstring& path);
// <local_app_data>\VegaFlow\<name>, trimming trailing backslashes/slashes of the base; empty when the base is empty or only separators.
std::wstring JoinLocalPref(const std::wstring& local_app_data, const std::wstring& name);

// ---- Starting the daemon ----------------------------------------------------------------------------------------------
inline constexpr uint64_t kLaunchWaitMs = 15000; // after a launch, how long the pipe may stay silent before "no respondió"
inline constexpr const char* kDaemonInactive = "El daemon no está activo";
inline constexpr const char* kDaemonLaunching = "Activando el daemon…";
inline constexpr const char* kActivationCancelled = "Activación cancelada";
inline constexpr const char* kActivationTimedOut = "El daemon no respondió a tiempo";
inline constexpr const char* kActivationFailed = "No se pudo lanzar el daemon";
inline constexpr const char* kActivateLabel = "Activar";

enum class DaemonState { NoDaemon, Launching, Connected, Cancelled, TimedOut };

class DaemonLifecycle {
public:
    // Called on every window tick with what the cache knows: the link and, when it is down, why (nullopt = nothing tried yet).
    void Observe(bool link_up, std::optional<LinkFailure> failure, uint64_t now_ms);
    // The button was clicked: true means "launch now" and is returned once per click (never while one is in progress).
    bool BeginActivate();
    // The window's one automatic attempt per opening: true once, when no daemon is running and nobody clicked yet, and it has already
    // begun the activation (the caller launches like a click does). Never with `observe_only`, never after the daemon was seen up
    // (it was already running when the window opened), and a failed or cancelled attempt is not repeated: the button is the fallback.
    bool ShouldAutoActivate(bool observe_only);
    // The launcher's answer. Ignored unless a launch is in progress (the link may have come up on its own meanwhile).
    void OnLaunchResult(ports::LaunchOutcome outcome, uint64_t now_ms);

    DaemonState State() const { return state_; }
    // The launcher answered Started (the elevated task is running) and the pipe has not been seen yet.
    bool LaunchStarted() const { return state_ == DaemonState::Launching && deadline_ms_.has_value(); }
    // The sentence to show next to the button ("" while connected or before the first try).
    std::string Message() const;
    // "Activar" when a click may launch the daemon, else "".
    std::string ButtonLabel() const;

private:
    DaemonState state_ = DaemonState::NoDaemon;
    bool observed_ = false;     // a link failure has been seen
    bool not_running_ = false;  // the last failure was "no pipe": only then is launching the daemon the answer
    bool launch_failed_ = false;
    bool auto_done_ = false;    // the automatic attempt was used, or a click / a running daemon made it pointless
    std::optional<uint64_t> deadline_ms_; // set when the launcher reports Started
};

// ---- Closing ----------------------------------------------------------------------------------------------------------
enum class CloseDecision {
    CloseNow,         // no daemon connected: nothing to send
    GiveBackAndClose, // give everything back and shut the daemon down
};
// A launch in progress counts like a connected daemon: the task already started it and its pipe is about to open, so closing now
// would leave an elevated daemon running without a window.
// `prefs` is only kept so the saved file format keeps reading: a stored close=keep is ignored on purpose.
CloseDecision DecideClose(bool daemon_connected, bool launch_in_progress, const GuiPrefs& prefs);

// How long a close that found the daemon still launching waits for its pipe (the daemon opens it in ~2 s) before it gives up and
// closes anyway: the window never hangs longer than this.
inline constexpr uint64_t kCloseLaunchWaitMs = 5000;
enum class LaunchWaitStep { Done, Wait, GiveUp };
inline constexpr LaunchWaitStep CloseLaunchWait(bool link_up, uint64_t waited_ms) {
    return link_up ? LaunchWaitStep::Done : (waited_ms < kCloseLaunchWaitMs ? LaunchWaitStep::Wait : LaunchWaitStep::GiveUp);
}

// A close that gave up while the UAC prompt was still open keeps the process alive (no window) until the daemon connects, so the
// shutdown is not lost. `launch_started`: the launcher already answered Started. `waited_ms`: time in the current phase (since the
// close gave up while the UAC is open; since the launch started once it has).
inline constexpr uint64_t kLateShutdownMaxMs = 120000; // an unanswered UAC prompt never holds the process longer than this
enum class LateShutdownStep { Wait, Send, Quit };
inline constexpr LateShutdownStep LateShutdown(DaemonState launch_state, bool launch_started, bool link_up, uint64_t waited_ms) {
    if (link_up) return LateShutdownStep::Send;
    if (launch_state != DaemonState::Launching) return LateShutdownStep::Quit; // failed, refused or timed out: nothing will connect
    const uint64_t cap = launch_started ? kCloseLaunchWaitMs : kLateShutdownMaxMs;
    return waited_ms < cap ? LateShutdownStep::Wait : LateShutdownStep::Quit;
}

OrderBuild BuildShutdown(bool revert_all);
// The orders a close sends, in order: nothing to keep; ShutdownDaemon(revert_all=true) alone to give back (the daemon reverts everything itself).
std::vector<OrderBuild> CloseOrders(CloseMode mode);

// How long a close waits for its orders to leave: done when nothing is left, give up after kCloseDrainMs.
inline constexpr uint64_t kCloseDrainMs = 1000;
enum class DrainStep { Done, Wait, GiveUp };
inline constexpr DrainStep DrainAction(size_t orders_left, uint64_t waited_ms) {
    return orders_left == 0 ? DrainStep::Done : (waited_ms < kCloseDrainMs ? DrainStep::Wait : DrainStep::GiveUp);
}

// ---- Start-up notices -------------------------------------------------------------------------------------------------
enum class NoticeKind { PendingJournal, RestorePointOffer, ConfigWarning, SafeMode };

struct NoticeChoice {
    std::string label;
    std::optional<ipc::Request> order; // nullopt: the button only dismisses the notice
};

struct StartupNotice {
    NoticeKind kind = NoticeKind::ConfigWarning;
    std::string title;
    std::string body;
    std::vector<NoticeChoice> choices; // never empty; the last one is the "later" / "understood" way out
};

OrderBuild BuildPendingJournalChoice(ipc::JournalChoice choice);
OrderBuild BuildRestorePointAnswer(bool accepted);

class StartupNoticeTracker {
public:
    // The next notice that is pending in `startup` and was not shown yet in this session; nullopt when there is none.
    // Returning a notice marks it shown, so the caller shows it once even when the daemon reconnects.
    std::optional<StartupNotice> Next(const StartupPending& startup);
    // A new daemon instance: its start-up questions are asked afresh.
    void Reset() { shown_ = 0; }

private:
    uint8_t shown_ = 0; // a bit per NoticeKind
};

} // namespace vegaflow::session::remote
