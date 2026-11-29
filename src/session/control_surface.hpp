#pragma once
// F6.3a: what the daemon does with each order of the GUI<->daemon pipe. A thin layer: every write order is mapped to
// the action the GUI already uses (SettingsActions, ConfigActions, GameActions), so the daemon and the GUI run the same
// code; what lives outside session/ (purge, isolate, journal, shutdown...) arrives as hooks, and an order whose hook is
// missing is refused. The six reads answer ok with an empty body for now (the snapshot is F6.3a-2).
//
// The server's own rules live here: at most kMaxExceptions program exceptions and kMaxManualGames manual games, and a
// token bucket that lets 30 write orders per second through, with a burst of 60. A refused order changes nothing.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

#include "model/ipc_protocol.hpp"
#include "ports/clock.hpp"
#include "ports/ipc_handler.hpp"
#include "session/config.hpp"
#include "session/config_actions.hpp"
#include "session/game_actions.hpp"
#include "session/settings_actions.hpp"

namespace vegaflow::session {

// Rules of the server, not of the protocol (F6.1 does not count anything).
inline constexpr size_t kMaxExceptions = 64;   // program exceptions; the code has no limit of its own, so this is the cap
inline constexpr size_t kMaxManualGames = 64;  // games added by hand
inline constexpr double kRateTokensPerSecond = 30.0; // sustained write orders per second
inline constexpr double kRateBurst = 60.0;           // bucket size: orders allowed at once after a quiet moment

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
};

class ControlSurface final : public IpcHandler {
public:
    // `config` is the same object the actions edit; it is read to count exceptions and manual games.
    ControlSurface(SettingsActions& settings, ConfigActions& config_actions, GameActions& games, const app::AppConfig& config,
                   const Clock& clock, ControlHooks hooks);

    ipc::Response Handle(const ipc::Request& request) override;

private:
    ipc::Reject Dispatch(const ipc::Request& request);
    ipc::Reject EditException(const ipc::ExceptionArgs& a);
    ipc::Reject EditManualGame(const ipc::ManualGameArgs& a);
    ipc::Reject GameOrder(ipc::Op op, uint32_t app_id);
    bool TakeToken();

    SettingsActions& settings_;
    ConfigActions& config_actions_;
    GameActions& games_;
    const app::AppConfig& config_;
    const Clock& clock_;
    ControlHooks hooks_;
    double tokens_ = kRateBurst;
    std::chrono::steady_clock::time_point last_refill_;
};

} // namespace vegaflow::session
