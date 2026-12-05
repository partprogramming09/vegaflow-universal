#pragma once
// The effective power mode (EFFECTIVE_POWER_MODE, Windows 10 1903+). The daemon keeps one watch alive and reads
// LastEffectivePowerMode() on its next loop turn; --doctor asks once. Words for the numbers: model/power_mode.hpp.

#include <windows.h>

namespace vegaflow {

// The last mode Windows reported to the daemon's watch, or -1 when it has not reported (or no watch is alive).
int LastEffectivePowerMode();

// RAII registration for effective-power-mode notifications. The callback runs on a system thread and only stores the
// mode in an atomic: it never wakes the loop (a Power wake re-binds the policy), never logs and never locks.
class EffectivePowerModeWatch {
public:
    EffectivePowerModeWatch();
    ~EffectivePowerModeWatch();
    EffectivePowerModeWatch(const EffectivePowerModeWatch&) = delete;
    EffectivePowerModeWatch& operator=(const EffectivePowerModeWatch&) = delete;

    // False when Windows is older than 1903 (the function is missing) or the registration failed; never fatal.
    bool active() const { return handle_ != nullptr; }

private:
    HMODULE dll_ = nullptr;
    void* handle_ = nullptr;
};

// For the session report: the watch's mode when it has one, otherwise one read of it (up to 500 ms; -1 before Windows 1903).
// Covers --monitor and --once, which keep no watch, and the daemon's first turns before Windows has called back.
int EffectivePowerModeNow();

// For --doctor: registers, waits up to timeout_ms for the first callback (Windows sends the current mode at once),
// unregisters and returns the mode, or -1 when it could not be read. Safe to call while a watch is alive.
int ReadEffectivePowerModeOnce(DWORD timeout_ms);

} // namespace vegaflow
