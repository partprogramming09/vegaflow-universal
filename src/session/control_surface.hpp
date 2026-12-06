#pragma once
// F6.3a: what the daemon does with each order of the GUI<->daemon pipe. A thin layer: every write order is mapped to
// the action the GUI already uses (SettingsActions, ConfigActions, GameActions), so the daemon and the GUI run the same
// code; what lives outside session/ (purge, isolate, journal, shutdown...) arrives as hooks, and an order whose hook is
// missing is refused. The six reads answer ok with an empty body for now (the snapshot is F6.3a-2).
//
// The server's own rules live here: at most kMaxExceptions program exceptions and kMaxManualGames manual games, a token
// bucket that lets 30 write orders per second through (burst 60), another for the reads (20 per second, burst 40) and a
// cooldown of its own for the costly or dangerous orders. A refused order changes nothing, and an order is answered ok
// only after its RESULT is read back (config_, the Juegos screen model): the actions only return a sentence.
//
// THREADS: not thread-safe, on purpose. Handle is called from ONE thread, serialized by the server, and the AppConfig&
// it reads is that thread's (the one the actions edit). No mutex: whoever shares the config with another thread (the
// daemon loop, F6.3c) must hand the work over to the thread that owns it, not lock inside here.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "model/ipc_protocol.hpp"
#include "ports/clock.hpp"
#include "ports/ipc_handler.hpp"
#include "session/config.hpp"
#include "session/config_actions.hpp"
#include "session/game_actions.hpp"
#include "model/status_snapshot.hpp"
#include "session/settings_actions.hpp"
#include "session/snapshots.hpp"

namespace vegaflow::session {

// Rules of the server, not of the protocol (F6.1 does not count anything).
inline constexpr size_t kMaxExceptions = 64;   // program exceptions; the code has no limit of its own, so this is the cap
inline constexpr size_t kMaxManualGames = 64;  // games added by hand
inline constexpr double kRateTokensPerSecond = 30.0; // sustained write orders per second
inline constexpr double kRateBurst = 60.0;           // bucket size: orders allowed at once after a quiet moment
inline constexpr double kReadRatePerSecond = 20.0;   // reads carry up to 64 KiB each, so they have a smaller bucket of their own
inline constexpr double kReadBurst = 40.0;
// Minimum time between two equal costly orders, on the injected clock. A refused one does nothing and is not audited.
inline constexpr std::chrono::milliseconds kCooldown{2000};         // PurgeMemory, IsolateBackground, RestoreAffinity, RescanGames, FactoryResetConfig
inline constexpr std::chrono::milliseconds kCooldownWrite{100};      // the other 14 write orders (SetSetting ... AnswerRestorePointOffer): a floor, not a UI limit
inline constexpr size_t kMaxExcludedGames = 256;     // excluded games; ExcludeGame is LimitReached beyond it
// Known residual (security review F6 #6): the change journal behind these orders has no size cap of its own.
inline constexpr std::chrono::milliseconds kCooldownDangerous{5000}; // GiveBackAll, ShutdownDaemon

// What lives outside session/. An empty hook means "not available here": its order answers Reject::Refused.
struct ControlHooks {
    std::function<void(const std::string&)> audit;      // the audit log; GiveBackAll and ShutdownDaemon write one line each
    std::function<void()> purge_now;                     // memory purge now
    std::function<void()> isolate_background_now;        // confine the background processes now
    std::function<void()> restore_cpu_affinity;
    std::function<bool(uint64_t)> undo_one;              // one journal entry by id; false = no such entry
    std::function<void()> give_back_all;                 // every change goes back to the value Windows had
    std::function<void(bool)> shutdown_daemon;           // arg: revert_all
    std::function<bool(ipc::JournalChoice)> resolve_pending_journal; // false = nothing was pending
    std::function<bool(bool)> answer_restore_point_offer;            // arg: accepted; false = no offer was open
    std::function<std::string()> active_game_exe;        // exe (UTF-8) of the game detected now; empty = no game
};

// Where each read gets its model (called on the handler thread, like Handle). A null function = that read is not available.
// history(since): the journal's revision and its rows; if `since` is not 0 and equals the revision the rows are dropped
// and only the "not modified" header is sent, so a source may skip building them in that case.
struct ReadSources {
    std::function<StatusSnapshot()> status;
    std::function<SettingsScreenModel()> settings;
    std::function<HistorySnapshot(uint64_t since)> history;
    std::function<ConfigScreenModel()> config;
    std::function<ProgramsScreenModel()> programs;
    std::function<GamesScreenModel()> games;
};

class ControlSurface final : public IpcHandler {
public:
    // `config` is the same object the actions edit; it is read to count exceptions and manual games.
    ControlSurface(SettingsActions& settings, ConfigActions& config_actions, GameActions& games, const app::AppConfig& config,
                   const Clock& clock, ControlHooks hooks, ReadSources sources = {});

    ipc::Response Handle(const ipc::Request& request) override;

private:
    ipc::Reject Read(const ipc::Request& request, std::vector<uint8_t>& body);
    ipc::Reject Dispatch(const ipc::Request& request);
    ipc::Reject EditException(const ipc::ExceptionArgs& a);
    ipc::Reject EditManualGame(const ipc::ManualGameArgs& a);
    ipc::Reject SetGameResolution(const ipc::GameResolutionArgs& a);
    ipc::Reject GameOrder(ipc::Op op, uint32_t app_id);
    ipc::Reject Config(const ipc::Request& request);
    bool Cooldown(ipc::Op op);

    // Token bucket on the injected clock; a clock that goes back adds nothing.
    struct Bucket {
        double tokens;
        double rate;
        double burst;
        std::chrono::steady_clock::time_point last;
        bool Take(std::chrono::steady_clock::time_point now);
    };

    SettingsActions& settings_;
    ConfigActions& config_actions_;
    GameActions& games_;
    const app::AppConfig& config_;
    const Clock& clock_;
    ControlHooks hooks_;
    ReadSources sources_;
    Bucket writes_;
    Bucket reads_;
    std::map<ipc::Op, std::chrono::steady_clock::time_point> last_run_; // costly orders: when each one last passed
};

} // namespace vegaflow::session
