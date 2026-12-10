#include "session/wake_loop.hpp"

#include <algorithm>
#include <chrono>

namespace vegaflow::session {

namespace {

void Merge(WakeSet& set, WakeReason r) {
    if (r == WakeReason::Foreground) set.foreground = true;
    if (r == WakeReason::Device) set.device = true;
    if (r == WakeReason::Power) set.power = true;
    if (r == WakeReason::Command) set.command = true;
}

} // namespace

void RunWakeLoop(EventSource& events, const Clock& clock, uint32_t poll_interval_ms, const WakeLoopHooks& hooks) {
    using namespace std::chrono;
    const bool event_mode = events.EventsActive();
    if (!event_mode && hooks.log) {
        hooks.log("[WARN] Event hooks unavailable: polling every " + std::to_string(kPollFallbackMs) + " ms.");
    }
    bool has_last = false;
    steady_clock::time_point last{};

    auto drain = [&] { if (hooks.drain_commands) hooks.drain_commands(); };

    while (!hooks.should_stop()) {
        drain();
        if (hooks.should_stop()) break;  // an order asked for the stop: do not wait for the 30 s net
        const bool game = hooks.game_active();
        const uint32_t timeout = !event_mode ? kPollFallbackMs
                               : game        ? std::max(poll_interval_ms, kMinWakeGapMs)
                                             : kIdleSafetyNetMs;
        // A request is served and the wait goes on until the SAME deadline: commands cannot starve the heartbeat.
        const auto wait_deadline = clock.Now() + milliseconds(timeout);
        WakeReason reason = events.WaitForWake(timeout);
        while (reason == WakeReason::Command) {
            drain();
            if (hooks.should_stop()) { reason = WakeReason::Stop; break; }  // e.g. an order asked the daemon to shut down
            const auto now = clock.Now();
            if (now >= wait_deadline) { reason = WakeReason::Timer; break; }
            reason = events.WaitForWake(static_cast<uint32_t>(
                std::max<int64_t>(1, duration_cast<milliseconds>(wait_deadline - now).count())));
        }
        if (reason == WakeReason::Stop) break;
        WakeSet set;
        Merge(set, reason);
        const bool timer_only = reason == WakeReason::Timer;

        bool stopped = false;
        if (event_mode && has_last) {
            // Events inside the gap are merged, not lost: the one iteration at the end of the gap sees them all.
            const auto deadline = last + milliseconds(kMinWakeGapMs);
            for (auto now = clock.Now(); now < deadline; now = clock.Now()) {
                const auto left = std::max<int64_t>(1, duration_cast<milliseconds>(deadline - now).count());
                const WakeReason r = events.WaitForWake(static_cast<uint32_t>(left));
                if (r == WakeReason::Stop) { stopped = true; break; }
                Merge(set, r);
                if (r == WakeReason::Command) {
                    drain();
                    if (hooks.should_stop()) { stopped = true; break; }  // ShutdownDaemon: no extra iteration
                }
            }
        }
        if (stopped) break;

        const bool check = !event_mode || set.device || (timer_only && !game);
        hooks.iterate(set, check);
        last = clock.Now();
        has_last = true;
    }
    if (hooks.cleanup) hooks.cleanup();
}

ShutdownReverts PlanShutdownReverts(bool safe_mode, bool game_active, bool ipc_active) {
    ShutdownReverts r;
    r.session_report = !safe_mode && game_active;
    r.cpu_affinity = (!safe_mode && game_active) || ipc_active;
    r.priority_separation = (!safe_mode || ipc_active) && game_active;
    r.system_tweaks = !safe_mode || ipc_active;
    return r;
}

bool ShouldRebindPolicy(bool power_wake, uint64_t prev_adapter_signature, uint64_t adapter_signature, uint8_t prev_gpu_pref, uint8_t gpu_pref) {
    return power_wake || adapter_signature != prev_adapter_signature || gpu_pref != prev_gpu_pref;
}

StartupTweaks PlanStartupTweaks(bool safe_mode, const app::AppConfig& config) {
    StartupTweaks t;
    if (safe_mode) return t;
    t.migrate_prefs = true;
    t.game_dvr_off = config.auto_game_dvr_off;
    t.power_profile = config.auto_power_profile;
    t.apu_gpu_priority = config.apu_gpu_priority_at_start;
    return t;
}

bool SafeModeAfterGiveBack(bool safe_mode, bool observe_only, bool restore_succeeded) {
    if (observe_only) return safe_mode;
    return restore_succeeded ? false : safe_mode;
}

const char* NoDesktopWarning(uint32_t session_id) {
    return session_id == 0
        ? "[WARN] Running in Windows session 0 (no desktop): game detection will not see any window."
        : nullptr;
}

} // namespace vegaflow::session
