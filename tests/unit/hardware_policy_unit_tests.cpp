// Unit tests (F4.3): the hardware decisions that session/ needs without Windows: the CPU partition by processor group, the
// policy from a profile, and a game session cycle driven by a fake environment that also answers the window's thread.
// Runs on the host.

#include "bridge/hardware_policy.hpp"
#include "optimize/cpu_orchestrator.hpp"
#include "ports/process_control.hpp"
#include "session/game_session.hpp"
#include "fake_device_probe.hpp"
#include "../test_support.hpp"

#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace vftest {

namespace {

namespace gs = vegaflow::session;

// Two processor groups of 4 cores x 2 threads each, same cache, one efficiency class.
std::vector<vegaflow::CpuCoreSetInfo> TwoGroups() {
    std::vector<vegaflow::CpuCoreSetInfo> sets;
    uint32_t id = 0x100;
    for (uint16_t group = 0; group < 2; ++group) {
        for (uint32_t core = 0; core < 4; ++core) {
            for (uint32_t t = 0; t < 2; ++t) {
                vegaflow::CpuCoreSetInfo cs{};
                cs.cpu_set_id = id++;
                cs.group = group;
                cs.core_index = core;
                cs.logical_processor_index = static_cast<uint8_t>(core * 2 + t);
                sets.push_back(cs);
            }
        }
    }
    return sets;
}

std::set<uint32_t> IdsOfGroup(const std::vector<vegaflow::CpuCoreSetInfo>& sets, uint16_t group) {
    std::set<uint32_t> ids;
    for (const auto& s : sets) if (s.group == group) ids.insert(s.cpu_set_id);
    return ids;
}

bool AllIn(const std::vector<ULONG>& v, const std::set<uint32_t>& ids) {
    return !v.empty() && std::all_of(v.begin(), v.end(), [&](ULONG x) { return ids.count(x) != 0; });
}

class RecordingEnv final : public gs::GameSessionEnvironment {
public:
    uint32_t thread_for_window = 4242;
    uint32_t presenter_seen = 0;
    int window_asks = 0;

    std::optional<vegaflow::DetectedGameProcess> DetectActiveGame(const vegaflow::ProcessPolicyConfig&) override { return std::nullopt; }
    bool IsWindowValid(HWND) override { return true; }
    bool IsProcessAlive(uint32_t) override { return true; }
    uint32_t WindowThreadId(HWND) override { ++window_asks; return thread_for_window; }
    std::vector<vegaflow::BackgroundProcessTarget> ClassifyBackgroundProcesses(uint32_t, const vegaflow::ProcessPolicyConfig&) override { return {}; }
    void QueryLiveMemory(uint64_t& b, uint64_t& u, bool& v) override { b = 0; u = 0; v = false; }
    void SetDynamicPrioritySeparation(uint32_t) override {}
    void SetGameDvrCaptureDisabled(bool) override {}
    void SetApuLaptopPowerProfile(bool, const vegaflow::ApuOptimizationPolicy&) override {}
    void ApplyDxgiFlipModelUpgrade(const std::wstring&) override {}
    vegaflow::SteamGameEntry InspectGameDirectory(const std::wstring&, uint32_t, const std::string&) override { return {}; }
    void ApplyEngineUmaPreset(const vegaflow::SteamGameEntry&, const vegaflow::ApuOptimizationPolicy&, uint32_t) override {}
    void ApplyCpuOptimizations(uint32_t, uint64_t, uint32_t presenter, bool, const std::vector<ULONG>&, const std::vector<ULONG>&,
                               const std::vector<vegaflow::BackgroundProcessTarget>&, bool, uint32_t& out) override {
        presenter_seen = presenter;
        out = 0;
    }
    void RestoreCpuAll() override {}
    void EvaluateMemory(uint32_t, const std::vector<uint32_t>&, bool) override {}
    void EvaluateUmaGuard(const vegaflow::ApuOptimizationPolicy&, const std::vector<uint32_t>&) override {}
    void SaveSessionReport(const std::string&, const std::string&, uint32_t) override {}
};

// An Unreal game whose Engine.ini the test can "erase" (the way the engine rewrites it from memory at start-up).
class PresetEnv final : public gs::GameSessionEnvironment {
public:
    bool alive = true;
    bool block_present = false;
    bool bak_present = false;
    bool anticheat = false;
    int inspects = 0;
    int applies = 0;

    std::optional<vegaflow::DetectedGameProcess> DetectActiveGame(const vegaflow::ProcessPolicyConfig&) override {
        if (!alive) return std::nullopt;
        vegaflow::DetectedGameProcess g{};
        g.pid = 77;
        g.creation_time = 5;
        g.exe_name = L"Game-Win64-Shipping.exe";
        g.full_path = L"C:\\Games\\Game\\Game-Win64-Shipping.exe";
        g.main_window = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x10));
        return g;
    }
    bool IsWindowValid(HWND) override { return true; }
    bool IsProcessAlive(uint32_t) override { return alive; }
    uint32_t WindowThreadId(HWND) override { return 0; }
    std::vector<vegaflow::BackgroundProcessTarget> ClassifyBackgroundProcesses(uint32_t, const vegaflow::ProcessPolicyConfig&) override { return {}; }
    void QueryLiveMemory(uint64_t& b, uint64_t& u, bool& v) override { b = 0; u = 0; v = false; }
    void SetDynamicPrioritySeparation(uint32_t) override {}
    void SetGameDvrCaptureDisabled(bool) override {}
    void SetApuLaptopPowerProfile(bool, const vegaflow::ApuOptimizationPolicy&) override {}
    void ApplyDxgiFlipModelUpgrade(const std::wstring&) override {}
    vegaflow::SteamGameEntry InspectGameDirectory(const std::wstring&, uint32_t, const std::string&) override {
        ++inspects;
        vegaflow::SteamGameEntry e{};
        e.engine = vegaflow::GameEngineType::UnrealEngine4_5;
        e.has_anticheat = anticheat;
        e.engine_preset_applied = bak_present || block_present;
        e.engine_preset_block_present = block_present;
        return e;
    }
    void ApplyEngineUmaPreset(const vegaflow::SteamGameEntry&, const vegaflow::ApuOptimizationPolicy&, uint32_t) override {
        ++applies;
        block_present = true;
        bak_present = true;
    }
    void ApplyCpuOptimizations(uint32_t, uint64_t, uint32_t, bool, const std::vector<ULONG>&, const std::vector<ULONG>&,
                               const std::vector<vegaflow::BackgroundProcessTarget>&, bool, uint32_t& out) override { out = 0; }
    void RestoreCpuAll() override {}
    void EvaluateMemory(uint32_t, const std::vector<uint32_t>&, bool) override {}
    void EvaluateUmaGuard(const vegaflow::ApuOptimizationPolicy&, const std::vector<uint32_t>&) override {}
    void SaveSessionReport(const std::string&, const std::string&, uint32_t) override {}
};

struct PresetCase {
    const char* name;
    bool auto_presets;
    bool anticheat;
    bool bak_only;                 // a leftover .bak, no block in Engine.ini
    bool block_at_start;
    std::vector<int> erase_before; // cycle numbers (0 = the first one) before which Unreal erases the block
    int cycles;
    int want_applies;
    int want_notices;
};

// Runs one game: cycle 0 detects it, the rest are the same game. Returns what the daemon did.
struct PresetRun { int applies = 0; int notices = 0; int inspects = 0; };

PresetRun RunPresetCase(const PresetCase& c) {
    FakeDeviceProbe probe;
    PresetEnv env;
    env.anticheat = c.anticheat;
    env.bak_present = c.bak_only;
    env.block_present = c.block_at_start;
    vegaflow::app::AppConfig cfg{};
    cfg.auto_engine_presets = c.auto_presets;
    auto hw = gs::BuildHardwareProfileFromSnapshot(probe.snapshot);
    gs::GameSessionState state{};
    PresetRun run;
    auto audit = [&](const std::string& m) { if (m.find("Unreal borró") != std::string::npos) ++run.notices; };
    for (int i = 0; i < c.cycles; ++i) {
        for (int e : c.erase_before) if (e == i) env.block_present = false;
        gs::RunGameSessionCycle(cfg, probe, env, hw, state, nullptr, audit);
    }
    run.applies = env.applies;
    run.inspects = env.inspects;
    return run;
}

// The Unreal preset survives the engine rewriting Engine.ini at start-up: re-applied twice at most, only for this game.
void RunPresetRecheckTests() {
    const std::vector<PresetCase> cases = {
        {"a .bak without the block is applied", true, false, true, false, {}, 6, 1, 0},
        {"b block present is not applied again", true, false, false, true, {}, 12, 0, 0},
        {"c block erased mid-game is put back once", true, false, false, true, {4}, 12, 1, 1},
        {"d erased three times: only two re-applications", true, false, false, true, {4, 10, 16, 22}, 30, 2, 2},
        {"e anti-cheat: never applied", true, true, true, false, {4}, 12, 0, 0},
        {"e auto_engine_presets=false: never applied", false, false, true, false, {4}, 12, 0, 0},
        {"g erased after the watch window: left alone", true, false, false, true, {60}, 70, 0, 0},
    };
    for (const auto& c : cases) {
        const auto r = RunPresetCase(c);
        RecordResult(r.applies == c.want_applies && r.notices == c.want_notices,
                     std::string("Test 146.6: Unreal preset recheck, case ") + c.name,
                     "applies=" + std::to_string(r.applies) + " notices=" + std::to_string(r.notices));
    }

    // f. Once the game closes, nothing is rechecked or written any more.
    FakeDeviceProbe probe;
    PresetEnv env;
    env.block_present = true;
    vegaflow::app::AppConfig cfg{};
    cfg.auto_engine_presets = true;
    auto hw = gs::BuildHardwareProfileFromSnapshot(probe.snapshot);
    gs::GameSessionState state{};
    for (int i = 0; i < 4; ++i) gs::RunGameSessionCycle(cfg, probe, env, hw, state);
    env.alive = false;
    gs::RunGameSessionCycle(cfg, probe, env, hw, state);
    const int inspects_at_close = env.inspects;
    env.block_present = false;
    for (int i = 0; i < 10; ++i) gs::RunGameSessionCycle(cfg, probe, env, hw, state);
    RecordResult(!state.game_active && !state.unreal_preset_watch.active && env.applies == 0 && env.inspects == inspects_at_close,
                 "Test 146.7: after the game closes no preset recheck is left",
                 "applies=" + std::to_string(env.applies) + " inspects=" + std::to_string(env.inspects - inspects_at_close));
}

class ToggleEnv final : public gs::GameSessionEnvironment {
public:
    int flip_calls = 0;
    int mem_calls = 0;
    int uma_calls = 0;
    bool bg_sets_non_empty = false;
    bool bg_targets_non_empty = false;
    bool boost_priority_seen = false;

    std::optional<vegaflow::DetectedGameProcess> DetectActiveGame(const vegaflow::ProcessPolicyConfig&) override {
        vegaflow::DetectedGameProcess g{};
        g.pid = 4242;
        g.creation_time = 9;
        g.exe_name = L"Game.exe";
        g.full_path = L"C:\\Games\\Game\\Game.exe";
        g.api = vegaflow::RenderApi::DirectX12;
        g.main_window = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x1234));
        return g;
    }
    bool IsWindowValid(HWND) override { return true; }
    bool IsProcessAlive(uint32_t) override { return true; }
    uint32_t WindowThreadId(HWND) override { return 0; }
    std::vector<vegaflow::BackgroundProcessTarget> ClassifyBackgroundProcesses(uint32_t, const vegaflow::ProcessPolicyConfig&) override {
        vegaflow::BackgroundProcessTarget t{};
        t.pid = 9001;
        t.action = vegaflow::ProcessAction::Throttle;
        return {t};
    }
    void QueryLiveMemory(uint64_t& b, uint64_t& u, bool& v) override { b = 0; u = 0; v = false; }
    void SetDynamicPrioritySeparation(uint32_t) override {}
    void SetGameDvrCaptureDisabled(bool) override {}
    void SetApuLaptopPowerProfile(bool, const vegaflow::ApuOptimizationPolicy&) override {}
    void ApplyDxgiFlipModelUpgrade(const std::wstring&) override { ++flip_calls; }
    vegaflow::SteamGameEntry InspectGameDirectory(const std::wstring&, uint32_t, const std::string&) override { return {}; }
    void ApplyEngineUmaPreset(const vegaflow::SteamGameEntry&, const vegaflow::ApuOptimizationPolicy&, uint32_t) override {}
    void ApplyCpuOptimizations(uint32_t, uint64_t, uint32_t, bool, const std::vector<ULONG>&, const std::vector<ULONG>& bg_sets,
                               const std::vector<vegaflow::BackgroundProcessTarget>& bg_targets, bool boost_game_priority,
                               uint32_t& out) override {
        bg_sets_non_empty = !bg_sets.empty();
        bg_targets_non_empty = !bg_targets.empty();
        boost_priority_seen = boost_game_priority;
        out = 0;
    }
    void RestoreCpuAll() override {}
    void EvaluateMemory(uint32_t, const std::vector<uint32_t>&, bool) override { ++mem_calls; }
    void EvaluateUmaGuard(const vegaflow::ApuOptimizationPolicy&, const std::vector<uint32_t>&) override { ++uma_calls; }
    void SaveSessionReport(const std::string&, const std::string&, uint32_t) override {}
};

void RunFeatureToggleTests() {
    struct ToggleCase {
        const char* name;
        bool bg_iso;
        bool prio_boost;
        bool flip;
        bool mem_purge;
        bool uma_guard;
    };
    const ToggleCase cases[] = {
        {"all enabled (default)", true, true, true, true, true},
        {"background_isolation=false", false, true, true, true, true},
        {"game_priority_boost=false", true, false, true, true, true},
        {"flip_model_upgrade=false", true, true, false, true, true},
        {"memory_purge=false", true, true, true, false, true},
        {"uma_memory_guard=false", true, true, true, true, false},
    };
    for (const auto& c : cases) {
        FakeDeviceProbe probe;
        probe.snapshot.dxcore_available = true;
        probe.snapshot.ram_probe_ok = true;
        probe.snapshot.total_physical_ram_bytes = 16ULL * 1024 * 1024 * 1024;
        probe.snapshot.cpu_probe_ok = true;
        probe.snapshot.cpu_topology.all_cpu_sets = TwoGroups();
        probe.snapshot.power_status = {true, true, true, false, 100};
        probe.snapshot.system_arch = vegaflow::SystemArch::X64;
        probe.snapshot.adapter_signature = 1;
        vegaflow::GpuProfile igpu{};
        igpu.vendor_id = 0x1002;
        igpu.device_id = 0x1636;
        igpu.vendor = vegaflow::GpuVendor::AMD;
        igpu.dxcore_available = true;
        igpu.dxcore_integrated = true;
        igpu.description = L"AMD Radeon(TM) Graphics";
        probe.snapshot.gpus.push_back(igpu);

        auto hw = gs::BuildHardwareProfileFromSnapshot(probe.snapshot);
        vegaflow::app::AppConfig cfg{};
        cfg.background_isolation = c.bg_iso;
        cfg.game_priority_boost = c.prio_boost;
        cfg.flip_model_upgrade = c.flip;
        cfg.memory_purge = c.mem_purge;
        cfg.uma_memory_guard = c.uma_guard;

        ToggleEnv env;
        gs::GameSessionState state{};
        gs::RunGameSessionCycle(cfg, probe, env, hw, state);

        const bool ok = env.bg_sets_non_empty == c.bg_iso && env.bg_targets_non_empty == c.bg_iso &&
                        env.boost_priority_seen == c.prio_boost && env.flip_calls == (c.flip ? 1 : 0) &&
                        env.mem_calls == (c.mem_purge ? 1 : 0) && env.uma_calls == (c.uma_guard ? 1 : 0);
        RecordResult(ok, std::string("Test 146.8: feature toggles, ") + c.name);
    }

    struct RecordingProcessControl final : vegaflow::ProcessControl {
        int boost_calls = 0;
        bool last_boost_priority = false;

        uint32_t CurrentPid() const override { return 1; }
        uint64_t TickCountMs() const override { return 1000; }
        uint64_t QueryCreationTime(uint32_t) const override { return 1001; }
        bool QueryCpuTime100ns(uint32_t, uint64_t, uint64_t& out) const override { out = 0; return true; }
        bool VerifyProcessIdentity(uint32_t, uint64_t) const override { return true; }
        bool BoostGameProcess(
            uint32_t,
            uint64_t,
            bool,
            const std::vector<uint32_t>&,
            vegaflow::GameBoostOutcome& out,
            uint32_t& out_orig_priority_class,
            bool,
            bool boost_priority) override {
            ++boost_calls;
            last_boost_priority = boost_priority;
            out.full_access = true;
            out_orig_priority_class = NORMAL_PRIORITY_CLASS;
            return true;
        }
        bool BoostPresenterThread(uint32_t, bool) override { return true; }
        bool RestoreGameProcess(uint32_t, uint64_t, uint32_t) override { return true; }
        vegaflow::BackgroundApplyOutcome ApplyBackgroundPolicy(
            uint32_t, uint64_t, vegaflow::ProcessAction, const std::vector<uint32_t>&, bool) override {
            return {};
        }
        bool UpdateBackgroundCpuSets(uint32_t, uint64_t, const std::vector<uint32_t>&) override { return true; }
        bool RestoreBackgroundProcess(uint32_t, uint64_t, vegaflow::ProcessAction) override { return true; }
    };

    for (const bool boost_priority : {true, false}) {
        RecordingProcessControl pc;
        vegaflow::CpuOrchestrator orch(pc);
        orch.ApplyOptimizations(100, 1001, 0, true, {0}, {}, {}, false, boost_priority);
        const bool ok = pc.boost_calls == 1 && pc.last_boost_priority == boost_priority;
        RecordResult(ok, std::string("Test 146.9: CpuOrchestrator forwards boost_priority=") +
                             (boost_priority ? "true" : "false"));
    }
}

} // namespace

void Test146() {
    // 1. The partition follows the processor group it is given: each answer lies inside that group, and an unknown group
    //    falls back to the first one.
    const auto sets = TwoGroups();
    vegaflow::CpuTopologyProfile g0;
    g0.all_cpu_sets = sets;
    vegaflow::PartitionCpuSets(g0, 0);
    vegaflow::CpuTopologyProfile g1;
    g1.all_cpu_sets = sets;
    vegaflow::PartitionCpuSets(g1, 1);
    vegaflow::CpuTopologyProfile gx;
    gx.all_cpu_sets = sets;
    vegaflow::PartitionCpuSets(gx, 9);
    RecordResult(AllIn(g0.game_optimal_cpu_set_ids, IdsOfGroup(sets, 0)) && AllIn(g1.game_optimal_cpu_set_ids, IdsOfGroup(sets, 1)) &&
                     g0.game_optimal_cpu_set_ids != g1.game_optimal_cpu_set_ids && gx.game_optimal_cpu_set_ids == g0.game_optimal_cpu_set_ids &&
                     g0.logical_processors == 16 && g0.physical_cores == 8,
                 "Test 146.1: PartitionCpuSets keeps the game's CPU sets inside the given processor group and falls back to the first group");

    // 2. Without CPU sets there is nothing to partition and nothing is invented.
    vegaflow::CpuTopologyProfile empty;
    empty.game_optimal_cpu_set_ids = {1, 2};
    vegaflow::PartitionCpuSets(empty, 0);
    RecordResult(empty.game_optimal_cpu_set_ids.empty() && empty.background_cpu_set_ids.empty(), "Test 146.2: PartitionCpuSets with no CPU sets leaves both lists empty");

    // 3. A snapshot carries the group it was probed in, and the profile built from it partitions by that group.
    vegaflow::RawDeviceSnapshot snap{};
    snap.cpu_probe_ok = true;
    snap.cpu_topology.all_cpu_sets = sets;
    snap.current_processor_group = 1;
    const auto hw = gs::BuildHardwareProfileFromSnapshot(snap);
    RecordResult(AllIn(hw.cpu_topology.game_optimal_cpu_set_ids, IdsOfGroup(sets, 1)),
                 "Test 146.3: BuildHardwareProfileFromSnapshot partitions by the processor group the snapshot was probed in");

    // 4. The policy of a profile comes from Rust with a label and a guard name, with no Windows read.
    const auto policy = vegaflow::BuildOptimizationPolicy(hw);
    RecordResult(!policy.tier_label.empty() && !policy.guard_mode_name.empty(), "Test 146.4: BuildOptimizationPolicy names the tier and the guard for any profile", policy.tier_label);

    // 5. A running game's presenter thread comes from the environment (the Windows window query), not from a Windows call.
    FakeDeviceProbe probe;
    probe.snapshot = snap;
    RecordingEnv env;
    vegaflow::app::AppConfig cfg{};
    gs::GameSessionState state{};
    state.game_active = true;
    state.active_game_pid = 77;
    state.active_game_exe = L"Game.exe";
    state.active_game_hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x10));
    auto live = hw;
    gs::RunGameSessionCycle(cfg, probe, env, live, state);
    RecordResult(env.window_asks == 1 && env.presenter_seen == 4242,
                 "Test 146.5: the cycle asks the environment for the game window's thread and hands it to the CPU optimizer");

    RunPresetRecheckTests();
    RunFeatureToggleTests();
}

} // namespace vftest
