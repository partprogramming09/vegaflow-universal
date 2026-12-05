// Unit tests: `--doctor` (E2.5). Pure: BuildDoctorReport takes the probe results as plain data, so nothing here reads the
// disk, the registry or the process list. The rules themselves are also checked by Rust against tests/vectors/doctor.tsv.

#include "../test_support.hpp"

#include "bridge/rust_bridge.h"
#include "session/profile_reasons.hpp"
#include "ports/doctor_probe.hpp"
#include "session/doctor.hpp"
#include "session/report.hpp"

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace vftest {

namespace {

namespace gs = vegaflow::session;

constexpr uint64_t kGiB = 1024ull * 1024 * 1024;

gs::DoctorInputs Healthy() {
    gs::DoctorInputs in;
    in.version = "0.3.2";
    in.elevated = true;
    in.disks.push_back({"System drive", "C:\\", true, 200 * kGiB, 500 * kGiB});
    in.caches.push_back({"C:\\Users\\Juan\\AppData\\Local\\AMD\\DxCache", 1048576, 10, true});
    return in;
}

bool Has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

bool JsonOk(const std::string& s) { return vf_rust_doctor_json_is_valid(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }

// A probe that answers from plain data and records which questions were asked.
class FakeDoctorProbe final : public vegaflow::DoctorProbe {
public:
    bool elevated = true;
    vegaflow::DoctorDisk system_drive{"System drive", "C:\\", true, 200 * kGiB, 500 * kGiB};
    std::optional<vegaflow::DoctorDisk> game_drive;
    std::vector<vegaflow::DoctorCacheDir> caches;
    bool caches_throw = false;
    std::vector<std::string> reasons;
    bool reasons_throw = false;
    std::string warning;
    std::vector<std::string> procs;
    std::string computer = "DESKTOP-ABC";
    std::string domain;
    vegaflow::DoctorMachine machine;
    bool machine_throw = false;
    int asked = 0;

    bool IsElevated() override { ++asked; return elevated; }
    vegaflow::DoctorDisk ProbeSystemDrive() override { ++asked; return system_drive; }
    std::optional<vegaflow::DoctorDisk> ProbeActiveGameDrive() override { ++asked; return game_drive; }
    std::vector<vegaflow::DoctorCacheDir> ProbeShaderCaches() override {
        ++asked;
        if (caches_throw) throw std::runtime_error("registry");
        return caches;
    }
    std::vector<std::string> ProfileReasons() override {
        ++asked;
        if (reasons_throw) throw std::runtime_error("hardware");
        return reasons;
    }
    std::string ConfigWarning() override { ++asked; return warning; }
    std::vector<std::string> RunningProcesses() override { ++asked; return procs; }
    std::string ComputerName() override { ++asked; return computer; }
    std::string DomainName() override { ++asked; return domain; }
    vegaflow::DoctorMachine ProbeMachine() override {
        ++asked;
        if (machine_throw) throw std::runtime_error("smbios");
        return machine;
    }
};

} // namespace

// F4.3: ReadDoctorReport asks a port for every Windows read, so a fake machine gives the whole report on any host.
void Test149() {
    FakeDoctorProbe ok;
    ok.caches.push_back({"C:\\Cache", 2048, 3, true});
    ok.reasons = {"Reason one."};
    ok.procs = {"ArmouryCrate.exe"};
    const auto r1 = gs::ReadDoctorReport("0.3.2", ok);
    RecordResult(ok.asked == 10 && Has(r1.text, "Reason one.") && Has(r1.text, "ASUS Armoury Crate") && !Has(r1.text, "DESKTOP-ABC") && JsonOk(r1.json),
                 "Test 149.1: ReadDoctorReport builds the report from the probe's answers and hides the computer name", r1.text);

    // A game on another drive adds a second disk; on the same drive it does not.
    FakeDoctorProbe other;
    other.game_drive = vegaflow::DoctorDisk{"Game drive", "D:\\", true, 10 * kGiB, 100 * kGiB};
    const auto r2 = gs::ReadDoctorReport("0.3.2", other);
    FakeDoctorProbe same;
    same.game_drive = vegaflow::DoctorDisk{"Game drive", "C:\\", true, 10 * kGiB, 100 * kGiB};
    const auto r3 = gs::ReadDoctorReport("0.3.2", same);
    RecordResult(Has(r2.json, "\"Game drive\"") && !Has(r3.json, "\"Game drive\""),
                 "Test 149.2: the game's drive is listed only when it is not the system drive", r2.json);

    // A probe that throws costs its own section, not the report.
    FakeDoctorProbe broken;
    broken.caches_throw = true;
    broken.reasons_throw = true;
    broken.reasons = {"never shown"};
    const auto r4 = gs::ReadDoctorReport("0.3.2", broken);
    RecordResult(!Has(r4.text, "never shown") && Has(r4.text, "could not read the shader caches") && JsonOk(r4.json) && broken.asked == 10,
                 "Test 149.3: a failing shader-cache or hardware read leaves out that section and the rest stands", r4.text);

    // The config warning of the probe becomes a finding.
    FakeDoctorProbe warn;
    warn.warning = "config.json tiene valores no permitidos (x): esas claves usan su valor de fábrica.";
    const auto r5 = gs::ReadDoctorReport("0.3.2", warn);
    RecordResult(Has(r5.text, "[WARN] config.json") && r5.exit_code == 1,
                 "Test 149.4: the config warning read by the probe is a finding", r5.text);
    // I3: the machine section. Read-only facts; every finding is info, so the exit code never moves.
    FakeDoctorProbe one;
    one.machine.memory_modules = 1u;
    const auto m1 = gs::ReadDoctorReport("0.3.2", one);
    RecordResult(Has(m1.text, "Memory modules: 1") && Has(m1.text, "[INFO] One memory module installed; integrated graphics usually run faster with two (dual channel).") &&
                     !Has(m1.text, "single channel") && Has(m1.json, "\"memory_modules\":1") && m1.exit_code == 0 && JsonOk(m1.json),
                 "Test 149.5: one memory module is an info finding that does not claim single channel", m1.text);

    FakeDoctorProbe two;
    two.machine.memory_modules = 2u;
    const auto m2 = gs::ReadDoctorReport("0.3.2", two);
    RecordResult(Has(m2.text, "Memory modules: 2") && !Has(m2.text, "memory module installed") && m2.exit_code == 0,
                 "Test 149.6: two memory modules give no finding", m2.text);

    FakeDoctorProbe hz;
    hz.machine.display = vegaflow::DoctorDisplay{1920, 1080, 60, 144};
    const auto m3 = gs::ReadDoctorReport("0.3.2", hz);
    FakeDoctorProbe at_max;
    at_max.machine.display = vegaflow::DoctorDisplay{1920, 1080, 144, 144};
    const auto m3b = gs::ReadDoctorReport("0.3.2", at_max);
    RecordResult(Has(m3.text, "Main monitor: 1920x1080 at 60 Hz (up to 144 Hz at this resolution)") &&
                     Has(m3.text, "[INFO] The main monitor runs at 60 Hz but offers up to 144 Hz at this resolution.") &&
                     Has(m3.json, "\"display\":{\"width\":1920,\"height\":1080,\"current_hz\":60,\"max_hz\":144}") && m3.exit_code == 0 && JsonOk(m3.json) &&
                     !Has(m3b.text, "offers up to"),
                 "Test 149.7: a refresh rate below the monitor's maximum is an info finding; at the maximum there is none", m3.text);

    FakeDoctorProbe blank; // every fact unknown
    const auto m4 = gs::ReadDoctorReport("0.3.2", blank);
    RecordResult(Has(m4.text, "Memory modules: unknown") && Has(m4.text, "Main monitor: unknown") && Has(m4.text, "HAGS: unknown") && Has(m4.text, "HVCI: unknown") &&
                     Has(m4.text, "pointing to missing files: unknown") && Has(m4.json, "\"machine\":{\"memory_modules\":null,\"display\":null,\"hags\":null,\"hvci\":null,\"effective_power_mode\":null,\"orphan_vulkan_layers\":null}") &&
                     !Has(m4.text, "memory module installed") && !Has(m4.text, "main monitor runs") && !Has(m4.text, "Vulkan implicit layer is enabled") && m4.exit_code == 0 && JsonOk(m4.json),
                 "Test 149.8: with every machine fact unknown the report says unknown and has no machine finding", m4.text);

    FakeDoctorProbe flags;
    flags.machine.hags = true;
    flags.machine.hvci = false;
    const auto m5 = gs::ReadDoctorReport("0.3.2", flags);
    RecordResult(Has(m5.text, "HAGS: on") && Has(m5.text, "HVCI: off") && Has(m5.json, "\"hags\":true,\"hvci\":false") && !Has(m5.text, "[INFO] HAGS") && !Has(m5.text, "[INFO] HVCI") && m5.exit_code == 0,
                 "Test 149.9: HAGS and HVCI are only reported, with no advice", m5.text);

    FakeDoctorProbe layer;
    layer.machine.orphan_vulkan_layers = std::vector<std::string>{"C:\\Users\\Juan\\AppData\\Local\\Gone\\layer.json", "D:\\Old\\other.json"};
    const auto m6 = gs::ReadDoctorReport("0.3.2", layer);
    size_t layer_findings = 0;
    for (size_t p = m6.text.find("[INFO] A Vulkan implicit layer"); p != std::string::npos; p = m6.text.find("[INFO] A Vulkan implicit layer", p + 1)) ++layer_findings;
    RecordResult(layer_findings == 2 && Has(m6.text, "<usuario>") && Has(m6.text, "D:\\Old\\other.json") && !Has(m6.text, "Juan") && !Has(m6.json, "Juan") &&
                     Has(m6.json, "\"orphan_vulkan_layers\":[") && m6.exit_code == 0 && JsonOk(m6.json),
                 "Test 149.10: each orphan Vulkan layer is an info finding and the user name in its path is hidden in the text and the JSON", m6.text + m6.json);

    FakeDoctorProbe none_orphan;
    none_orphan.machine.orphan_vulkan_layers = std::vector<std::string>{};
    const auto m7 = gs::ReadDoctorReport("0.3.2", none_orphan);
    RecordResult(Has(m7.text, "missing files: none") && Has(m7.json, "\"orphan_vulkan_layers\":[]") && !Has(m7.text, "A Vulkan implicit layer"),
                 "Test 149.11: no orphan layer says none and gives no finding", m7.text);

    // The effective power mode is only reported: words in the text, the Windows number (or null) in the JSON.
    FakeDoctorProbe mode_on;
    mode_on.machine.effective_power_mode = 2;
    const auto pm_on = gs::ReadDoctorReport("0.3.2", mode_on);
    FakeDoctorProbe mode_off; // the fact stays unknown (-1)
    const auto pm_off = gs::ReadDoctorReport("0.3.2", mode_off);
    RecordResult(Has(pm_on.text, "Modo de energ\u00eda: Equilibrado") && Has(pm_on.json, "\"effective_power_mode\":2") && JsonOk(pm_on.json) && pm_on.exit_code == 0 &&
                     Has(pm_off.text, "Modo de energ\u00eda: no disponible") && Has(pm_off.json, "\"effective_power_mode\":null") && JsonOk(pm_off.json),
                 "Test 149.12: the doctor names the effective power mode and says unavailable when it is unknown", pm_on.text + pm_off.text);

    // A machine probe that throws leaves the facts unknown; the rest of the report stands.
    FakeDoctorProbe boom;
    boom.machine_throw = true;
    boom.machine.memory_modules = 1u;
    const auto m8 = gs::ReadDoctorReport("0.3.2", boom);
    RecordResult(Has(m8.text, "Memory modules: unknown") && !Has(m8.text, "One memory module") && Has(m8.text, "Disks:") && JsonOk(m8.json) && m8.exit_code == 0 && boom.asked == 10,
                 "Test 149.12: a failing machine probe leaves the facts unknown and the report stands", m8.text);

    // Everything at once still exits 0 (all machine findings are info), and the Rust rule answers the shared vectors' cases.
    FakeDoctorProbe all;
    all.machine.memory_modules = 1u;
    all.machine.display = vegaflow::DoctorDisplay{2560, 1440, 60, 165};
    all.machine.orphan_vulkan_layers = std::vector<std::string>{"E:\\gone.json"};
    const auto m9 = gs::ReadDoctorReport("0.3.2", all);
    uint8_t codes[8] = {};
    const size_t n_codes = vf_rust_doctor_machine_findings(1, 60, 165, 1, codes, sizeof codes);
    RecordResult(m9.exit_code == 0 && JsonOk(m9.json) && n_codes == 3 && codes[1] == 1 && codes[3] == 2 && codes[5] == 3 &&
                     vf_rust_doctor_machine_findings(0, 0, 0, 0, codes, sizeof codes) == 0 && vf_rust_doctor_machine_findings(2, 144, 144, 0, codes, sizeof codes) == 0,
                 "Test 149.13: every machine finding together keeps exit code 0; the Rust rule gives the same three codes", m9.text);
}

void Test109() {
    // 1. 4 GiB free: critical, exit code 2.
    auto low = Healthy();
    low.disks[0].free_bytes = 4 * kGiB;
    const auto r1 = gs::BuildDoctorReport(low);
    RecordResult(r1.exit_code == 2 && Has(r1.text, "CRITICAL"), "Test 109.1: 4 GiB free is critical and exits with 2", "exit=" + std::to_string(r1.exit_code));

    // 2. exactly 20 GiB free of 100 GiB: ok (edge), exit 0.
    auto edge = Healthy();
    edge.disks[0].free_bytes = 20 * kGiB;
    edge.disks[0].total_bytes = 100 * kGiB;
    const auto r2 = gs::BuildDoctorReport(edge);
    RecordResult(r2.exit_code == 0 && !Has(r2.text, "WARN") && !Has(r2.text, "CRITICAL"), "Test 109.2: exactly 20 GiB free of 100 GiB is ok",
                 r2.text);

    // 3. A failed probe (total 0) says it could not read, and does not divide by zero.
    auto dead = Healthy();
    dead.disks[0].free_bytes = 0;
    dead.disks[0].total_bytes = 0;
    const auto r3 = gs::BuildDoctorReport(dead);
    RecordResult(Has(r3.text, "could not read") && !Has(r3.text, "nan") && !Has(r3.text, "inf"), "Test 109.3: total 0 says 'could not read'", r3.text);

    // 4. No shader cache folders: an informative note, not an error.
    auto none = Healthy();
    none.caches.clear();
    const auto r4 = gs::BuildDoctorReport(none);
    RecordResult(r4.exit_code == 0 && Has(r4.text, "INFO") && Has(r4.text, "no shader cache"), "Test 109.4: no cache folders is an info note, exit 0", r4.text);

    // 5. A 12 GiB cache: suggests deleting it, deletes nothing (the report only reads).
    auto big = Healthy();
    big.caches[0].bytes = 12 * kGiB;
    const auto r5 = gs::BuildDoctorReport(big);
    RecordResult(Has(r5.text, "delete") && Has(r5.text, "rebuilds") && r5.exit_code == 0, "Test 109.5: a 12 GiB cache suggests deleting it", r5.text);

    // 6. ArmouryCrate.exe running: conflict with the power plan.
    auto oem = Healthy();
    oem.processes = {"explorer.exe", "ArmouryCrate.exe"};
    const auto r6 = gs::BuildDoctorReport(oem);
    RecordResult(Has(r6.text, "ASUS Armoury Crate") && Has(r6.text, "power plan") && r6.exit_code == 1, "Test 109.6: ArmouryCrate.exe conflicts with the power plan",
                 r6.text);

    // 7. Upper case or with a path: found just the same.
    auto upper = Healthy();
    upper.processes = {"ARMOURYCRATE.EXE"};
    auto path = Healthy();
    path.processes = {"C:\\Program Files\\ASUS\\ArmouryCrate.exe"};
    RecordResult(Has(gs::BuildDoctorReport(upper).text, "ASUS Armoury Crate") && Has(gs::BuildDoctorReport(path).text, "ASUS Armoury Crate"),
                 "Test 109.7: the process name is found in upper case and with a path");

    // 8. Neither the user name nor the computer name leaves in the text or the JSON.
    auto priv = Healthy();
    priv.computer_name = "DESKTOP-ABC";
    priv.domain_name = "CORP-DOM";
    priv.disks.push_back({"Game drive", "D:\\Users\\Juan P\xC3\xA9rez\\Games on DESKTOP-ABC", true, 100 * kGiB, 500 * kGiB});
    priv.caches.push_back({"C:\\Users\\Juan P\xC3\xA9rez\\AppData\\Local\\D3DSCache", 5, 1, true});
    priv.processes = {"C:\\Users\\Juan P\xC3\xA9rez\\bin\\ArmouryCrate.exe"};
    const auto r8 = gs::BuildDoctorReport(priv);
    bool clean = true;
    for (const std::string* s : {&r8.text, &r8.json}) {
        for (const char* secret : {"Juan", "rez", "DESKTOP-ABC", "CORP-DOM"}) clean = clean && !Has(*s, secret);
    }
    RecordResult(clean && Has(r8.text, "<usuario>") && JsonOk(r8.json), "Test 109.8: user, computer and domain names are hidden in the text and the JSON", r8.text);

    // 9. Twice in a row: the same output (the report is a function of its inputs; the real "writes nothing" is checked on the laptop).
    RecordResult(gs::BuildDoctorReport(priv).text == r8.text && gs::BuildDoctorReport(priv).json == r8.json, "Test 109.9: the same inputs give the same report");

    // 10. Not elevated: it still works and says what it could not read.
    auto user = Healthy();
    user.elevated = false;
    user.caches_probed = false;
    user.caches.clear();
    const auto r10 = gs::BuildDoctorReport(user);
    RecordResult(Has(r10.text, "not elevated") && Has(r10.text, "could not read the shader caches") && r10.exit_code == 0,
                 "Test 109.10: without administrator rights it works and marks what it could not read", r10.text);

    // 11. --json with quotes, backslashes, control characters and accents in the paths: valid JSON (checked by the Rust parser).
    auto odd = Healthy();
    odd.disks.push_back({"Odd \"drive\"", "E:\\a\"b\\c\\\\d\t\x01 \xC3\xA9", true, 50 * kGiB, 500 * kGiB});
    odd.caches.push_back({"C:\\x\"y\\z\nw", 1, 1, true});
    const auto r11 = gs::BuildDoctorReport(odd);
    RecordResult(JsonOk(r11.json) && JsonOk(gs::BuildDoctorReport(Healthy()).json), "Test 109.11: --json is valid JSON with quotes and backslashes in paths", r11.json);

    // 12. One tool, three processes: one conflict.
    auto three = Healthy();
    three.processes = {"ArmouryCrate.exe", "ArmouryCrate.Service.exe", "ArmouryCrate.UserSessionHelper.exe"};
    const auto r12 = gs::BuildDoctorReport(three);
    size_t hits = 0;
    for (size_t p = r12.text.find("ASUS Armoury Crate"); p != std::string::npos; p = r12.text.find("ASUS Armoury Crate", p + 1)) ++hits;
    RecordResult(hits == 1, "Test 109.12: three processes of one tool give one conflict", "hits=" + std::to_string(hits));

    // 13. A line over 200 characters comes out whole, and so does the JSON.
    auto longp = Healthy();
    const std::string long_path = "D:\\" + std::string(400, 'p') + "\\end";
    longp.disks.push_back({"Long", long_path, true, 100 * kGiB, 500 * kGiB});
    const auto r13 = gs::BuildDoctorReport(longp);
    RecordResult(Has(r13.text, long_path) && Has(r13.json, std::string(400, 'p') + "\\\\end") && JsonOk(r13.json),
                 "Test 109.13: a path over 200 characters is not cut");

    // 14. Healthy caches are listed too (kind, size, files), in the text and in the JSON, with the user name hidden; a folder
    // that does not exist is not listed; a cache that could not be read says so.
    auto caches = Healthy();
    caches.caches.clear();
    caches.caches.push_back({"C:\\Users\\Juan\\AppData\\Local\\D3DSCache", 3 * 1024 * 1024, 12, true});
    caches.caches.push_back({"C:\\Users\\Juan\\AppData\\Local\\AMD\\DxCache", 144ull * 1024 * 1024, 340, true});
    caches.caches.push_back({"C:\\Users\\Juan\\AppData\\Local\\NVIDIA\\DXCache", 0, 0, false});
    const auto r16 = gs::BuildDoctorReport(caches);
    RecordResult(Has(r16.text, "Shader caches:") && Has(r16.text, "D3D") && Has(r16.text, "3.0 MiB (12 files)") && Has(r16.text, "AMD") &&
                     Has(r16.text, "144.0 MiB (340 files)") && !Has(r16.text, "NVIDIA") && !Has(r16.text, "Juan") && Has(r16.text, "<usuario>") &&
                     Has(r16.json, "\"shader_caches\":[{\"kind\":\"D3D\"") && Has(r16.json, "\"bytes\":150994944,\"files\":340") &&
                     !Has(r16.json, "Juan") && JsonOk(r16.json),
                 "Test 109.16: healthy shader caches are listed with kind, size and files, in the text and the JSON", r16.text + r16.json);
    auto unread = Healthy();
    unread.caches_probed = false;
    unread.caches.clear();
    const auto r17 = gs::BuildDoctorReport(unread);
    RecordResult(Has(r17.text, "Shader caches:\n  could not read") && Has(r17.json, "\"shader_caches\":[]") && JsonOk(r17.json),
                 "Test 109.17: an unreadable cache probe says so and the JSON list is empty", r17.text + r17.json);

    // F2.7. The reasons that decided the hardware profile are listed in plain text and in the JSON; with none, no section.
    auto why = Healthy();
    why.profile_reasons = {"The integrated GPU was chosen.", "Tier 2 (mid): none of the entry or advanced rules matched."};
    const auto r18 = gs::BuildDoctorReport(why);
    const auto r18_none = gs::BuildDoctorReport(Healthy());
    RecordResult(Has(r18.text, "Hardware profile, why:\n  - The integrated GPU was chosen.\n  - Tier 2 (mid)") &&
                     Has(r18.json, "\"profile_reasons\":[\"The integrated GPU was chosen.\",\"Tier 2 (mid)") && JsonOk(r18.json) &&
                     !Has(r18_none.text, "Hardware profile") && Has(r18_none.json, "\"profile_reasons\":[]") && JsonOk(r18_none.json),
                 "Test 109.18: the profile reasons are listed in the text and the JSON; with none there is no section and the JSON list is empty",
                 r18.text + r18.json);
    // F3.3. A rejected config.json shows up as a warning finding; with none there is no such line.
    auto bad_cfg = Healthy();
    bad_cfg.config_warning = "config.json tiene valores no permitidos (poll_interval_ms): esas claves usan su valor de fábrica.";
    const auto r18b = gs::BuildDoctorReport(bad_cfg);
    RecordResult(Has(r18b.text, "[WARN] config.json tiene valores no permitidos") && r18b.exit_code == 1 && JsonOk(r18b.json) &&
                     !Has(gs::BuildDoctorReport(Healthy()).text, "config.json"),
                 "Test 109.18b: a config.json warning is a finding; without it the report does not mention config.json", r18b.text);
    // The words come from the Rust table: one line per bit, bit order, bits with no rule skipped.
    const auto lines = gs::DecisionReasonTexts((1ull << 37) | 1ull | (1ull << 60));
    RecordResult(lines.size() == 2 && lines[0].find("No graphics adapter") != std::string::npos &&
                     lines[1].find("async compute is off") != std::string::npos &&
                     gs::DecisionReasonTexts(0).empty(),
                 "Test 109.19: DecisionReasonTexts asks Rust for one sentence per set bit, in bit order, and skips bits with no rule");

    // RedactReport on its own: keeps line breaks and length, hides the names case-insensitively.
    const std::string red = gs::RedactReport("a\r\nC:\\Users\\Ana\\x on desktop-abc of Corp-Dom\r\n" + std::string(300, 'z'), "DESKTOP-ABC", "CORP-DOM");
    RecordResult(Has(red, "\r\n") && !Has(red, "Ana") && !Has(red, "abc") && !Has(red, "Dom") && red.size() > 300,
                 "Test 109.14: RedactReport keeps line breaks and length and hides the names", red);
    RecordResult(gs::RedactReport("keep C:\\x", "", "") == "keep C:\\x", "Test 109.15: RedactReport with empty names changes nothing else");
}

} // namespace vftest
