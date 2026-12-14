// VegaFlow test suite entry point. The tests themselves are in tests/integration/, one file per module; they run
// here in their original order because several of them change the registry and the power plan for real.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

#include "windows/privileges.hpp"
#include "windows/registry.hpp"
#include "detect/hardware_profiler.hpp"
#include "detect/process_detector.hpp"
#include "optimize/graphics/graphics_optimizer.hpp"
#include "optimize/memory_manager.hpp"
#include "optimize/cpu_orchestrator.hpp"
#include "optimize/steam/steam_engine_optimizer.hpp"
#include "optimize/dxvk_manager.hpp"
#include "windows/sandbox_guard.hpp"
#include "session/system_info.hpp"
#include "bridge/rust_bridge.h"
#include <filesystem>
#include <fstream>

#include "test_support.hpp"

#include <exception>
#include <utility>

namespace vftest { void Test217(); } // daemon task action check (Windows only)

using vftest::g_fail_count;
using vftest::g_pass_count;

namespace {

/** On exit, restores any pending registry backups if any test left changes behind. */
struct PowerPlanGuard {
    ~PowerPlanGuard() {
        vegaflow::WindowsRegistryPort reg;
        reg.RestoreAllBackups();
    }
};


} // anonymous namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    PowerPlanGuard power_plan_guard;

    std::cout << "================================================================================\n";
    std::cout << "                     VEGAFLOW INTEGRATED TEST SUITE                             \n";
    std::cout << "================================================================================\n\n";

    // A test that throws is recorded as failed and the rest still run; PowerPlanGuard restores the machine when
    // main returns.
    const std::pair<int, void (*)()> tests[] = {
        {1, vftest::Test01},
        {2, vftest::Test02},
        {3, vftest::Test03},
        {4, vftest::Test04},
        {5, vftest::Test05},
        {6, vftest::Test06},
        // Test 7 was removed along with ETW frame telemetry (Phase 6).
        {8, vftest::Test08},
        // Test 9 was removed along with the image scaling feature.
        {10, vftest::Test10},
        {11, vftest::Test11},
        // Test 12 was removed along with the image scaling feature.
        {13, vftest::Test13},
        {14, vftest::Test14},
        {15, vftest::Test15},
        {16, vftest::Test16},
        {17, vftest::Test17},
        {18, vftest::Test18},
        {19, vftest::Test19},
        {20, vftest::Test20},
        {21, vftest::Test21},
        {22, vftest::Test22},
        {23, vftest::Test23},
        {24, vftest::Test24},
        {25, vftest::Test25},
        {26, vftest::Test26},
        {27, vftest::Test27},
        {28, vftest::Test28},
        {29, vftest::Test29},
        {30, vftest::Test30},
        {31, vftest::Test31},
        {32, vftest::Test32},
        {33, vftest::Test33},
        {34, vftest::Test34},
        {35, vftest::Test35},
        {36, vftest::Test36},
        {37, vftest::Test37},
        {38, vftest::Test38},
        {39, vftest::Test39},
        {40, vftest::Test40},
        {41, vftest::Test41},
        {42, vftest::Test42},
        {43, vftest::Test43},
        {44, vftest::Test44},
        {45, vftest::Test45},
        {46, vftest::Test46},
        {47, vftest::Test47},
        {48, vftest::Test48},
        {49, vftest::Test49},
        {50, vftest::Test50},
        {51, vftest::Test51},
        {52, vftest::Test52},
        {53, vftest::Test53},
        {54, vftest::Test54},
        {55, vftest::Test55},
        {56, vftest::Test56},
        {57, vftest::Test57},
        {58, vftest::Test58},
        {59, vftest::Test59},
        {60, vftest::Test60},
        {61, vftest::Test61},
        {62, vftest::Test62},
        {63, vftest::Test63},
        {64, vftest::Test64},
        {65, vftest::Test65},
        {66, vftest::Test66},
        {67, vftest::Test67},
        {68, vftest::Test68},
        {69, vftest::Test69},
        {70, vftest::Test70},
        {71, vftest::Test71},
        {72, vftest::Test72},
        {73, vftest::Test73},
        {74, vftest::Test74},
        {75, vftest::Test75},
        {76, vftest::Test76},
        {77, vftest::Test77},
        {78, vftest::Test78},
        {79, vftest::Test79},
        {80, vftest::Test80},
        {81, vftest::Test81},
        {82, vftest::Test82},
        {83, vftest::Test83},
        {84, vftest::Test84},
        {85, vftest::Test85},
        {86, vftest::Test86},
        {87, vftest::Test87},
        {88, vftest::Test88},
        {89, vftest::Test89},
        {90, vftest::Test90},
        {91, vftest::Test91},
        {92, vftest::Test92},
        {93, vftest::Test93},
        {94, vftest::Test94},
        {95, vftest::Test95},
        {96, vftest::Test96},
        {97, vftest::Test97},
        {98, vftest::Test98},
        {99, vftest::Test99},
        {100, vftest::Test100},
        {101, vftest::Test101},
        {102, vftest::Test102},
        {103, vftest::Test103},
        {104, vftest::Test104},
        {105, vftest::Test105},
        {106, vftest::Test106},
        {107, vftest::Test107},
        {108, vftest::Test108},  // E2.3
        {109, vftest::Test109},  // E2.5
        {110, vftest::Test110},  // E2.3 GPU line
        {111, vftest::Test111},  // E2.2
        {112, vftest::Test112},  // E2.6
        {113, vftest::Test113},  // refused background process journaled once
        {114, vftest::Test114},  // E2.4
        {115, vftest::Test115},  // E2.7
        {116, vftest::Test116},  // E2.4 adapter signature read only on demand
        {117, vftest::Test117},  // shutdown gives GameDVR back only if VegaFlow turned it off
        {118, vftest::Test118},  // shutdown restores the power plan only if VegaFlow applied its profile
        {119, vftest::Test119},  // memory compression entries close only when the original state is reached
        {120, vftest::Test120},  // GPU usage is the PDH sum when valid, DXGI otherwise
        {121, vftest::Test121},  // F1.1 restoring an absent value without access to its key stays pending
        {122, vftest::Test122},  // F1.2 giving back never writes a factory value without VegaFlow's copy
        {123, vftest::Test123},  // F1.3 no journal entry, no per-exe DXGI write
        {124, vftest::Test124},  // F1.4 giving a process back leaves EcoQoS to Windows
        {125, vftest::Test125},  // F1.4 a refused process restore stays pending in the journal
        {126, vftest::Test126},  // F1.5 game files: copy before every write, foreign .bak ignored, real empty config kept
        {127, vftest::Test127},  // F1.6 Volver todo names failed registry copies and keeps safe mode on a partial restore
        {128, vftest::Test128},  // F1.6 power profile needs a read of the original and restores into its own plan
        {129, vftest::Test129},  // F1.6 the seven power settings exist in the real plan; apply + give back leaves it identical
        {130, vftest::Test130},  // F1.6 a setting the plan lacks is skipped, the other six are saved and given back
        {131, vftest::Test131},  // F1.7 a failed copy of the original DLL leaves DXVK's DLL in place
        {132, vftest::Test132},  // F1.2 the manual off of Ajustes writes the factory value with a copy
        {133, vftest::Test133},  // F1.7 review: the manual MMCSS off gives back the legacy value copies too
        {134, vftest::Test134},  // F1.2 review: the manual Balanced journals the plan it finds before writing
        {135, vftest::Test135},  // F2.7 review: no reasons, no [WHY THIS PROFILE] header
        {136, vftest::Test136},  // startup questions ask only a visible console; no answer is the safe default
        {137, vftest::Test137},  // a startup question reads one line key by key (Enter, Backspace, UTF-8, long line)
        {138, vftest::Test138},  // the startup question limit is absolute and a key after it does not count
        {139, vftest::Test139},  // end of input or a failed read is no answer and discards pending keys
        {140, vftest::Test140},  // a filtered token cannot hard-link a protected file it cannot write
        {141, vftest::Test141},  // a standard-user token can join the session log lock
        {142, vftest::Test142},  // F4.4 a broken config.json is the person's decision
        {143, vftest::Test143},  // F4.1 GUI cadence in the tray
        {145, vftest::Test145},  // F4.3 Juegos buttons reach game files through GameFiles
        {146, vftest::Test146},  // F4.3 hardware partition/policy and the session cycle without Windows
        {147, vftest::Test147},  // F4.3 SystemInfo reads through SystemReads
        {148, vftest::Test148},  // F4.3 SettingsActions drives the switches through TweakControls
        {170, vftest::Test170},  // F5.1 process tree inheritance
        {171, vftest::Test171},  // F5.2 windowless target, OpenGL
        {172, vftest::Test172},  // F6.1 IPC protocol v1 encoder/decoder
        {173, vftest::Test173},  // F6.2 --daemon flag conflicts
        {174, vftest::Test174},  // F6.3a ControlSurface
        {175, vftest::Test175},  // F6.3a-2 snapshot codec
        {176, vftest::Test176},  // F6.3a-2 snapshots and the six reads
        {177, vftest::Test177},  // F6.3b pipe security (pure)
        {178, vftest::Test178},  // F6.3b pipe server on Windows
        {179, vftest::Test179},  // F6.3c CommandMailbox
        {180, vftest::Test180},  // F6.3c wake loop Command reason
        {181, vftest::Test181},  // F6.3c --ipc flag conflicts
        {182, vftest::Test182},  // F6.4a pipe client policy (pure)
        {183, vftest::Test183},  // F6.4a pipe client on Windows
        {184, vftest::Test184},  // F6.4b remote cache (pure)
        {185, vftest::Test185},  // F6.4b review fixes (pure)
        {186, vftest::Test186},  // F6.4c daemon activation states (pure)
        {187, vftest::Test187},  // F6.4c close decision and start-up notices (pure)
        {188, vftest::Test188},  // F6.4c GUI preferences file (pure)
        {189, vftest::Test189},  // F6.4d daemon start-up recovery (pure)
        {201, vftest::Test201},  // security review 3: LimitReached retry holds the queue (pure)
        {200, vftest::Test200},  // security review 2: daemon launch folder (pure)
        {199, vftest::Test199},  // security review 2: write-order pacing and LimitReached retry (pure)
        {198, vftest::Test198},  // security review: Steam path sources and installdir names (pure)
        {197, vftest::Test197},  // security review: write-order cooldown and ExcludeGame cap (pure)
        {196, vftest::Test196},  // security review: GiveBackAll keeps --observe (pure)
        {195, vftest::Test195},  // security review: restricted pipe clients refused (pure)
        {202, vftest::Test202},  // F6.5 GUI by default is the remote client; --no-ipc (pure)
        {205, vftest::Test205},  // F6 last-fix: idle VRAM cache per adapter (pure)
        {204, vftest::Test204},  // F6 last-fix: --gui/one-shot usage errors (pure)
        {203, vftest::Test203},  // F6.5 stored status proves the link (pure)
        {206, vftest::Test206},  // isolation status counts EcoQoS and secondary cores apart (pure)
        {207, vftest::Test207},  // G2 every order the GUI builds reaches the daemon (pure)
        {208, vftest::Test208},  // refused EcoQoS is not counted as saving
        {209, vftest::Test209},  // A1 rebind-the-policy rule (pure)
        {210, vftest::Test210},  // A1 start-up tweaks plan (pure)
        {211, vftest::Test211},  // A1 SnapOf is the inverse of ReadOp (pure)
        {212, vftest::Test212},  // A1 dashboard VRAM source (pure)
        {213, vftest::Test213},  // A2 no arguments = --gui, unelevated (pure)
        {214, vftest::Test214},  // A2 --gui usage errors name nothing retired (pure)
        {144, vftest::Test144},  // F4.2 memory tab model, thread-map keys, sidebar order
        {150, vftest::Test150},  // F4.7 window size limited to the work area (175 % scale no longer hides the status bar)
        {160, vftest::Test160},  // F5.3/F5.4 Epic and GOG readers on the shared vectors
        {161, vftest::Test161},  // F5.3/F5.4 Epic and GOG folders through SandboxGuard
        {149, vftest::Test149},  // F4.3 doctor reads through DoctorProbe (was 144 before merging F4.2)
        {215, vftest::Test215},  // F2 effective power mode words (pure)
        {216, vftest::Test216},  // F3 heat line of the session report (pure)
        {217, vftest::Test217},  // the daemon task is started only when its action is this exe with --daemon
        {218, vftest::Test218},  // anti-cheat service lookup cache: one query per ttl (pure)
        {219, vftest::Test219},  // F3e status bar layout never overlaps or goes negative (pure)
        {220, vftest::Test220},  // V1 visible part of a screen control (pure)
        {221, vftest::Test221},  // a window counts as fullscreen only when it covers its whole monitor (pure)
    };
    for (const auto& [number, run] : tests) {
        try {
            run();
        } catch (const std::exception& e) {
            vftest::RecordResult(false, "Test " + std::to_string(number) + " threw an exception", e.what());
        } catch (...) {
            vftest::RecordResult(false, "Test " + std::to_string(number) + " threw an exception", "unknown type");
        }
    }

    // -------------------------------------------------------------------------
    // FINAL SUMMARY
    // -------------------------------------------------------------------------
    std::cout << "\n================================================================================\n";
    std::cout << "TEST RESULTS: " << g_pass_count << " PASSED, " << g_fail_count << " FAILED\n";
    std::cout << "================================================================================\n";

    return (g_fail_count == 0) ? 0 : 1;
}
