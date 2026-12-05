#include "windows/power_mode.hpp"

#include <atomic>

namespace vegaflow {

namespace {

// MinGW may not declare these: local copies, resolved at run time so there is no -lpowrprof dependency.
constexpr ULONG kEffectivePowerModeV2 = 2; // EFFECTIVE_POWER_MODE_V2
using ModeCallback = VOID(CALLBACK*)(int mode, VOID* context);
using RegisterFn = HRESULT(WINAPI*)(ULONG version, ModeCallback callback, VOID* context, VOID** handle);
using UnregisterFn = HRESULT(WINAPI*)(VOID* handle);

// Written by the daemon's watch (from a system thread), read by the loop.
std::atomic<int> g_last_mode{-1};
// Written by ReadEffectivePowerModeOnce. Static, so a callback that arrives after the caller returned stays harmless.
std::atomic<int> g_once_mode{-1};

// System thread: the context is the atomic to fill. Nothing else happens here.
VOID CALLBACK StoreMode(int mode, VOID* context) {
    if (context) static_cast<std::atomic<int>*>(context)->store(mode, std::memory_order_relaxed);
}

struct Api {
    HMODULE dll = nullptr;
    RegisterFn reg = nullptr;
    UnregisterFn unreg = nullptr;
};

// Loads powrprof.dll and both functions; dll is released again when either is missing (Windows before 1903).
Api LoadApi() {
    Api a;
    a.dll = LoadLibraryW(L"powrprof.dll");
    if (!a.dll) return a;
    a.reg = reinterpret_cast<RegisterFn>(reinterpret_cast<void*>(GetProcAddress(a.dll, "PowerRegisterForEffectivePowerModeNotifications")));
    a.unreg = reinterpret_cast<UnregisterFn>(reinterpret_cast<void*>(GetProcAddress(a.dll, "PowerUnregisterFromEffectivePowerModeNotifications")));
    if (!a.reg || !a.unreg) {
        FreeLibrary(a.dll);
        a = Api{};
    }
    return a;
}

} // namespace

int LastEffectivePowerMode() { return g_last_mode.load(std::memory_order_relaxed); }

EffectivePowerModeWatch::EffectivePowerModeWatch() {
    const Api a = LoadApi();
    if (!a.dll) return;
    void* handle = nullptr;
    if (FAILED(a.reg(kEffectivePowerModeV2, StoreMode, &g_last_mode, &handle)) || !handle) {
        FreeLibrary(a.dll);
        return;
    }
    dll_ = a.dll;
    handle_ = handle;
}

EffectivePowerModeWatch::~EffectivePowerModeWatch() {
    if (!dll_) return;
    // Unregister before the DLL goes: the callback and the unregister function both live in or call into it.
    if (const auto unreg = reinterpret_cast<UnregisterFn>(reinterpret_cast<void*>(GetProcAddress(dll_, "PowerUnregisterFromEffectivePowerModeNotifications")))) {
        unreg(handle_);
    }
    handle_ = nullptr;
    g_last_mode.store(-1, std::memory_order_relaxed); // no watch alive: the loop must not keep reporting a stale mode
    FreeLibrary(dll_);
    dll_ = nullptr;
}

int EffectivePowerModeNow() {
    const int last = LastEffectivePowerMode();
    return last != -1 ? last : ReadEffectivePowerModeOnce(500);
}

int ReadEffectivePowerModeOnce(DWORD timeout_ms) {
    const Api a = LoadApi();
    if (!a.dll) return -1;
    g_once_mode.store(-1, std::memory_order_relaxed);
    void* handle = nullptr;
    int mode = -1;
    if (SUCCEEDED(a.reg(kEffectivePowerModeV2, StoreMode, &g_once_mode, &handle)) && handle) {
        for (DWORD waited = 0; waited <= timeout_ms; waited += 20) {
            mode = g_once_mode.load(std::memory_order_relaxed);
            if (mode != -1) break;
            Sleep(20);
        }
        a.unreg(handle);
    }
    FreeLibrary(a.dll);
    return mode;
}

} // namespace vegaflow
