#pragma once
// Default mode: the background daemon loop (or a single cycle with --once). Returns the process exit code.

#include <string>

#include "windows/privileges.hpp"
#include "session/config.hpp"
#include "session/startup_recovery.hpp"
#include "detect/hardware_profiler.hpp"
#include "optimize/cpu_orchestrator.hpp"
#include "optimize/memory_manager.hpp"

namespace vegaflow::app {

int RunDaemon(
    AppConfig& config,
    ConfigStore& config_store,
    vegaflow::SystemHardwareProfile& hw,
    vegaflow::CpuOrchestrator& cpu_orchestrator,
    vegaflow::MemoryManager& mem_mgr,
    const vegaflow::PrivilegeStatus& priv,
    bool once_mode,
    bool ipc = false,  // --ipc (F6.3c): also serve the GUI<->daemon pipe; needs elevation, ignored with --once
    bool safe_mode = false,
    const std::string& safe_reason = {},
    bool observe_only = false,  // --observe: safe_mode that no pipe order may clear
    vegaflow::session::StartupBaseline startup_baseline = {});  // what an earlier session left, read by main.cpp before this run changed anything

} // namespace vegaflow::app
