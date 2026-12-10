// E2.4 unit tests: the event-driven daemon loop (session/wake_loop) with a scripted EventSource and a fake clock.
// Called by tests/test_main.cpp; see tests/test_support.hpp.

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "session/wake_loop.hpp"
#include "../test_support.hpp"

namespace vftest {

namespace {

using namespace vegaflow;
using namespace vegaflow::session;
using std::chrono::milliseconds;

struct FakeClock final : Clock {
    std::chrono::steady_clock::time_point now{};
    std::chrono::steady_clock::time_point Now() const override { return now; }
    int64_t Ms() const { return std::chrono::duration_cast<milliseconds>(now.time_since_epoch()).count(); }
};

// Events at fixed milliseconds; WaitForWake moves the fake clock to the next event or to the timeout.
// After the script ends it returns Stop (as many times as it is asked).
class ScriptedEvents final : public EventSource {
public:
    struct Ev { int64_t at_ms; WakeReason reason; };
    ScriptedEvents(FakeClock& c, std::vector<Ev> s, bool active = true) : clock_(c), script_(std::move(s)), active_(active) {}
    WakeReason WaitForWake(uint32_t timeout_ms) override {
        timeouts.push_back(timeout_ms);
        const int64_t deadline = clock_.Ms() + timeout_ms;
        if (next_ < script_.size() && script_[next_].at_ms <= deadline) {
            const Ev e = script_[next_++];
            if (e.at_ms > clock_.Ms()) clock_.now = std::chrono::steady_clock::time_point(milliseconds(e.at_ms));
            if (e.reason == WakeReason::Command && on_command) on_command();
            return e.reason;
        }
        if (next_ >= script_.size()) return WakeReason::Stop;
        clock_.now = std::chrono::steady_clock::time_point(milliseconds(deadline));
        return WakeReason::Timer;
    }
    bool EventsActive() const override { return active_; }
    std::vector<uint32_t> timeouts;
    std::function<void()> on_command;  // a request is left in the mailbox at the moment Command is returned
private:
    FakeClock& clock_;
    std::vector<Ev> script_;
    size_t next_ = 0;
    bool active_;
};

struct Run {
    int iterations = 0, cleanups = 0, device_checks = 0, power_seen = 0, device_seen = 0, adapter_reads = 0;
    std::vector<int64_t> at;
    std::vector<std::string> logs;
    bool game = false;
    bool stop_flag = false;
    bool close_game_on_second = false;
};

Run Drive(ScriptedEvents& ev, FakeClock& clock, uint32_t poll_ms, bool game_at_start = false, bool game_ends_after_first = false) {
    Run r;
    r.game = game_at_start;
    WakeLoopHooks h;
    h.should_stop = [&] { return r.stop_flag; };
    h.game_active = [&] { return r.game; };
    h.iterate = [&](const WakeSet& s, bool check) {
        ++r.iterations;
        r.at.push_back(clock.Ms());
        if (check) ++r.adapter_reads;
        if (s.device) ++r.device_seen;
        if (s.power) ++r.power_seen;
        if (game_ends_after_first) r.game = false;
    };
    h.cleanup = [&] { ++r.cleanups; };
    h.log = [&](const std::string& m) { r.logs.push_back(m); };
    RunWakeLoop(ev, clock, poll_ms, h);
    return r;
}

} // namespace

// E2.4
void Test114() {
    using E = ScriptedEvents::Ev;
    using W = WakeReason;

    { // 1. no game, no events for 29 s: 0 iterations, one wait of 30 s at most
        FakeClock c; ScriptedEvents ev(c, {{29000, W::Stop}});
        const Run r = Drive(ev, c, 2500);
        RecordResult(r.iterations == 0 && r.cleanups == 1 && ev.timeouts.size() == 1 && ev.timeouts[0] == kIdleSafetyNetMs,
                     "Test 114.1: no game and no events for 29 s -> 0 iterations", std::to_string(r.iterations));
    }
    { // 2. Foreground -> one immediate iteration
        FakeClock c; ScriptedEvents ev(c, {{1000, W::Foreground}});
        const Run r = Drive(ev, c, 2500);
        RecordResult(r.iterations == 1 && r.at[0] == 1000, "Test 114.2: Foreground -> one iteration right away", std::to_string(r.at.empty() ? -1 : r.at[0]));
    }
    { // 3. game active -> the timer is poll_interval_ms (2500)
        FakeClock c; ScriptedEvents ev(c, {{2500, W::Timer}});
        const Run r = Drive(ev, c, 2500, true);
        RecordResult(!ev.timeouts.empty() && ev.timeouts[0] == 2500, "Test 114.3: game active -> 2500 ms timer", std::to_string(ev.timeouts.empty() ? 0 : ev.timeouts[0]));
    }
    { // 4. game closes -> back to the 30 s safety net
        FakeClock c; ScriptedEvents ev(c, {{500, W::Foreground}, {40000, W::Stop}});
        const Run r = Drive(ev, c, 2500, true, true);
        RecordResult(ev.timeouts.size() >= 2 && ev.timeouts[0] == 2500 && ev.timeouts[1] == kIdleSafetyNetMs,
                     "Test 114.4: game closed -> 30 s safety net", std::to_string(ev.timeouts.size() > 1 ? ev.timeouts[1] : 0));
    }
    { // 5. storm: 50 Foreground in 1 s -> at most one iteration per 250 ms, the events are not lost
        std::vector<E> s;
        for (int i = 0; i < 50; ++i) s.push_back({i * 20, W::Foreground});
        s.push_back({990, W::Device});
        s.push_back({5000, W::Stop});
        FakeClock c; ScriptedEvents ev(c, s);
        const Run r = Drive(ev, c, 2500);
        bool gaps_ok = true;
        for (size_t i = 1; i < r.at.size(); ++i) gaps_ok = gaps_ok && r.at[i] - r.at[i - 1] >= kMinWakeGapMs;
        RecordResult(gaps_ok && r.iterations >= 1 && r.iterations <= 5 && r.device_seen == 1,
                     "Test 114.5: 50 Foreground in 1 s collapse to <= 1 iteration per 250 ms", std::to_string(r.iterations) + " iterations");
    }
    { // 6. Device -> the iteration reads the adapters; a Timer-only wake with a game does not
        FakeClock c; ScriptedEvents ev(c, {{1000, W::Device}, {3500, W::Timer}, {5000, W::Stop}});
        const Run r = Drive(ev, c, 2500, true);
        RecordResult(r.iterations == 2 && r.device_seen == 1 && r.adapter_reads == 1,
                     "Test 114.6a: Device -> adapters re-read; the game timer tick does not read them", std::to_string(r.adapter_reads));
    }
    { // 7. Power reaches the iteration (daemon_loop rebuilds the static policy from it)
        FakeClock c; ScriptedEvents ev(c, {{1000, W::Power}, {2000, W::Stop}});
        const Run r = Drive(ev, c, 2500);
        RecordResult(r.iterations == 1 && r.power_seen == 1, "Test 114.7: Power -> iteration flagged as power change");
    }
    { // 8. Stop while waiting -> exit with one cleanup, no iteration
        FakeClock c; ScriptedEvents ev(c, {{100, W::Stop}});
        const Run r = Drive(ev, c, 2500);
        RecordResult(r.iterations == 0 && r.cleanups == 1, "Test 114.8: Stop while waiting -> cleanup runs");
        // Stop arriving inside the coalescing gap also ends the loop and cleans up once.
        FakeClock c2; ScriptedEvents ev2(c2, {{0, W::Foreground}, {50, W::Foreground}, {100, W::Stop}});
        const Run r2 = Drive(ev2, c2, 2500);
        RecordResult(r2.iterations == 1 && r2.cleanups == 1, "Test 114.8b: Stop inside the 250 ms gap -> one cleanup");
    }
    { // 9. hooks failed -> 1500 ms polling, one warning, adapters read every tick
        FakeClock c; ScriptedEvents ev(c, {{4600, W::Stop}}, false);
        const Run r = Drive(ev, c, 2500);
        RecordResult(r.iterations == 3 && r.adapter_reads == 3 && r.logs.size() == 1 && ev.timeouts[0] == kPollFallbackMs,
                     "Test 114.9: hook failure -> 1500 ms polling with a log warning", std::to_string(r.iterations) + " ticks");
    }
    { // 10. session 0 warns, a desktop session does not
        RecordResult(NoDesktopWarning(0) != nullptr && NoDesktopWarning(1) == nullptr, "Test 114.10: session 0 warning");
    }
    { // 11. Stop twice in a row -> one cleanup
        FakeClock c; ScriptedEvents ev(c, {{100, W::Stop}, {100, W::Stop}});
        const Run r = Drive(ev, c, 2500);
        RecordResult(r.cleanups == 1 && ev.timeouts.size() == 1, "Test 114.11: Stop twice -> one cleanup");
        // The console handler (should_stop) ends the loop the same way.
        FakeClock c2; ScriptedEvents ev2(c2, {});
        Run r2; r2.stop_flag = true;
        WakeLoopHooks h; h.should_stop = [&] { return r2.stop_flag; }; h.game_active = [] { return false; };
        h.iterate = [](const WakeSet&, bool) {}; h.cleanup = [&] { ++r2.cleanups; };
        RunWakeLoop(ev2, c2, 2500, h);
        RecordResult(r2.cleanups == 1 && ev2.timeouts.empty(), "Test 114.11b: should_stop set -> no wait, one cleanup");
    }
    { // 12. poll_interval_ms at the minimum (250), and below it, is never a 0 ms wait
        FakeClock c; ScriptedEvents ev(c, {{250, W::Timer}, {500, W::Timer}, {600, W::Stop}});
        Drive(ev, c, 250, true);
        FakeClock c2; ScriptedEvents ev2(c2, {{10, W::Stop}});
        Drive(ev2, c2, 0, true);
        RecordResult(ev.timeouts[0] == 250 && ev2.timeouts[0] == kMinWakeGapMs, "Test 114.12: poll 250 respected, never a 0 ms wait");
    }
}

// F6.3c: WakeReason::Command drains the mailbox on the loop thread and is not an optimization iteration.
void Test180() {
    using W = WakeReason;
    // `queued` models the mailbox: the fake leaves a request when it returns Command, drain_commands takes it.
    struct Probe {
        int queued = 0, drains = 0, iterations = 0, served = 0;
        int waits_when_queued = -1, waits_when_served = -1;  // WaitForWake calls at the moment of each
        std::vector<int64_t> iter_at;
    };
    auto drive = [](ScriptedEvents& ev, FakeClock& c, Probe& p, uint32_t poll_ms, bool game, bool with_hook,
                    std::function<bool()> stop = [] { return false; }, std::function<void()> in_drain = nullptr) {
        ev.on_command = [&] { ++p.queued; p.waits_when_queued = static_cast<int>(ev.timeouts.size()); };
        WakeLoopHooks h;
        h.should_stop = stop;
        h.game_active = [&] { return game; };
        h.iterate = [&](const WakeSet&, bool) { ++p.iterations; p.iter_at.push_back(c.Ms()); };
        if (with_hook) h.drain_commands = [&] {
            ++p.drains;
            if (p.queued > 0) { p.served += p.queued; p.queued = 0; p.waits_when_served = static_cast<int>(ev.timeouts.size()); }
            if (in_drain) in_drain();
        };
        RunWakeLoop(ev, c, poll_ms, h);
    };
    { // 1. Command -> served BEFORE the next wait, no iteration, and the wait goes on to the SAME deadline (29 s left of 30 s)
        FakeClock c; ScriptedEvents ev(c, {{1000, W::Command}, {2000, W::Stop}});
        Probe p;
        drive(ev, c, p, 2500, false, true);
        RecordResult(p.served == 1 && p.iterations == 0 && p.waits_when_served == p.waits_when_queued &&
                         ev.timeouts.size() >= 2 && ev.timeouts[1] == kIdleSafetyNetMs - 1000,
                     "Test 180.1: Command -> request served before the next wait, no iteration, the wait resumes to the same deadline",
                     std::to_string(p.served) + " served, " + std::to_string(p.iterations) + " iterations");
    }
    { // 2. the drain also runs once per turn, without any Command event
        FakeClock c; ScriptedEvents ev(c, {{1000, W::Foreground}, {2000, W::Stop}});
        Probe p;
        drive(ev, c, p, 2500, false, true);
        RecordResult(p.drains >= 2 && p.iterations == 1, "Test 180.2: drain_commands also runs on every turn of the loop",
                     std::to_string(p.drains) + " drains");
    }
    { // 3. no drain hook (no --ipc): Command is harmless and still no iteration
        FakeClock c; ScriptedEvents ev(c, {{1000, W::Command}, {2000, W::Stop}});
        Probe p;
        drive(ev, c, p, 2500, false, false);
        RecordResult(p.drains == 0 && p.iterations == 0, "Test 180.3: null drain_commands -> Command is ignored without a crash");
    }
    { // 4. commands arriving all the time do not starve the heartbeat: the game timer still fires at its deadline
        std::vector<ScriptedEvents::Ev> s;
        for (int t = 100; t < 2500; t += 100) s.push_back({t, W::Command});
        s.push_back({2500, W::Timer});
        s.push_back({3000, W::Stop});
        FakeClock c; ScriptedEvents ev(c, s);
        Probe p;
        drive(ev, c, p, 2500, true, true);
        RecordResult(p.iterations >= 1 && !p.iter_at.empty() && p.iter_at[0] <= 2500 && p.served == 24,
                     "Test 180.4: a stream of Command wakes does not delay the game iteration past its timer",
                     std::to_string(p.iterations) + " iterations, first at " + std::to_string(p.iter_at.empty() ? -1 : p.iter_at[0]));
    }
    { // 5. Command inside the coalescing gap is served at once (before the next wait) and adds no iteration
        FakeClock c; ScriptedEvents ev(c, {{0, W::Foreground}, {100, W::Foreground}, {200, W::Command}, {400, W::Stop}});
        Probe p;
        drive(ev, c, p, 2500, false, true);
        RecordResult(p.served == 1 && p.iterations == 2 && p.waits_when_served == p.waits_when_queued,
                     "Test 180.5: Command during the 250 ms gap is served before the next wait; only the two Foreground wakes iterate",
                     std::to_string(p.served) + " served, " + std::to_string(p.iterations) + " iterations");
    }
    { // 6. a stop requested INSIDE drain_commands during the gap: no extra iteration after it (ShutdownDaemon)
        FakeClock c; ScriptedEvents ev(c, {{0, W::Foreground}, {100, W::Foreground}, {200, W::Command}, {400, W::Timer}});
        Probe p;
        bool stop = false;
        drive(ev, c, p, 2500, false, true, [&] { return stop; }, [&] { if (p.queued == 0 && p.served > 0) stop = true; });
        RecordResult(p.iterations == 1 && stop, "Test 180.6: stop set inside drain_commands in the gap -> no iteration after it",
                     std::to_string(p.iterations) + " iterations");
    }
    { // 7. a stop requested by the per-turn drain ends the loop without waiting for the 30 s net
        FakeClock c; ScriptedEvents ev(c, {{1000, W::Command}, {2000, W::Timer}});
        Probe p;
        bool stop = false;
        drive(ev, c, p, 2500, false, true, [&] { return stop; }, [&] { if (p.served > 0) stop = true; });
        RecordResult(stop && ev.timeouts.size() == 1, "Test 180.7: stop set by a served request ends the loop before another wait",
                     std::to_string(ev.timeouts.size()) + " waits");
    }
    { // 8. what the cleanup reverts: without --ipc exactly today's rules; with --ipc always, even in safe mode or without a game
        struct Row { bool safe, game, ipc; bool cpu, dps, system, report; };
        const Row rows[] = {
            // safe game  ipc    cpu    dps    system report
            {false, true,  false, true,  true,  true,  true },   // today: game running
            {false, false, false, false, false, true,  false},   // today: no game
            {true,  true,  false, false, false, false, false},   // today: --observe reverts nothing
            {true,  false, false, false, false, false, false},
            {false, false, true,  true,  false, true,  false},   // --ipc: orders may have isolated processes
            {true,  false, true,  true,  false, true,  false},   // --ipc + --observe: orders still change state
            {true,  true,  true,  true,  true,  true,  false},
            {false, true,  true,  true,  true,  true,  true },
        };
        bool ok = true;
        for (const Row& r : rows) {
            const ShutdownReverts x = PlanShutdownReverts(r.safe, r.game, r.ipc);
            ok = ok && x.cpu_affinity == r.cpu && x.priority_separation == r.dps && x.system_tweaks == r.system && x.session_report == r.report;
        }
        RecordResult(ok, "Test 180.8: cleanup plan: unchanged without --ipc; with --ipc it always reverts, also in safe mode and with no game");
    }
}

// Security review F6 #3: GiveBackAll must not turn --observe off; abnormal-exit safe mode still ends when everything came back.
void Test196() {
    struct Row { bool safe, observe, ok, expect; };
    const Row rows[] = {
        {true,  true,  true,  true },   // --observe + clean restore: stays observing
        {true,  true,  false, true },
        {true,  false, true,  false},   // abnormal-exit safe mode: ends when everything came back
        {true,  false, false, true },   // partial restore keeps it
        {false, false, true,  false},
        {false, false, false, false},
    };
    bool ok = true;
    for (const Row& r : rows) ok = ok && session::SafeModeAfterGiveBack(r.safe, r.observe, r.ok) == r.expect;
    RecordResult(ok, "Test 196: GiveBackAll never clears --observe, still clears abnormal-exit safe mode (pure)");
}

// The rule that rebuilds the static policy: a power wake, a new adapter set or a changed GPU preference (pure).
void Test209() {
    struct Row { bool power; uint64_t prev_sig, sig; uint8_t prev_pref, pref; bool expect; const char* why; };
    const Row rows[] = {
        {false, 7, 7, 1, 1, false, "nothing changed"},
        {true,  7, 7, 1, 1, true,  "power-source wake"},
        {false, 7, 9, 1, 1, true,  "adapter signature changed"},
        {false, 7, 7, 1, 2, true,  "user GPU preference changed"},
        {true,  7, 9, 1, 2, true,  "all three at once"},
    };
    for (const Row& r : rows) {
        RecordResult(ShouldRebindPolicy(r.power, r.prev_sig, r.sig, r.prev_pref, r.pref) == r.expect,
                     std::string("Test 209: rebind the policy? ") + r.why + " (pure)");
    }
}

static void RememberedApuModeRows();

// What the daemon applies by itself at start-up: safe mode none; otherwise the migration always and the two opt-ins by config (pure).
void Test210() {
    struct Row { bool safe, dvr, power; bool migrate, expect_dvr, expect_power; const char* why; };
    const Row rows[] = {
        {true,  true,  true,  false, false, false, "safe mode turns everything off, opt-ins included"},
        {true,  false, false, false, false, false, "safe mode without opt-ins"},
        {false, false, false, true,  false, false, "normal start, no opt-ins: only the migration"},
        {false, true,  false, true,  true,  false, "Game DVR opt-in only"},
        {false, false, true,  true,  false, true,  "power profile opt-in only"},
        {false, true,  true,  true,  true,  true,  "both opt-ins"},
    };
    for (const Row& r : rows) {
        app::AppConfig config;
        config.auto_game_dvr_off = r.dvr;
        config.auto_power_profile = r.power;
        const StartupTweaks t = PlanStartupTweaks(r.safe, config);
        RecordResult(t.migrate_prefs == r.migrate && t.game_dvr_off == r.expect_dvr && t.power_profile == r.expect_power,
                     std::string("Test 210: start-up tweaks: ") + r.why + " (pure)");
    }
    RememberedApuModeRows();
}

// F3: the remembered APU mode is applied at start-up unless safe mode is on (pure).
static void RememberedApuModeRows() {
    struct Row { bool safe, wish; bool expect; const char* why; };
    const Row rows[] = {
        {false, true,  true,  "normal start with GPU-PRIORITY remembered"},
        {false, false, false, "normal start with Balanced remembered"},
        {true,  true,  false, "safe mode applies nothing, the wish included"},
    };
    for (const Row& r : rows) {
        app::AppConfig config;
        config.apu_gpu_priority_at_start = r.wish;
        RecordResult(PlanStartupTweaks(r.safe, config).apu_gpu_priority == r.expect,
                     std::string("Test 210.2: remembered APU mode at start-up: ") + r.why + " (pure)");
    }
}

} // namespace vftest
