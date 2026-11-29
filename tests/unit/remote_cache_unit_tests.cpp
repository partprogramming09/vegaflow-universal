// F6.4b unit tests: the pure half of the GUI as a pipe client (session/remote_cache): Reject -> Spanish texts, GUI callbacks ->
// orders, what is read and when (fake clock), the bounded order queue and the "no connection" behaviour.
// Called by tests/test_main.cpp; see tests/test_support.hpp.

#include <string>
#include <vector>

#include "session/remote_cache.hpp"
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
        RecordResult(all && RejectedText(ipc::Reject::Refused).rfind("El daemon lo rechazó: ", 0) == 0 &&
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
        RecordResult(pa && !pa->value && pb && pb->value && pd && pd->value && !x.request,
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
        RecordResult(a0 && a0->since_revision == 0 && stored && a1 && a1->since_revision == 9,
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
        const bool done = c.StatusLine(21) == kDone;
        c.OnOrderAnswered(*o2, Rejected(ipc::Reject::LimitReached), 22);
        const bool rejected = c.StatusLine(23) == RejectedText(ipc::Reject::LimitReached);
        c.OnOrderFailed(*o2, LinkFailure::Timeout, 24);
        const bool timeout = c.StatusLine(25).find("no se sabe si") != std::string::npos;
        // The answer stays in the bar for 30 s, then the daemon's own status comes back.
        const bool expires = c.StatusLine(24 + kNoticeMs + 1) == "daemon dice";
        RecordResult(refused_down && queued && fifo && done && rejected && timeout && expires,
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
}

} // namespace vftest
