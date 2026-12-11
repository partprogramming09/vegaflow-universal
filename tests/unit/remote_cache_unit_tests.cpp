// F6.4b unit tests: the pure half of the GUI as a pipe client (session/remote_cache): Reject -> Spanish texts, GUI callbacks ->
// orders, what is read and when (fake clock), the bounded order queue and the "no connection" behaviour.
// Called by tests/test_main.cpp; see tests/test_support.hpp.

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

#include "session/remote_cache.hpp"
#include "session/settings_screen.hpp"
#include "session/snapshots.hpp"
#include "../test_support.hpp"

namespace vftest {

namespace {

using namespace vegaflow;
using namespace vegaflow::session::remote;

std::vector<uint8_t> StatusBody(const std::string& last) {
    StatusSnapshot s;
    s.last_action_status = last;
    s.mpo_disabled = true;
    return *session::EncodeStatus(s);
}

ipc::Response Ok() { return ipc::Response{}; }
ipc::Response Rejected(ipc::Reject r) {
    ipc::Response x;
    x.ok = false;
    x.reason = r;
    return x;
}

bool IsRead(const std::optional<ipc::Request>& r, ipc::Op op) { return r && r->op == op; }

// A cache whose link is up and whose first status has been read at t = 0.
void Connect(RemoteCache& c, uint64_t now = 0) {
    c.OnLinkUp(now);
    auto r = c.NextRead(now);
    if (r) c.StoreRead(Snap::Status, StatusBody("daemon dice"), now);
}

} // namespace

void Test184() {
    // 1. Every Reject has its own Spanish sentence, and the table is complete (a new Reject without text would show "motivo desconocido").
    {
        bool all = true;
        for (uint8_t v = 1; v <= static_cast<uint8_t>(ipc::Reject::LimitReached); ++v) {
            const std::string t = RejectText(static_cast<ipc::Reject>(v));
            all = all && !t.empty() && t != "motivo desconocido";
        }
        bool distinct = true; // two rejections must never read the same (except the decoder's "damaged message" family)
        for (uint8_t a = 1; a <= 12; ++a) {
            for (uint8_t b = a + 1; b <= 12; ++b) {
                const auto da = [](uint8_t v) { return v == 1 || v == 4 || v == 5 || v == 6; };
                if (!(da(a) && da(b)) && RejectText(static_cast<ipc::Reject>(a)) == RejectText(static_cast<ipc::Reject>(b))) distinct = false;
            }
        }
        RecordResult(all && distinct && RejectedText(ipc::Reject::Refused).rfind("El daemon lo rechazó: ", 0) == 0 &&
                         RejectText(ipc::Reject::LimitReached) != RejectText(ipc::Reject::Refused),
                     "Test 184a: every Reject maps to a distinct, non-empty Spanish reason; the answer starts with 'El daemon lo rechazó'");
    }
    // 2. Banner per failure: always the same lead, a reason each.
    {
        bool all = true;
        for (auto f : {LinkFailure::NotRunning, LinkFailure::Busy, LinkFailure::AccessDenied, LinkFailure::ServerNotTrusted, LinkFailure::Timeout,
                       LinkFailure::BadReply, LinkFailure::Broken}) {
            all = all && BannerText(f).rfind("El daemon no está activo: ", 0) == 0 && std::string(FailureReason(f)).size() > 3;
        }
        RecordResult(all && OrderFailedText(LinkFailure::NotRunning).find("no se envió") != std::string::npos &&
                         OrderFailedText(LinkFailure::Timeout).find("no se sabe si") != std::string::npos,
                     "Test 184b: banner and order-failure texts: not sent vs may have been applied");
    }
    // 2b. F1: the per-game resolution row. "global" or empty removes the entry; 0 and 50..100 set it; the rest never leaves the window.
    {
        struct Case { const char* exe; const char* text; bool ok; uint8_t pct; bool remove; };
        const Case cases[] = {
            {"Juego.exe", "85", true, 85, false},    {"Juego.exe", " 100 ", true, 100, false}, {"Juego.exe", "0", true, 0, false},
            {"Juego.exe", "global (60 %)", true, 0, true}, {"Juego.exe", "", true, 0, true},   {"Juego.exe", "30", false, 0, false},
            {"Juego.exe", "101", false, 0, false},   {"Juego.exe", "mucho", false, 0, false}, {"Juego.exe", "-5", false, 0, false},
            {"C:\\Games\\a.exe", "85", false, 0, false}, {"a.txt", "85", false, 0, false}, {"", "85", false, 0, false},
        };
        size_t bad = 0;
        std::string first_bad;
        for (const Case& c : cases) {
            const auto b = BuildGameResolution(c.exe, c.text);
            const auto* a = b.request ? std::get_if<ipc::GameResolutionArgs>(&b.request->payload) : nullptr;
            const bool good = c.ok ? (b.request && a && a->percent == c.pct && a->remove == c.remove && b.request->op == ipc::Op::SetGameInternalResolution)
                                   : (!b.request && !b.error.empty());
            if (!good && ++bad == 1) first_bad = std::string(c.exe) + " / " + c.text;
        }
        RecordResult(bad == 0, "Test 184c: BuildGameResolution sets 0 or 50..100, removes on 'global', and refuses 30, text and paths", first_bad);
    }
    // 3. GUI callbacks -> orders (table of cases).
    {
        const auto n1 = BuildConfigNumber("poll_interval", "1,5");
        const auto n2 = BuildConfigNumber("poll_interval", "0.25");
        const auto bad_unit = BuildConfigNumber("poll_interval", "1,5555");
        const auto low = BuildConfigNumber("cooldown", "5");
        const auto word = BuildConfigNumber("min_free_ram", "mucho");
        const auto neg = BuildConfigNumber("min_free_ram", "-4");
        const auto ram = BuildConfigNumber("min_free_ram", "2048");
        const auto unknown = BuildConfigNumber("nope", "1");
        const auto* pn1 = n1.request ? std::get_if<ipc::ConfigNumberArgs>(&n1.request->payload) : nullptr;
        const auto* pn2 = n2.request ? std::get_if<ipc::ConfigNumberArgs>(&n2.request->payload) : nullptr;
        const bool numbers = pn1 && pn1->value == 1500 && pn2 && pn2->value == 250 && !bad_unit.request && !bad_unit.error.empty() &&
                             !low.request && low.error.find("entre 10 y 3600") != std::string::npos && !word.request && !neg.request &&
                             ram.request && !unknown.request;
        const auto s1 = BuildSetSetting("mpo_disabled", true);
        const auto s2 = BuildSetSetting("fse_compat", false);
        const auto s3 = BuildSetSetting("no_such", true);
        const auto* ps1 = s1.request ? std::get_if<ipc::SettingArgs>(&s1.request->payload) : nullptr;
        const bool settings = ps1 && ps1->id == ipc::SettingId::MpoDisabled && ps1->value && s2.request && !s3.request;
        const auto c1 = BuildCategoryAction("browsers", 2);
        const auto c2 = BuildCategoryAction("browsers", 3); // BoostAsGame is not an action a person can ask for
        const auto c3 = BuildCategoryAction("nope", 1);
        const auto e1 = BuildException("obs64.exe", ipc::Action::Throttle, false);
        const auto e2 = BuildException("C:\\evil\\x.exe", ipc::Action::Throttle, false); // a path never goes out
        const auto e3 = BuildManualGame("game.exe", true);
        const auto g1 = BuildGameOrder(ipc::Op::ExcludeGame, 730);
        const auto g2 = BuildGameOrder(ipc::Op::ExcludeGame, 0);
        const auto g3 = BuildNoArgs(ipc::Op::RescanGames); // no AppID: a rescan has no game
        const auto g4 = BuildGameOrder(ipc::Op::RescanGames, 5);
        const auto u0 = BuildUndoOne(0);
        const auto u1 = BuildUndoOne(7);
        const auto p1 = BuildNoArgs(ipc::Op::PurgeMemory);
        const auto p2 = BuildNoArgs(ipc::Op::SetSetting);
        const bool others = c1.request && !c2.request && !c3.request && e1.request && !e2.request && e3.request && g1.request && !g2.request &&
                            g3.request && std::holds_alternative<ipc::Empty>(g3.request->payload) && !g4.request && !u0.request && u1.request && p1.request && !p2.request;
        RecordResult(numbers && settings && others,
                     "Test 184c: callbacks become typed orders; poll interval seconds -> ms, bad numbers, paths, AppID 0 and unknown ids are refused locally");
    }
    // 4. The old toggle buttons: the opposite of what the last status shows.
    {
        StatusSnapshot s;
        s.mpo_disabled = true;
        s.mem_compression_enabled = true;
        s.apu_gpu_priority_active = false;
        const auto a = BuildToggleFromStatus(ipc::SettingId::MpoDisabled, s);
        const auto b = BuildToggleFromStatus(ipc::SettingId::MemoryCompressionOff, s);
        const auto d = BuildToggleFromStatus(ipc::SettingId::PowerProfile, s);
        const auto x = BuildToggleFromStatus(ipc::SettingId::GameDvr, s);
        const auto* pa = std::get_if<ipc::SettingArgs>(&a.request->payload);
        const auto* pb = std::get_if<ipc::SettingArgs>(&b.request->payload);
        const auto* pd = std::get_if<ipc::SettingArgs>(&d.request->payload);
        // The other three, in both directions, and a status that already says "on" turns it off.
        StatusSnapshot t = s;
        t.amd_vram_override_active = true;
        t.amd_shader_cache_forced = false;
        t.mmcss_gaming_optimized = true;
        const auto v = BuildToggleFromStatus(ipc::SettingId::VramReporting, t);
        const auto sc = BuildToggleFromStatus(ipc::SettingId::AmdDriverProfile, t);
        const auto mm = BuildToggleFromStatus(ipc::SettingId::MmcssGaming, t);
        const auto* pv = std::get_if<ipc::SettingArgs>(&v.request->payload);
        const auto* ps = std::get_if<ipc::SettingArgs>(&sc.request->payload);
        const auto* pm = std::get_if<ipc::SettingArgs>(&mm.request->payload);
        StatusSnapshot off;
        off.mem_compression_enabled = false; // compression already off -> the toggle turns it back on (value=false)
        const auto pc = BuildToggleFromStatus(ipc::SettingId::MemoryCompressionOff, off);
        const auto* ppc = std::get_if<ipc::SettingArgs>(&pc.request->payload);
        RecordResult(pa && !pa->value && pb && pb->value && pd && pd->value && !x.request && pv && !pv->value && ps && ps->value && pm && !pm->value &&
                         ppc && !ppc->value && pa->id == ipc::SettingId::MpoDisabled && pv->id == ipc::SettingId::VramReporting,
                     "Test 184d: toggles: MPO on -> turn off; compression enabled -> 'compression off' on; power profile off -> on");
    }
    // 5. What is read and when (fake clock).
    {
        RemoteCache c;
        // Nothing but the status before a link, and only once per interval.
        const bool first_is_status = IsRead(c.NextRead(0), ipc::Op::GetStatus);
        const bool no_repeat = !c.NextRead(10).has_value();
        c.OnLinkUp(20); // new link: everything dirty
        const bool status_again = IsRead(c.NextRead(20), ipc::Op::GetStatus);
        // Settings are read only once their screen is polled.
        const bool none_unpolled = !c.NextRead(21).has_value();
        c.NoteUiPoll(Snap::Settings, 30);
        const bool settings_first = IsRead(c.NextRead(30), ipc::Op::GetSettings);
        c.NoteUiPoll(Snap::Settings, 1530);
        const bool settings_not_again = !c.NextRead(1530).has_value();
        // The status repeats every second while the window polls, and every 30 s when it does not.
        c.NoteUiPoll(Snap::Status, 1000);
        const bool visible_1s = !c.NextRead(1019).has_value() && IsRead(c.NextRead(1020), ipc::Op::GetStatus);
        const bool hidden_30s = !c.NextRead(1020 + 5000 + 1000).has_value() && IsRead(c.NextRead(1020 + 5001 + 30000), ipc::Op::GetStatus);
        // Closed (not polled for > 5 s) and opened again: read again once.
        c.NoteUiPoll(Snap::Settings, 20000);
        const bool reopen = IsRead(c.NextRead(20000), ipc::Op::GetSettings);
        // A write that affects Settings dirties it (and the status).
        ipc::Request w;
        w.op = ipc::Op::SetSetting;
        c.OnOrderAnswered(w, Ok(), 20100);
        c.NoteUiPoll(Snap::Settings, 20100);
        const bool dirty_status = IsRead(c.NextRead(20100), ipc::Op::GetStatus);
        const bool dirty_settings = IsRead(c.NextRead(20100), ipc::Op::GetSettings) && !c.NextRead(20100).has_value();
        // A rejected write changes nothing, so nothing is read again.
        c.OnOrderAnswered(w, Rejected(ipc::Reject::Refused), 20200);
        const bool rejected_quiet = !c.NextRead(20200).has_value();
        RecordResult(first_is_status && no_repeat && status_again && none_unpolled && settings_first && settings_not_again && visible_1s && hidden_30s &&
                         reopen && dirty_status && dirty_settings && rejected_quiet,
                     "Test 184e: refresh policy with a fake clock: status 1 s / 30 s, other snapshots on open and after writes, none after a refused write");
    }
    // 6. History asks "since the last revision", and an unmodified answer keeps the rows.
    {
        RemoteCache c;
        c.OnLinkUp(0);
        c.NoteUiPoll(Snap::History, 0);
        (void)c.NextRead(0); // status
        auto h0 = c.NextRead(0);
        const auto* a0 = h0 ? std::get_if<ipc::HistoryArgs>(&h0->payload) : nullptr;
        session::HistorySnapshot snap;
        snap.revision = 9;
        snap.modified = true;
        const auto body = session::EncodeHistory(snap);
        const bool stored = body && c.StoreRead(Snap::History, *body, 0);
        c.NoteUiPoll(Snap::History, 5000);
        auto h1 = c.NextRead(5000);
        const auto* a1 = h1 ? std::get_if<ipc::HistoryArgs>(&h1->payload) : nullptr;
        // A "not modified" answer at the same revision keeps the rows already shown.
        session::HistorySnapshot full;
        full.revision = 12;
        full.modified = true;
        full.model.rows.resize(2);
        full.model.rows[0].id = 7;
        full.model.rows[1].id = 8;
        c.StoreRead(Snap::History, *session::EncodeHistory(full), 5001);
        session::HistorySnapshot same;
        same.revision = 12;
        same.modified = false;
        const bool kept_ok = c.StoreRead(Snap::History, *session::EncodeHistory(same), 5002);
        const bool kept = kept_ok && c.History().rows.size() == 2 && c.History().rows[1].id == 8;
        session::HistorySnapshot newer;
        newer.revision = 13;
        newer.modified = true;
        newer.model.rows.resize(1);
        newer.model.rows[0].id = 9;
        c.StoreRead(Snap::History, *session::EncodeHistory(newer), 5003);
        const bool replaced = c.History().rows.size() == 1 && c.History().rows[0].id == 9;
        c.NoteUiPoll(Snap::History, 10003);
        const auto h2 = c.NextRead(10003);
        const auto* a2 = h2 && h2->op == ipc::Op::GetHistory ? std::get_if<ipc::HistoryArgs>(&h2->payload) : nullptr;
        RecordResult(a0 && a0->since_revision == 0 && stored && a1 && a1->since_revision == 9 && kept && replaced && a2 && a2->since_revision == 13,
                     "Test 184f: GetHistory starts at revision 0 and then asks since the stored revision, refreshed every 5 s while open");
    }
    // 7. Orders: no link -> "Sin conexión" and nothing queued; link up -> "Enviado…", FIFO, answered by "Hecho." or the rejection.
    {
        RemoteCache c;
        const auto order = BuildNoArgs(ipc::Op::PurgeMemory);
        const auto down = c.Submit(order, 0);
        const bool refused_down = !down.accepted && down.text == kNoConnection && c.QueuedOrders() == 0;
        Connect(c);
        const auto s1 = c.Submit(order, 10);
        const auto s2 = c.Submit(BuildNoArgs(ipc::Op::GiveBackAll), 11);
        const bool queued = s1.accepted && s1.text == kSent && c.QueuedOrders() == 2 && c.StatusLine(12) == kSent;
        const auto o1 = c.NextOrder();
        const auto o2 = c.NextOrder();
        const bool fifo = o1 && o1->op == ipc::Op::PurgeMemory && o2 && o2->op == ipc::Op::GiveBackAll && !c.NextOrder().has_value() && s2.accepted;
        c.OnOrderAnswered(*o1, Ok(), 20);
        const bool done = c.StatusLine(21) == DoneText(ipc::Op::PurgeMemory);
        c.OnOrderAnswered(*o2, Rejected(ipc::Reject::LimitReached), 22);
        const bool rejected = c.StatusLine(23) == RejectedText(ipc::Reject::LimitReached);
        c.OnOrderFailed(*o2, LinkFailure::Timeout, 24);
        const bool timeout = c.StatusLine(25).find("no se sabe si") != std::string::npos;
        // "No se sabe si" outranks later texts until a status is read again; then the answer stays 30 s and the daemon's own status comes back.
        const bool sticky = c.StatusLine(26).find("no se sabe si") != std::string::npos;
        c.OnOrderAnswered(*o1, Ok(), 27);
        const bool done_hidden = c.StatusLine(28).find("no se sabe si") != std::string::npos;
        c.StoreRead(Snap::Status, StatusBody("daemon dice"), 29);
        const bool expires = c.StatusLine(29 + kNoticeMs + 1) == "daemon dice" && c.StatusLine(30) == DoneText(ipc::Op::PurgeMemory);
        RecordResult(refused_down && queued && fifo && done && rejected && timeout && sticky && done_hidden && expires,
                     "Test 184g: orders: 'Sin conexión' with no link, 'Enviado…' then 'Hecho.' or the rejection, FIFO, timeout says 'no se sabe si'");
    }
    // 8. The queue is bounded: the 17th is refused with "cola llena" and nothing queued is lost.
    {
        RemoteCache c;
        Connect(c);
        bool all_ok = true;
        for (size_t i = 0; i < kQueueCapacity; ++i) all_ok = all_ok && c.Submit(BuildNoArgs(ipc::Op::PurgeMemory), 1).accepted;
        const auto extra = c.Submit(BuildNoArgs(ipc::Op::PurgeMemory), 2);
        RecordResult(all_ok && !extra.accepted && extra.text == kQueueFull && c.QueuedOrders() == kQueueCapacity,
                     "Test 184h: the order queue holds 16; the 17th answers 'cola llena' and the 16 stay");
    }
    // 8b. Each write order answers with its own sentence: "Buscar juegos" (9904) and "Restablecer" (8000) must not leave the same line.
    {
        std::vector<std::string> seen;
        bool all = true;
        for (const ipc::Op op : ipc::kAllOps) {
            if (ipc::IsRead(op)) continue;
            const std::string t = DoneText(op);
            all = all && t.rfind("Hecho", 0) == 0 && std::find(seen.begin(), seen.end(), t) == seen.end();
            seen.push_back(t);
        }
        RecordResult(all && seen.size() == ipc::kAllOps.size() - 6,
                     "Test 184m: every write order answers with its own sentence starting with 'Hecho', never two the same");
    }
    // 9. Losing the link: the banner shows with the reason, queued orders are counted, never lost silently; coming back clears it and re-reads.
    {
        RemoteCache c;
        Connect(c);
        c.Submit(BuildNoArgs(ipc::Op::PurgeMemory), 5);
        c.Submit(BuildNoArgs(ipc::Op::GiveBackAll), 5);
        c.OnLinkDown(LinkFailure::ServerNotTrusted, 6);
        const std::string banner = c.StatusLine(7);
        const bool shown = !c.LinkUp() && banner.rfind("El daemon no está activo: ", 0) == 0 && banner.find("2 órdenes no se enviaron") != std::string::npos &&
                           c.QueuedOrders() == 0 && c.Banner() == banner;
        c.NoteUiPoll(Snap::Status, 1900);
        const bool still_status_only = IsRead(c.NextRead(2000), ipc::Op::GetStatus) && !c.NextRead(2001).has_value();
        c.OnLinkUp(3000);
        const bool back = c.LinkUp() && c.Banner().empty() && IsRead(c.NextRead(3000), ipc::Op::GetStatus);
        RecordResult(shown && still_status_only && back,
                     "Test 184i: link down -> banner with the reason and the count of unsent orders; only the status is retried; link up -> clean and re-read");
    }
    // 10. Snapshots that do not decode never replace the last good one, and say so.
    {
        RemoteCache c;
        Connect(c);
        const bool bad = c.StoreRead(Snap::Status, {0x63, 0x00}, 50);
        RecordResult(!bad && c.Status().last_action_status == "daemon dice" && c.StatusLine(51) == kBadSnapshot && c.Status().mpo_disabled,
                     "Test 184j: a body that does not decode keeps the previous snapshot and shows a notice");
    }
    // 11. I1: the internal resolution goes out as SetConfigNumber with its own id; 0 and 50..100 only.
    {
        struct Case { const char* text; bool ok; uint32_t value; };
        const Case cases[] = {{"0", true, 0}, {"50", true, 50}, {"75", true, 75}, {"100", true, 100},
                              {"49", false, 0}, {"101", false, 0}, {"abc", false, 0}};
        bool all = true;
        for (const Case& k : cases) {
            const auto built = BuildConfigNumber("unreal_internal_resolution", k.text);
            const auto* args = built.request ? std::get_if<ipc::ConfigNumberArgs>(&built.request->payload) : nullptr;
            const bool good = k.ok ? (args && args->id == ipc::ConfigNumberId::InternalResolution && args->value == k.value)
                                   : (!built.request && !built.error.empty());
            all = all && good;
            if (std::string(k.text) == "49") all = all && built.error == "Ese valor no sirve: 0 (apagado) o entre 50 y 100 %";
        }
        RecordResult(all, "Test 184k: internal resolution sends SetConfigNumber with id InternalResolution; 49/101/text are refused locally");
    }
}

void Test185() {
    // 1. The Ajustes snapshot carries the inputs: the client rebuilds the screen with ITS OWN show_experimental, and the GPU
    //    of the daemon (not "unknown") survives the trip.
    {
        SettingsScreenInputs in;
        in.device.vendor = GpuVendor::AMD;
        in.device.connection = GpuConnection::Integrated;
        in.device.driver_tweaks_allowed = true;
        in.compression_advice = CompressionAdvice::Discouraged;
        in.auto_engine_presets = true;
        in.memory_guard_active = true;
        in.elevated = false;
        in.tweaks.mpo_disabled = true;
        in.tweaks.gamedvr_disabled = true;
        in.tweaks.fse_disabled = true;
        in.tweaks.win32_priority_separation = 0x26;
        in.tweaks.kernel_paging_shield_active = true;
        in.tweaks.amd_vram_override_active = true;
        const auto body = session::EncodeSettings(BuildSettingsScreen(in));
        const auto back = body ? session::DecodeSettings(*body) : session::Decoded<SettingsScreenModel>{snapshot::ReadError::Truncated, {}};
        const auto& d = back.model.inputs;
        const bool same = back.reason == snapshot::ReadError::None && d.device.vendor == GpuVendor::AMD &&
                          d.device.connection == GpuConnection::Integrated && d.device.driver_tweaks_allowed &&
                          d.compression_advice == CompressionAdvice::Discouraged && d.auto_engine_presets && d.memory_guard_active && !d.elevated &&
                          d.tweaks.mpo_disabled && d.tweaks.gamedvr_disabled && d.tweaks.fse_disabled && d.tweaks.win32_priority_separation == 0x26 &&
                          d.tweaks.kernel_paging_shield_active && d.tweaks.amd_vram_override_active && !d.tweaks.amd_shader_cache_forced;
        size_t normal = 0, experimental = 0;
        SettingsScreenInputs local = d;
        local.show_experimental = false;
        for (const auto& f : BuildSettingsScreen(local).families) normal += f.rows.size();
        local.show_experimental = true;
        const auto with = BuildSettingsScreen(local);
        for (const auto& f : with.families) experimental += f.rows.size();
        RecordResult(same && experimental > normal && with.experimental_notice && d.device.connection != GpuConnection::Unknown,
                     "Test 185a: GetSettings carries the screen inputs (GPU, tweaks, compression advice...); the client's own show_experimental adds the experimental rows");
        // A forged enum in the inputs block is refused, not defaulted.
        auto bad = *body;
        bool refused = false;
        for (size_t i = 0; i < bad.size() && !refused; ++i) { // flip each byte to 0xEE: some position must be the vendor/connection/advice enum
            auto c = bad;
            c[i] = 0xEE;
            refused = session::DecodeSettings(c).reason == snapshot::ReadError::BadValue;
        }
        RecordResult(refused, "Test 185b: an inputs enum outside its range is refused (BadValue)");
    }
    // 2. An order whose outcome is unknown stays visible over the "no connection" banner, until a fresh status arrives.
    {
        RemoteCache c;
        Connect(c);
        c.Submit(BuildNoArgs(ipc::Op::PurgeMemory), 10);
        const auto sent = *c.NextOrder();
        c.OnOrderFailed(sent, LinkFailure::Timeout, 20);
        c.OnLinkDown(LinkFailure::Timeout, 20);
        const std::string down = c.StatusLine(21);
        const bool both = down.find("no se sabe si") != std::string::npos && down.find("El daemon no está activo") != std::string::npos &&
                          down.find("no se sabe si") < down.find("El daemon no está activo");
        // A plain "not sent" failure does not claim uncertainty.
        RemoteCache d;
        Connect(d);
        d.Submit(BuildNoArgs(ipc::Op::PurgeMemory), 10);
        const auto sent2 = *d.NextOrder();
        d.OnOrderFailed(sent2, LinkFailure::NotRunning, 20);
        d.OnLinkDown(LinkFailure::NotRunning, 20);
        const bool certain = d.StatusLine(21).find("no se sabe si") == std::string::npos;
        // Reconnect: the whole state is read again; the uncertainty text stays until the new status is stored, then goes.
        c.OnLinkUp(30);
        const bool still = c.StatusLine(31).find("no se sabe si") != std::string::npos;
        const auto r = c.NextRead(30);
        const bool reread = IsRead(r, ipc::Op::GetStatus);
        c.StoreRead(Snap::Status, StatusBody("estado real"), 32);
        const bool cleared = c.StatusLine(33).find("no se sabe si") == std::string::npos;
        RecordResult(both && certain && still && reread && cleared,
                     "Test 185c: 'no se sabe si la orden se aplicó' outranks the banner and stays after reconnecting until the status is re-read");
    }
    // 3. Toggles: SetSetting with the value computed from a FRESH status; no status, an old one, or a write just done = nothing sent.
    {
        RemoteCache c;
        const auto none = c.SubmitToggle(ipc::SettingId::MpoDisabled, 0);
        const bool no_status = !none.accepted && none.text == kNoConnection;
        Connect(c, 100);
        const auto ok = c.SubmitToggle(ipc::SettingId::MpoDisabled, 200); // status says mpo_disabled = true -> turn it off
        const auto q = c.NextOrder();
        const auto* a = q ? std::get_if<ipc::SettingArgs>(&q->payload) : nullptr;
        const bool value = ok.accepted && a && a->id == ipc::SettingId::MpoDisabled && !a->value;
        // The same id is in flight: a second click is ignored (nothing queued).
        const auto again = c.SubmitToggle(ipc::SettingId::MpoDisabled, 210);
        const bool ignored = !again.accepted && c.QueuedOrders() == 0 && again.text == kAlreadyInFlight;
        // Another id is independent.
        const auto other = c.SubmitToggle(ipc::SettingId::MmcssGaming, 211);
        const bool independent = other.accepted && c.QueuedOrders() == 1;
        (void)c.NextOrder();
        // The answer frees the id, but the status is "not fresh" until it is read again.
        c.OnOrderAnswered(*q, Ok(), 300);
        const auto stale_after_write = c.SubmitToggle(ipc::SettingId::MpoDisabled, 301);
        const bool wait_fresh = !stale_after_write.accepted && stale_after_write.text == kNoRecentData && c.QueuedOrders() == 0;
        c.StoreRead(Snap::Status, StatusBody("x"), 400);
        const bool again_ok = c.SubmitToggle(ipc::SettingId::MpoDisabled, 401).accepted;
        // An old status (> 5 s) is not used.
        const auto old = c.SubmitToggle(ipc::SettingId::PowerProfile, 400 + kStatusFreshMs + 1);
        const bool too_old = !old.accepted && old.text == kNoRecentData;
        // A link that drops frees the in-flight ids.
        RemoteCache d;
        Connect(d, 0);
        d.SubmitToggle(ipc::SettingId::MpoDisabled, 1);
        d.OnLinkDown(LinkFailure::Broken, 2);
        d.OnLinkUp(3);
        d.StoreRead(Snap::Status, StatusBody("y"), 4);
        const bool freed = d.SubmitToggle(ipc::SettingId::MpoDisabled, 5).accepted;
        RecordResult(no_status && value && ignored && independent && wait_fresh && again_ok && too_old && freed,
                     "Test 185d: toggles send SetSetting from a fresh status only, ignore a second click of the same id in flight, and release it on answer or link loss");
    }
    // 4. Shutdown rule: a bounded wait, then the thread is let go (pure decision).
    {
        const bool ok = ShutdownAction(true, 0) == ShutdownStep::Join && ShutdownAction(false, 999) == ShutdownStep::Wait &&
                        ShutdownAction(false, kShutdownJoinMs) == ShutdownStep::Detach && ShutdownAction(false, kShutdownJoinMs + 5000) == ShutdownStep::Detach &&
                        kShutdownJoinMs <= 1000;
        RecordResult(ok, "Test 185e: closing the window waits at most 1 s for the transport thread, then lets it go");
    }
    // 5. Review 2 #1: a read the daemon refuses (ok=false) or does not answer is NOT retried in a tight loop: it waits, then tries again.
    {
        RemoteCache c;
        Connect(c, 0);
        uint64_t t = 10;
        c.NoteUiPoll(Snap::Settings, t);
        const bool first = IsRead(c.NextRead(t), ipc::Op::GetSettings);
        c.OnReadFailed(Snap::Settings, ReadFailure::Refused, t);
        bool silent = true;
        for (uint64_t k = 1; k < kRefusedWaitMs; k += 7) { // the screen keeps polling meanwhile: still no read of Settings
            c.NoteUiPoll(Snap::Settings, t + k);
            const auto r = c.NextRead(t + k);
            silent = silent && !(r && r->op == ipc::Op::GetSettings);
        }
        c.NoteUiPoll(Snap::Settings, t + kRefusedWaitMs);
        const bool again = IsRead(c.NextRead(t + kRefusedWaitMs), ipc::Op::GetSettings);
        // No answer at all: the pause grows (250, 500, ...) and never passes the cap.
        RemoteCache d;
        Connect(d, 0);
        uint64_t now = 10;
        uint64_t prev_wait = 0;
        bool grows = true, capped = true;
        d.NoteUiPoll(Snap::Settings, now);
        grows = IsRead(d.NextRead(now), ipc::Op::GetSettings); // the first read; each loop below ends with the next read already taken
        for (int i = 0; i < 8 && grows; ++i) {
            d.OnReadFailed(Snap::Settings, ReadFailure::NoAnswer, now);
            uint64_t wait = 0;
            for (; wait <= kReadRetryMaxMs + 1; ++wait) {
                d.NoteUiPoll(Snap::Settings, now + wait);
                if (IsRead(d.NextRead(now + wait), ipc::Op::GetSettings)) break;
            }
            grows = grows && wait >= prev_wait && wait > 0;
            capped = capped && wait <= kReadRetryMaxMs;
            prev_wait = wait;
            now += wait; // the search above took the read at now + wait
        }
        RecordResult(first && silent && again && grows && capped && prev_wait == kReadRetryMaxMs,
                     "Test 185f: a refused read waits kRefusedWaitMs; no answer backs off exponentially up to the cap; never a tight loop");
    }
    // 6. Review 2 #5: a corrupt body is retried a bounded number of times (with a pause), then left until the screen is opened again.
    {
        RemoteCache c;
        Connect(c, 0);
        uint64_t now = 10;
        int reads = 0;
        for (int i = 0; i < 50; ++i) {
            c.NoteUiPoll(Snap::Settings, now);
            if (IsRead(c.NextRead(now), ipc::Op::GetSettings)) {
                ++reads;
                c.StoreRead(Snap::Settings, {0x63, 0x00}, now);
            }
            now += 400;
        }
        const bool bounded = reads >= 2 && reads <= 1 + static_cast<int>(kBadBodyRetries);
        // The screen is closed for a while and opened again: it reads again, and a good body clears the counter.
        now += kActiveWindowMs + 1;
        c.NoteUiPoll(Snap::Settings, now);
        const bool reopen = IsRead(c.NextRead(now), ipc::Op::GetSettings);
        SettingsScreenInputs in;
        const auto body = session::EncodeSettings(BuildSettingsScreen(in));
        const bool stored = body && c.StoreRead(Snap::Settings, *body, now);
        c.NoteUiPoll(Snap::Settings, now + 1);
        RecordResult(bounded && reopen && stored && !c.NextRead(now + 2).has_value(),
                     "Test 185g: StoreRead==false re-asks (paused) at most kBadBodyRetries times, then waits for the screen to be reopened");
    }
    // 7. Review 2 #7: queuing a write that changes the state outdates the status AT ONCE: a toggle computed from it is refused.
    {
        RemoteCache c;
        Connect(c, 0);
        const bool queued = c.Submit(BuildNoArgs(ipc::Op::GiveBackAll), 100).accepted;
        const auto t = c.SubmitToggle(ipc::SettingId::MpoDisabled, 101);
        RemoteCache d;
        Connect(d, 0);
        d.Submit(BuildUndoOne(7), 100);
        const auto t2 = d.SubmitToggle(ipc::SettingId::PowerProfile, 101);
        RemoteCache e; // SetSetting changes only its own setting (guarded by the in-flight bit): another toggle stays valid
        Connect(e, 0);
        e.Submit(BuildSetSetting("mpo_disabled", false), 100);
        const auto t3 = e.SubmitToggle(ipc::SettingId::MmcssGaming, 101);
        const auto t3_same = e.SubmitToggle(ipc::SettingId::MpoDisabled, 102);
        RemoteCache f; // a write that leaves the status alone (a game order) keeps the toggle usable
        Connect(f, 0);
        f.Submit(BuildGameOrder(ipc::Op::ExcludeGame, 5), 100);
        const bool keeps = f.SubmitToggle(ipc::SettingId::MmcssGaming, 101).accepted;
        RecordResult(queued && !t.accepted && t.text == kNoRecentData && !t2.accepted && t3.accepted && !t3_same.accepted && t3_same.text == kAlreadyInFlight && keeps,
                     "Test 185h: GiveBackAll/UndoOne queued = status no longer fresh (toggle refused); SetSetting guards only its own id; a game order does not outdate it");
    }
    // 8. Review 2 #6: a failed order and the link loss are ONE step: no moment with the link up and the order already forgotten.
    {
        RemoteCache c;
        Connect(c, 0);
        c.Submit(BuildSetSetting("mpo_disabled", true), 10);
        c.Submit(BuildNoArgs(ipc::Op::PurgeMemory), 10);
        const auto taken = c.NextOrder();
        c.OnOrderLost(*taken, LinkFailure::Timeout, 20);
        const auto late = c.Submit(BuildNoArgs(ipc::Op::PurgeMemory), 21);
        RecordResult(taken && !c.LinkUp() && c.QueuedOrders() == 0 && !late.accepted && late.text == kNoConnection &&
                         c.StatusLine(22).find("no se sabe si la orden se aplicó") != std::string::npos &&
                         c.Banner().find("1 orden no se envió") != std::string::npos,
                     "Test 185i: OnOrderLost = failed order + link down under one lock (uncertain text, queue dropped and counted, new orders refused)");
    }
    // 9. Review 2 #4: one take of the status (value or nothing), no HasStatus()+Status() pair that can disagree.
    {
        RemoteCache c;
        const bool none = !c.StatusIfKnown().has_value();
        Connect(c, 0);
        const auto s = c.StatusIfKnown();
        RecordResult(none && s && s->mpo_disabled && s->last_action_status == "daemon dice", "Test 185j: StatusIfKnown() is nothing before the first status and the snapshot after, in one lock");
    }
    // 10. Review 2 #9: numbers are trimmed like the local screen and milliseconds keep their leading zeros.
    {
        const auto a = BuildConfigNumber("min_free_ram", " 1500 ");
        const auto b = BuildConfigNumber("min_free_ram", "\t2048\t");
        const auto p = BuildConfigNumber("poll_interval", " 1,5 ");
        const auto inner = BuildConfigNumber("min_free_ram", "15 00");
        const auto blank = BuildConfigNumber("min_free_ram", "   ");
        const auto* na = a.request ? std::get_if<ipc::ConfigNumberArgs>(&a.request->payload) : nullptr;
        const auto* np = p.request ? std::get_if<ipc::ConfigNumberArgs>(&p.request->payload) : nullptr;
        RecordResult(na && na->value == 1500 && b.request && np && np->value == 1500 && !inner.request && !blank.request,
                     "Test 185k: ParseScaled trims spaces and tabs around the number (as the local screen), not inside it, and refuses blank");
        RecordResult(FormatSeconds(1050) == "1,05" && FormatSeconds(1500) == "1,5" && FormatSeconds(1000) == "1" && FormatSeconds(50) == "0,05" &&
                         FormatSeconds(1001) == "1,001",
                     "Test 185l: seconds are shown with their zeros (1,05 s, not 1,50 s), trailing zeros dropped like the local screen");
    }
}

void Test203() {
    // F6.5: a status that arrived proves the link: the bar never says "Conectando" over data (before it, it does).
    RemoteCache before;
    const std::string waiting = before.StatusLine(0);
    RemoteCache c;
    c.StoreRead(Snap::Status, StatusBody("daemon dice"), 5);
    const std::string line = c.StatusLine(6);
    RecordResult(waiting.find("Conectando") != std::string::npos && line.find("Conectando") == std::string::npos &&
                     c.Banner().empty() && c.LinkUp() && line == "daemon dice",
                 "Test 203: a stored status marks the link up; no 'Conectando' banner over data (still shown before any data)");
    // A status with nothing to say (empty last action) must not leave the first-poll banner as the footer: the GUI keeps the previous
    // text when a new one comes back empty, so the line needs its own words once the link is up.
    RemoteCache quiet;
    const std::string down = quiet.StatusLine(0);
    quiet.StoreRead(Snap::Status, StatusBody(""), 5);
    const std::string up = quiet.StatusLine(6);
    RecordResult(down.find("Conectando") != std::string::npos && quiet.LinkUp() && up == "Conectado con el daemon",
                 "Test 203b: link down = banner; link up with an empty last action = 'Conectado con el daemon', never the banner");
}

// SnapOf is the inverse of ReadOp for every snapshot; an op that is not a read answers nothing.
void Test211() {
    bool round_trip = true;
    for (size_t i = 0; i < kSnapCount; ++i) {
        const Snap snap = static_cast<Snap>(i);
        const std::optional<Snap> back = SnapOf(ReadOp(snap));
        round_trip = round_trip && back.has_value() && *back == snap;
    }
    RecordResult(round_trip, "Test 211: SnapOf(ReadOp(snap)) gives the same snapshot for all six (pure)");
    const ipc::Op writes[] = {ipc::Op::SetSetting, ipc::Op::PurgeMemory, ipc::Op::GiveBackAll, ipc::Op::ShutdownDaemon};
    bool none = true;
    for (ipc::Op op : writes) none = none && !SnapOf(op).has_value();
    RecordResult(none, "Test 211b: an order that is not a read maps to no snapshot (pure)");
}

} // namespace vftest
