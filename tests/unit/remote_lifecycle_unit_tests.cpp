// F6.4c unit tests: the pure half of the pipe GUI's life around the daemon (session/remote_lifecycle): the activation states with a
// fake clock and a fake launcher, the close decision and its orders, the bounded drain, and the once-per-session start-up notices.
// Called by tests/test_main.cpp; see tests/test_support.hpp.

#include <chrono>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#include "session/remote_lifecycle.hpp"
#include "fake_file_system.hpp"
#include "../test_support.hpp"

namespace vftest {

namespace {

using namespace vegaflow;
using namespace vegaflow::session;
using namespace vegaflow::session::remote;
using ports::LaunchOutcome;

// What the window does on a click, with the port faked: returns how many times the launcher was called.
struct FakeLauncher final : ports::DaemonLauncher {
    int calls = 0;
    LaunchOutcome outcome = LaunchOutcome::Started;
    LaunchOutcome Launch() override {
        ++calls;
        return outcome;
    }
};

// One click, as the window runs it: BeginActivate says whether to call the launcher, then the result goes back.
void Click(DaemonLifecycle& l, FakeLauncher& port, uint64_t now) {
    if (l.BeginActivate()) l.OnLaunchResult(port.Launch(), now);
}

const std::optional<LinkFailure> kNoPipe = LinkFailure::NotRunning;

bool OrderIs(const std::optional<ipc::Request>& r, ipc::Op op, const ipc::Payload& payload) { return r && r->op == op && r->payload == payload; }

} // namespace

void Test186() {
    // 1. Before the first failure nothing is claimed; the first "no pipe" shows the sentence and the button.
    {
        DaemonLifecycle l;
        l.Observe(false, std::nullopt, 0);
        const bool quiet = l.Message().empty() && l.ButtonLabel().empty();
        l.Observe(false, kNoPipe, 100);
        RecordResult(quiet && l.State() == DaemonState::NoDaemon && l.Message() == "El daemon no está activo" && l.ButtonLabel() == "Activar",
                     "F6.4c lifecycle: no daemon shows the sentence and the Activar button only after a 'no pipe' failure");
    }
    // 2. A failure that is not "no pipe" (untrusted server, busy) must not offer to start another daemon.
    {
        DaemonLifecycle l;
        l.Observe(false, LinkFailure::ServerNotTrusted, 0);
        RecordResult(l.ButtonLabel().empty(), "F6.4c lifecycle: an untrusted server does not offer Activar");
    }
    // 3. One click = one launch; clicking again while launching does nothing (no retry loop).
    {
        DaemonLifecycle l;
        FakeLauncher port;
        l.Observe(false, kNoPipe, 0);
        Click(l, port, 10);
        const bool first = port.calls == 1 && l.State() == DaemonState::Launching && l.Message() == "Activando el daemon…" && l.ButtonLabel().empty();
        Click(l, port, 20);
        Click(l, port, 30);
        for (uint64_t t = 1000; t < 10000; t += 1000) l.Observe(false, kNoPipe, t); // the probe keeps failing: still ONE launch
        RecordResult(first && port.calls == 1 && l.State() == DaemonState::Launching,
                     "F6.4c lifecycle: one click launches once; no second launch while waiting");
    }
    // 4. The link comes up inside the wait: Connected, no message, no button; a late launch result changes nothing.
    {
        DaemonLifecycle l;
        FakeLauncher port;
        l.Observe(false, kNoPipe, 0);
        Click(l, port, 10);
        l.Observe(false, kNoPipe, 5000);
        l.Observe(true, std::nullopt, 6000);
        l.OnLaunchResult(LaunchOutcome::Cancelled, 6001);
        RecordResult(l.State() == DaemonState::Connected && l.Message().empty() && l.ButtonLabel().empty(),
                     "F6.4c lifecycle: the pipe answering inside the wait connects by itself");
    }
    // 5. The UAC is cancelled: "Activación cancelada" and the button is back (a new click is a new attempt).
    {
        DaemonLifecycle l;
        FakeLauncher port;
        port.outcome = LaunchOutcome::Cancelled;
        l.Observe(false, kNoPipe, 0);
        Click(l, port, 10);
        l.Observe(false, kNoPipe, 1000);
        const bool cancelled = l.State() == DaemonState::Cancelled && l.Message() == "Activación cancelada" && l.ButtonLabel() == "Activar";
        port.outcome = LaunchOutcome::Started;
        Click(l, port, 2000);
        RecordResult(cancelled && port.calls == 2 && l.State() == DaemonState::Launching,
                     "F6.4c lifecycle: a cancelled UAC says so and a new click is a new attempt");
    }
    // 6. Launched but the pipe never opens: TimedOut exactly at kLaunchWaitMs after Started, not before.
    {
        DaemonLifecycle l;
        FakeLauncher port;
        l.Observe(false, kNoPipe, 0);
        Click(l, port, 1000); // the UAC took a while to answer: the wait counts from Started
        l.Observe(false, kNoPipe, 1000 + kLaunchWaitMs - 1);
        const bool still = l.State() == DaemonState::Launching;
        l.Observe(false, kNoPipe, 1000 + kLaunchWaitMs);
        RecordResult(still && l.State() == DaemonState::TimedOut && l.Message() == "El daemon no respondió a tiempo" && l.ButtonLabel() == "Activar",
                     "F6.4c lifecycle: gives up after the wait, with the button back");
    }
    // 7. While the UAC prompt is still open (launcher has not answered) the wait has not started: no timeout.
    {
        DaemonLifecycle l;
        l.Observe(false, kNoPipe, 0);
        const bool begun = l.BeginActivate();
        l.Observe(false, kNoPipe, 600000);
        RecordResult(begun && l.State() == DaemonState::Launching, "F6.4c lifecycle: an open UAC prompt never times out");
    }
    // 8. The launcher fails outright: back to NoDaemon with its own sentence; and a daemon that dies after connecting is NoDaemon again.
    {
        DaemonLifecycle l;
        FakeLauncher port;
        port.outcome = LaunchOutcome::Failed;
        l.Observe(false, kNoPipe, 0);
        Click(l, port, 10);
        const bool failed = l.State() == DaemonState::NoDaemon && l.Message() == "No se pudo lanzar el daemon" && l.ButtonLabel() == "Activar";
        l.Observe(true, std::nullopt, 20);
        l.Observe(false, LinkFailure::Busy, 30); // a hiccup keeps the connection state
        const bool hiccup = l.State() == DaemonState::Connected;
        l.Observe(false, kNoPipe, 40);
        RecordResult(failed && hiccup && l.State() == DaemonState::NoDaemon && l.Message() == "El daemon no está activo",
                     "F6.4c lifecycle: launcher failure, then a lost daemon, each with its sentence");
    }
    // 10. The automatic attempt: once per opening, only once a missing daemon was seen.
    {
        DaemonLifecycle l;
        const bool before = !l.ShouldAutoActivate(false); // nothing observed yet
        l.Observe(false, kNoPipe, 0);
        const bool first = l.ShouldAutoActivate(false) && l.State() == DaemonState::Launching;
        const bool again = !l.ShouldAutoActivate(false);
        FakeLauncher port;
        port.outcome = LaunchOutcome::Failed;
        l.OnLaunchResult(port.Launch(), 10);
        l.Observe(false, kNoPipe, 20);
        const bool no_repeat = !l.ShouldAutoActivate(false) && l.ButtonLabel() == "Activar"; // the button stays as the fallback
        RecordResult(before && first && again && no_repeat, "F2 auto-start: one attempt per opening after the first 'no daemon', never repeated after a failure");
    }
    {
        DaemonLifecycle l;
        l.Observe(false, kNoPipe, 0);
        RecordResult(!l.ShouldAutoActivate(true) && l.State() == DaemonState::NoDaemon, "F2 auto-start: never in observe mode");
    }
    {
        DaemonLifecycle l;
        l.Observe(true, std::nullopt, 0); // the daemon was already running when the window opened
        l.Observe(false, kNoPipe, 100);   // and later it went away: no surprise restart
        RecordResult(!l.ShouldAutoActivate(false), "F2 auto-start: not after the daemon was seen connected");
    }
    {
        DaemonLifecycle l;
        l.Observe(false, kNoPipe, 0);
        FakeLauncher port;
        Click(l, port, 5); // a manual click used the opening's attempt
        l.OnLaunchResult(LaunchOutcome::Cancelled, 6);
        RecordResult(!l.ShouldAutoActivate(false) && port.calls == 1, "F2 auto-start: a manual click counts as the attempt (no second UAC)");
    }
    // 9. BeginActivate is refused while connected.
    {
        DaemonLifecycle l;
        l.Observe(true, std::nullopt, 0);
        RecordResult(!l.BeginActivate(), "F6.4c lifecycle: no activation while connected");
    }
}

void Test187() {
    GuiPrefs ask;
    GuiPrefs keep;
    keep.close = CloseMode::Keep;
    GuiPrefs give;
    give.close = CloseMode::GiveBackAndShutdown;
    // 1. The close decision, as a table.
    {
        // Connected always gives back, whatever was saved (a stored close=keep is ignored); no daemon just closes.
        struct Row { bool connected; bool launching; CloseDecision want; };
        const Row rows[] = {{false, false, CloseDecision::CloseNow},       {false, true, CloseDecision::GiveBackAndClose},
                            {true, false, CloseDecision::GiveBackAndClose}, {true, true, CloseDecision::GiveBackAndClose}};
        bool ok = true;
        for (const Row& r : rows)
            for (const GuiPrefs* p : {&ask, &keep, &give}) ok = ok && DecideClose(r.connected, r.launching, *p) == r.want;
        RecordResult(ok, "F2 close: with a daemon connected it always gives back (saved keep ignored); without one it closes at once");
    }
    // 2. The orders: Keep sends nothing; give back = GiveBackAll then ShutdownDaemon(revert_all = true), in that order.
    {
        const auto none = CloseOrders(CloseMode::Keep);
        const auto all = CloseOrders(CloseMode::GiveBackAndShutdown);
        // ShutdownDaemon(revert_all=true) already reverts: a GiveBackAll before it could take >1 s and the shutdown would never leave.
        const bool ok = none.empty() && all.size() == 1 && OrderIs(all[0].request, ipc::Op::ShutdownDaemon, ipc::FlagArgs{true});
        RecordResult(ok, "F6.4c close: 'give back' is ONLY ShutdownDaemon(revert_all=true), no GiveBackAll before it");
        RecordResult(BuildShutdown(false).request && OrderIs(BuildShutdown(false).request, ipc::Op::ShutdownDaemon, ipc::FlagArgs{false}),
                     "F6.4c close: BuildShutdown(false) carries revert_all=false");
    }
    // 3. The drain is bounded by 1 s.
    {
        const bool ok = DrainAction(0, 0) == DrainStep::Done && DrainAction(2, 0) == DrainStep::Wait && DrainAction(1, kCloseDrainMs - 1) == DrainStep::Wait &&
                        DrainAction(1, kCloseDrainMs) == DrainStep::GiveUp && DrainAction(0, 999999) == DrainStep::Done && kCloseDrainMs <= 1000;
        RecordResult(ok, "F6.4c close: waits for the orders at most 1 s, then lets go");
    }
    // 3b. A close during the launch waits for the pipe, bounded.
    {
        const bool ok = CloseLaunchWait(false, 0) == LaunchWaitStep::Wait && CloseLaunchWait(false, kCloseLaunchWaitMs - 1) == LaunchWaitStep::Wait &&
                        CloseLaunchWait(false, kCloseLaunchWaitMs) == LaunchWaitStep::GiveUp && CloseLaunchWait(true, 0) == LaunchWaitStep::Done &&
                        CloseLaunchWait(true, 999999) == LaunchWaitStep::Done && kCloseLaunchWaitMs <= kLaunchWaitMs;
        RecordResult(ok, "F2 close: during a launch it waits for the pipe up to kCloseLaunchWaitMs, then closes anyway");
    }
    // 3c. A close that gave up on a slow UAC launch still sends the shutdown once the daemon connects.
    {
        using S = LateShutdownStep;
        struct Case { DaemonState st; bool started; bool up; uint64_t waited; S want; const char* name; };
        const Case cases[] = {
            {DaemonState::Launching, false, true, 0, S::Send, "link up"},
            {DaemonState::Connected, true, true, 99999, S::Send, "link up, connected"},
            {DaemonState::Launching, false, false, 3000, S::Wait, "UAC open for 3 s"},
            {DaemonState::Launching, false, false, kLateShutdownMaxMs - 1, S::Wait, "UAC open just under the cap"},
            {DaemonState::Launching, false, false, kLateShutdownMaxMs, S::Quit, "UAC open past the cap"},
            {DaemonState::NoDaemon, false, false, 0, S::Quit, "launch failed"},
            {DaemonState::Cancelled, false, false, 0, S::Quit, "UAC refused"},
            {DaemonState::Launching, true, false, kCloseLaunchWaitMs - 1, S::Wait, "launched, pipe not up yet, inside the wait"},
            {DaemonState::Launching, true, false, kCloseLaunchWaitMs, S::Quit, "launched, pipe never came"},
            {DaemonState::Launching, true, false, kCloseLaunchWaitMs + 1, S::Quit, "launched, long past the wait"},
        };
        for (const Case& c : cases) RecordResult(LateShutdown(c.st, c.started, c.up, c.waited) == c.want, std::string("F2 late shutdown: ") + c.name);
    }
    // 4. Notices: each once per session, with the right order behind each button.
    {
        StartupNoticeTracker t;
        StartupPending none;
        const bool empty = !t.Next(none);

        StartupPending p;
        p.unclean_journal_count = 3;
        p.offer_restore_point = true;
        p.config_warning = "config.json tiene un valor fuera de rango";
        auto j = t.Next(p);
        auto r = t.Next(p);
        auto c = t.Next(p);
        auto again = t.Next(p);
        const bool kinds = j && j->kind == NoticeKind::PendingJournal && r && r->kind == NoticeKind::RestorePointOffer && c &&
                           c->kind == NoticeKind::ConfigWarning && !again;
        RecordResult(empty && kinds, "F6.4c notices: journal, restore point and config warning each appear once, in that order");

        bool journal_orders = false, restore_orders = false, config_text = false;
        if (j) {
            bool revert = false, discard = false, later = false;
            for (const auto& ch : j->choices) {
                if (OrderIs(ch.order, ipc::Op::ResolvePendingJournal, ipc::JournalChoiceArgs{ipc::JournalChoice::RevertAll})) revert = true;
                else if (OrderIs(ch.order, ipc::Op::ResolvePendingJournal, ipc::JournalChoiceArgs{ipc::JournalChoice::Discard})) discard = true;
                else if (!ch.order) later = true;
            }
            journal_orders = revert && discard && later && j->body.find("3") != std::string::npos;
        }
        if (r) {
            bool yes = false, no = false, later = false;
            for (const auto& ch : r->choices) {
                if (OrderIs(ch.order, ipc::Op::AnswerRestorePointOffer, ipc::FlagArgs{true})) yes = true;
                else if (OrderIs(ch.order, ipc::Op::AnswerRestorePointOffer, ipc::FlagArgs{false})) no = true;
                else if (!ch.order) later = true;
            }
            restore_orders = yes && no && later;
        }
        if (c) config_text = c->body.find("fuera de rango") != std::string::npos && c->choices.size() == 1 && !c->choices[0].order;
        RecordResult(journal_orders && restore_orders && config_text, "F6.4c notices: every button maps to its order (or only dismisses)");
    }
    // 5. A reconnect (the same pending data again) does not repeat a notice; a notice that is no longer pending is not made up.
    {
        StartupNoticeTracker t;
        StartupPending p;
        p.config_warning = "aviso";
        const bool first = t.Next(p).has_value();
        const bool second = t.Next(p).has_value();
        StartupPending clean;
        RecordResult(first && !second && !t.Next(clean), "F6.4c notices: once per session, nothing for a clean start");
    }
    // 6. A config warning is capped by the protocol; an over-long one still becomes one readable notice (no throw, no empty body).
    {
        StartupNoticeTracker t;
        StartupPending p;
        p.config_warning = std::string(512, 'x');
        auto n = t.Next(p);
        RecordResult(n && !n->body.empty() && !n->title.empty(), "F6.4c notices: a 512-byte warning is shown whole");
    }
    // 7. Safe mode alone is told once; with a pending journal it rides in that notice and is not a second dialog.
    {
        StartupNoticeTracker t;
        StartupPending alone;
        alone.safe_mode = true;
        auto a = t.Next(alone);
        StartupNoticeTracker t2;
        StartupPending with_journal;
        with_journal.safe_mode = true;
        with_journal.unclean_journal_count = 1;
        auto j = t2.Next(with_journal);
        auto extra = t2.Next(with_journal);
        RecordResult(a && a->kind == NoticeKind::SafeMode && j && j->kind == NoticeKind::PendingJournal && !extra,
                     "F6.4c notices: safe mode is one notice, folded into the journal one when both apply");
    }
    // 8. Reset() (the daemon restarted under an open window) lets the same pending data be shown again; before it, not.
    {
        StartupNoticeTracker t;
        StartupPending p;
        p.unclean_journal_count = 2;
        const bool first = t.Next(p).has_value();
        const bool repeat = t.Next(p).has_value();
        t.Reset();
        const bool after_reset = t.Next(p).has_value();
        RecordResult(first && !repeat && after_reset, "F6.4c notices: Reset() shows a notice again for a new daemon");
    }
    // 5. F6.4b review 2 #2: Wake() wakes the idle wait at once (a flag in the predicate, not only a notify); a wake that came before the
    //    wait is not lost; Stop ends every wait.
    {
        IdleWait gate;
        const auto t0 = std::chrono::steady_clock::now();
        std::thread waker([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            gate.Wake();
        });
        gate.Wait(std::chrono::milliseconds(3000));
        const auto woke_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        waker.join();
        gate.Wake(); // before the wait: must not be lost
        const auto t1 = std::chrono::steady_clock::now();
        gate.Wait(std::chrono::milliseconds(3000));
        const auto early_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t1).count();
        const auto t2 = std::chrono::steady_clock::now();
        gate.Wait(std::chrono::milliseconds(60)); // nothing woke it: the whole tick passes
        const auto idle_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t2).count();
        gate.Stop();
        const auto t3 = std::chrono::steady_clock::now();
        gate.Wait(std::chrono::milliseconds(3000));
        const auto stop_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t3).count();
        RecordResult(woke_ms < 1000 && early_ms < 500 && idle_ms >= 50 && gate.Stopped() && stop_ms < 500,
                     "Test 187: Wake() ends the idle wait now (also when it came first); an idle tick still waits; Stop ends every wait");
    }
    // 6. F6.4b review 2 #3: experimental.on is read strictly (exact content), anything else is OFF; the path never gets a doubled backslash.
    {
        FakeFileSystem fs;
        const std::wstring p = L"C:\\Users\\a\\AppData\\Local\\VegaFlow\\experimental.on";
        const bool missing = !LoadExperimentalMark(fs, p);
        fs.files[p] = "on\n";
        const bool exact = LoadExperimentalMark(fs, p);
        bool others_off = true;
        for (const char* junk : {"", "off\n", "on", "on\nmore", "ON\n", "\xff\xfe", "on\r\n"}) {
            fs.files[p] = junk;
            others_off = others_off && !LoadExperimentalMark(fs, p);
        }
        fs.files[p] = "on\n";
        fs.unreadable.insert(p); // a directory, a locked file: exists but cannot be read
        const bool unreadable_off = !LoadExperimentalMark(fs, p);
        const bool empty_path = !LoadExperimentalMark(fs, L"");
        const bool paths = JoinLocalPref(L"C:\\L", L"x") == L"C:\\L\\VegaFlow\\x" && JoinLocalPref(L"C:\\L\\", L"x") == L"C:\\L\\VegaFlow\\x" &&
                           JoinLocalPref(L"C:\\L\\\\", L"x") == L"C:\\L\\VegaFlow\\x" && JoinLocalPref(L"", L"x").empty() && JoinLocalPref(L"\\", L"x").empty();
        RecordResult(missing && exact && others_off && unreadable_off && empty_path && paths,
                     "Test 187: experimental.on is ON only with the exact content 'on\\n' (garbage, empty, directory, unreadable = off); LOCALAPPDATA trailing backslashes are trimmed");
    }
}

// Review 2 of the F6 security patches (A): the daemon refuses a write that follows an equal one within 100 ms, so the transport spaces
// writes of the same op by 110 ms (other ops are free) and a LimitReached answer is asked again once, never twice.
void Test199() {
    OrderPacer p;
    const bool first_free = p.DelayMs(ipc::Op::SetSetting, 1000) == 0;
    p.OnSent(ipc::Op::SetSetting, 1000);
    const bool back_to_back = p.DelayMs(ipc::Op::SetSetting, 1000) == kSameOpGapMs;
    const bool partial = p.DelayMs(ipc::Op::SetSetting, 1040) == kSameOpGapMs - 40;
    const bool exact = p.DelayMs(ipc::Op::SetSetting, 1000 + kSameOpGapMs) == 0;
    const bool other_op_free = p.DelayMs(ipc::Op::ExcludeGame, 1000) == 0;
    const bool clock_back = p.DelayMs(ipc::Op::SetSetting, 500) == 0;
    p.OnSent(ipc::Op::ExcludeGame, 1050);
    p.OnSent(ipc::Op::SetSetting, 2000); // the stamp moves forward
    const bool restamped = p.DelayMs(ipc::Op::SetSetting, 2010) == kSameOpGapMs - 10 && p.DelayMs(ipc::Op::ExcludeGame, 1050 + kSameOpGapMs) == 0;
    ipc::Response limit;
    limit.ok = false;
    limit.reason = ipc::Reject::LimitReached;
    ipc::Response refused = limit;
    refused.reason = ipc::Reject::Refused;
    ipc::Response ok;
    const bool retry_rules = OrderPacer::ShouldRetry(limit, false) && !OrderPacer::ShouldRetry(limit, true) &&
                             !OrderPacer::ShouldRetry(refused, false) && !OrderPacer::ShouldRetry(ok, false);
    RecordResult(first_free && back_to_back && partial && exact && other_op_free && clock_back && restamped && retry_rules && kLimitRetryMs == 250,
                 "Test 199: the transport spaces writes of the same op by >= 110 ms (other ops free) and retries a LimitReached answer once, after 250 ms");
}

// Review 3 of the F6 security patches: two orders in a row that both get LimitReached must both end with a final answer, in order, and
// none stays in flight (the transport loop below mirrors TransportRun: no new order while a retry is held).
void Test201() {
    std::vector<ipc::Request> queue;
    ipc::Request a; a.op = ipc::Op::SetSetting;
    ipc::Request b; b.op = ipc::Op::ExcludeGame;
    queue.push_back(a);
    queue.push_back(b);
    ipc::Response limit;
    limit.ok = false;
    limit.reason = ipc::Reject::LimitReached;
    LimitRetryHold hold;
    std::vector<ipc::Op> answered; // final answers, in the order they came
    uint64_t now = 0;
    size_t sends = 0;
    for (int tick = 0; tick < 100 && (!queue.empty() || hold.Pending()); ++tick, now += 50) {
        if (auto again = hold.TakeDue(now)) { // retried send: the daemon still says LimitReached, and a retried order is answered as is
            ++sends;
            answered.push_back(again->req.op);
            continue;
        }
        if (hold.CanTakeOrder() && !queue.empty()) {
            const ipc::Request r = queue.front();
            queue.erase(queue.begin());
            ++sends;
            if (OrderPacer::ShouldRetry(limit, false)) hold.Hold(r, limit, now + kLimitRetryMs);
            else answered.push_back(r.op);
        }
    }
    const bool both_in_order = answered.size() == 2 && answered[0] == ipc::Op::SetSetting && answered[1] == ipc::Op::ExcludeGame;
    LimitRetryHold closing;
    closing.Hold(a, limit, 1000);
    const bool early_none = !closing.TakeDue(999).has_value() && !closing.CanTakeOrder();
    const auto drained = closing.Drain();
    const bool drain_ok = drained && drained->req.op == ipc::Op::SetSetting && closing.CanTakeOrder() && !closing.Pending();
    RecordResult(both_in_order && !hold.Pending() && queue.empty() && sends == 4 && early_none && drain_ok,
                 "Test 201: two orders that both get LimitReached each end with a final answer, in order, and none stays in flight");
}

} // namespace vftest
