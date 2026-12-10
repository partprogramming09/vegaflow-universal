#pragma once
// The daemon's waiting rules (E2.4): wake on events, one iteration per wake, a timer only as a heartbeat.

#include <cstdint>
#include <functional>
#include <string>

#include "ports/clock.hpp"
#include "ports/event_source.hpp"
#include "session/config.hpp"

namespace vegaflow::session {

constexpr uint32_t kIdleSafetyNetMs = 30000;  // no game: only a net in case an event is lost
constexpr uint32_t kMinWakeGapMs = 250;       // Alt+Tab storms collapse into one iteration per gap
constexpr uint32_t kPollFallbackMs = 1500;    // when a hook failed: the old polling

struct WakeSet {
    bool foreground = false;
    bool device = false;
    bool power = false;
    bool command = false;  // a request of the pipe was waiting (it is drained, never an iteration by itself)
};

struct WakeLoopHooks {
    std::function<bool()> should_stop;  // e.g. Ctrl+C set g_running to false
    std::function<bool()> game_active;
    // check_adapters: read the adapter signature in this iteration (device event, safety net, or polling mode).
    std::function<void(const WakeSet&, bool check_adapters)> iterate;
    // F6.3c: runs the requests the pipe thread left in the mailbox, on THIS thread. Called on waking by Command and once
    // per turn of the loop (so a lost event only delays a request); a Command wake is never an optimization iteration.
    // May be null (no --ipc).
    std::function<void()> drain_commands;
    std::function<void()> cleanup;      // runs exactly once when the loop ends
    std::function<void(const std::string&)> log;
};

void RunWakeLoop(EventSource& events, const Clock& clock, uint32_t poll_interval_ms, const WakeLoopHooks& hooks);

// What the daemon's cleanup puts back (F6.3c). Without --ipc these are exactly the old rules (nothing in safe mode; the CPU
// affinity and the priority separation only when a game was active). With --ipc the pipe's orders may have changed state at
// any time, game or not, safe mode or not, so everything that is idempotent is reverted. The priority separation is only
// ever changed by a game session, so it keeps its game condition.
struct ShutdownReverts {
    bool cpu_affinity = false;         // cpu_orchestrator.RestoreAll
    bool priority_separation = false;  // kernel scheduler back to the default
    bool system_tweaks = false;        // power plan, Game DVR, saved registry originals
    bool session_report = false;       // the game's session report
};
ShutdownReverts PlanShutdownReverts(bool safe_mode, bool game_active, bool ipc_active);

// Whether the iteration must rebuild the static policy and rebind the tweaks: a power-source wake, a new adapter set, or a changed GPU preference.
bool ShouldRebindPolicy(bool power_wake, uint64_t prev_adapter_signature, uint64_t adapter_signature, uint8_t prev_gpu_pref, uint8_t gpu_pref);

// The tweaks the daemon applies by itself at start-up. Safe mode applies none; the others are opt-in in config.json.
struct StartupTweaks {
    bool migrate_prefs = false;  // gfx.DxgiFlip().MigrateLegacyPreferences
    bool game_dvr_off = false;   // Game DVR capture disabled
    bool power_profile = false;  // APU laptop power profile (the caller also needs a power-mode port)
    bool apu_gpu_priority = false; // F3: the APU mode the person chose last was GPU-PRIORITY (same port as above)
};
StartupTweaks PlanStartupTweaks(bool safe_mode, const app::AppConfig& config);

// Message for the session-0 banner, or nullptr when the session has a desktop.
// Security review F6 #3: whether safe mode stays on after "give everything back". --observe (observe_only) is the person's explicit
// choice for this run: an order over the pipe never clears it. Safe mode caused by abnormal exits ends only when everything came back.
bool SafeModeAfterGiveBack(bool safe_mode, bool observe_only, bool restore_succeeded);

const char* NoDesktopWarning(uint32_t session_id);

} // namespace vegaflow::session
