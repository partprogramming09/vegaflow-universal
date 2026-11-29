#pragma once
// F6.3c: the real ControlSurface of the daemon with everything it needs (the actions of the GUI, the six reads, the
// hooks), built from the objects of RunDaemon. It is an IpcHandler: the daemon loop gives it to CommandMailbox::Drain, so
// it runs ONLY on the loop thread (the owner of config, mem_mgr and cpu_orchestrator). Not thread-safe, on purpose.
//
// No dialogs here: the two start-up questions of the journal (revert what an unclean exit left, offer a restore point) wait in
// session::StartupRecovery and are answered by ResolvePendingJournal / AnswerRestorePointOffer (Refused when nothing is open);
// GetStatus shows them in StartupPending. ShutdownDaemon with revert_all=false is Refused here too ("leave everything active" is
// closing the GUI without sending anything); with revert_all=true it is the normal stop of the daemon, which already
// reverts everything on cleanup.
// Temporary duplication: the actions and the reads are wired the way app/gui_mode.cpp wires them. It disappears in F6.4.

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "detect/hardware_profiler.hpp"
#include "model/hardware.hpp"
#include "model/steam.hpp"
#include "optimize/cpu_orchestrator.hpp"
#include "optimize/graphics/graphics_optimizer.hpp"
#include "optimize/memory_manager.hpp"
#include "ports/clock.hpp"
#include "ports/ipc_handler.hpp"
#include "session/config.hpp"
#include "session/startup_recovery.hpp"
#include "windows/privileges.hpp"
#include "windows/registry.hpp"
#include "windows/safe_file_system.hpp"

namespace vegaflow::app {

struct DaemonControlDeps {
    AppConfig& config;
    ConfigStore& store;
    SystemHardwareProfile& hw;
    CpuOrchestrator& cpu_orchestrator;
    MemoryManager& mem_mgr;
    GraphicsOptimizer& gfx;
    SafeFileSystem& file_system;
    WindowsRegistryPort& reg;
    const ApuOptimizationPolicy& policy;        // RunDaemon's live policy (read when the actions are built and by SetPolicy)
    std::vector<SteamGameEntry>& steam_games;
    const bool& game_active;                    // the daemon loop's state, read on the loop thread
    const uint32_t& active_game_pid;
    const std::wstring& active_game_exe;
    const std::string& active_game_api;
    bool& safe_mode;                            // RunDaemon's flag: GiveBackAll clears it when everything came back, like the GUI
    const PrivilegeStatus& priv;
    const Clock& clock;
    std::function<void()> request_shutdown;     // normal stop: g_running = false and the stop event
    session::StartupBaseline startup_baseline;  // F6.4d: what the journal held before the daemon changed anything (see RunDaemon)
    bool observe_only = false;                  // --observe, immutable: GiveBackAll must not end it (safe_mode may also come from abnormal exits)
};

class DaemonControl final : public IpcHandler {
public:
    explicit DaemonControl(DaemonControlDeps deps);
    ~DaemonControl() override;
    DaemonControl(const DaemonControl&) = delete;
    DaemonControl& operator=(const DaemonControl&) = delete;

    ipc::Response Handle(const ipc::Request& request) override;
    // After the loop rebuilt the policy (adapter change): the actions follow it.
    void SetPolicy(const ApuOptimizationPolicy& policy);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace vegaflow::app
