// Unit tests (fake ports): the daemon's two start-up questions of the journal. Revert-all and discard apply only while
// something from an EARLIER session is open; the restore-point offer is answered once; GetStatus shows what is pending.

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "session/restore.hpp"
#include "session/startup_recovery.hpp"

#include "../test_support.hpp"
#include "fake_change_journal.hpp"

namespace vftest {
namespace {

using namespace vegaflow;
namespace s = vegaflow::session;

class FakeJournal final : public ChangeJournal {
public:
    JournalHeader header;
    std::vector<JournalEntry> entries;
    uint64_t revision = 1, next_id = 1;
    bool unclean = true;

    uint64_t Add(JournalTargetKind kind, JournalEntryStatus st, const std::string& target) {
        JournalEntry e; e.id = next_id++; e.kind = kind; e.status = st; e.target = target;
        entries.push_back(e); ++revision; return e.id;
    }
    bool Load() override { return true; }
    std::function<void()> on_begin;  // what the session does as it opens (a late baseline would see it)
    bool BeginSession() override { if (on_begin) on_begin(); return true; }
    bool EndSessionClean() override { return true; }
    bool ResetRecoveryState() override { unclean = false; return true; }
    bool SetRestorePointPrompted(bool p) override { header.restore_point_prompted = p; return true; }
    uint64_t RecordPending(JournalEntry e) override { return Add(e.kind, JournalEntryStatus::Pending, e.target); }
    bool MarkCommitted(uint64_t) override { return true; }
    bool MarkReverted(uint64_t id) override { for (auto& e : entries) if (e.id == id) e.status = JournalEntryStatus::Reverted; ++revision; return true; }
    bool MarkFailed(uint64_t, const std::string&) override { return true; }
    // Like FileChangeJournal: every open entry of the same kind and target.
    bool MarkMatchingReverted(JournalTargetKind kind, const std::string& target) override {
        for (auto& e : entries)
            if (e.kind == kind && e.target == target && (e.status == JournalEntryStatus::Pending || e.status == JournalEntryStatus::Committed))
                e.status = JournalEntryStatus::Reverted;
        ++revision;
        return true;
    }
    uint64_t RecordAuditEvent(const std::string& t, const std::string&, const std::string&) override { return Add(JournalTargetKind::AuditEvent, JournalEntryStatus::Committed, t); }
    const JournalHeader& Header() const override { return header; }
    bool DetectedPreviousUncleanExit() const override { return unclean; }
    uint32_t EffectiveUncleanStreak() const override { return 1; }
    bool IsSafeModeTriggered() const override { return false; }
    const std::vector<JournalEntry>& Entries() const override { return entries; }
    uint64_t Revision() const override { return revision; }
};

struct Rig {
    FakeJournal journal;
    FakeSystemUndo undo;
    int registry_restores = 0;
    std::vector<RegBackupRef> restored_refs;  // what the registry callback was asked to put back
    std::vector<RegBackupRef> baseline_refs;  // RegBackup records that existed at start
    std::vector<std::string> audit;
    std::function<void(const std::vector<RegBackupRef>&)> restore_hook;  // optional: what the real registry port does with the records
    std::vector<RegBackupRef> existing_backups;  // RegBackup records that exist now (the registry port's ListBackups)
    bool registry_fails_silently = false;        // the port says "failed" but reports no counts
    bool registry_fails = false;                 // the restore of the records fails and leaves them in place
    SystemUndoPort* undo_override = nullptr;                              // optional: a revert that behaves like the real one
    bool journal_present = true;
    std::unique_ptr<s::StartupRecovery> rec;

    void Start(bool offer_allowed = true) {
        if (existing_backups.empty()) existing_backups = baseline_refs;
        rec = std::make_unique<s::StartupRecovery>(
            s::StartupRecoveryDeps{[this]() -> ChangeJournal* { return journal_present ? &journal : nullptr; }, undo_override ? *undo_override : static_cast<SystemUndoPort&>(undo),
                                   [this](const std::vector<RegBackupRef>& refs, size_t* reverted, size_t* total) {
                                       ++registry_restores; restored_refs = refs; if (restore_hook) restore_hook(refs);
                                       size_t present = 0;
                                       for (const auto& ref : refs)
                                           for (auto it = existing_backups.begin(); it != existing_backups.end(); ++it)
                                               if (it->hive == ref.hive && it->record == ref.record) {
                                                   ++present;
                                                   if (!registry_fails && !registry_fails_silently) existing_backups.erase(it);
                                                   break;
                                               }
                                       if (registry_fails_silently) { if (total) *total = 0; if (reverted) *reverted = 0; return false; }
                                       if (total) *total = present;
                                       if (reverted) *reverted = registry_fails ? 0 : present;
                                       return !registry_fails || present == 0;
                                   },
                                   [this] { return existing_backups; },
                                   [this](const std::string& l) { audit.push_back(l); }},
            [&] { auto b = s::CaptureStartupBaseline(journal, offer_allowed); b.registry_backups = baseline_refs; return b; }());
    }
};

bool Open(const FakeJournal& j, uint64_t id) {
    for (const auto& e : j.entries)
        if (e.id == id) return e.status == JournalEntryStatus::Pending || e.status == JournalEntryStatus::Committed;
    return false;
}

} // namespace

void Test189() {
    std::string bad;
    using JC = ipc::JournalChoice;
    // No pending entries: both orders refused, nothing touched, Status shows nothing but the offer.
    {
        Rig r; r.Start(false);
        StartupPending p; r.rec->Fill(p);
        if (p.unclean_journal_count != 0 || p.offer_restore_point) bad += " empty-status";
        if (r.rec->Resolve(JC::RevertAll) || r.rec->Resolve(JC::Discard)) bad += " resolve-without-pending";
        if (r.rec->AnswerOffer(true) || r.undo.restore_point_calls != 0) bad += " offer-not-open";
        if (r.registry_restores != 0 || !r.undo.reverted_ids.empty()) bad += " touched";
    }
    // RevertAll reverts the leftovers (and the registry backups), then the question is closed; asking again is refused.
    {
        Rig r;
        const uint64_t a = r.journal.Add(JournalTargetKind::RegistryValue, JournalEntryStatus::Committed, "HKLM\\a");
        const uint64_t b = r.journal.Add(JournalTargetKind::PowerPlan, JournalEntryStatus::Pending, "plan");
        r.journal.Add(JournalTargetKind::AuditEvent, JournalEntryStatus::Committed, "note");  // not a change
        r.Start();
        StartupPending p; r.rec->Fill(p);
        if (p.unclean_journal_count != 2 || !p.offer_restore_point) bad += " status-pending";
        std::string msg;
        if (!r.rec->Resolve(JC::RevertAll, &msg)) bad += " revert-refused";
        if (Open(r.journal, a) || Open(r.journal, b) || r.undo.reverted_ids.size() != 2) bad += " not-reverted";
        if (r.registry_restores != 1 || msg.empty() || r.audit.empty()) bad += " backups-or-audit";
        r.rec->Fill(p);
        if (p.unclean_journal_count != 0) bad += " status-after";
        if (r.rec->Resolve(JC::RevertAll) || r.rec->Resolve(JC::Discard)) bad += " second-resolve";
    }
    // RevertAll puts back ONLY the previous session's entries and RegBackup records; this session's stay applied.
    {
        Rig r;
        const uint64_t old_a = r.journal.Add(JournalTargetKind::RegistryValue, JournalEntryStatus::Committed, "HKLM\\old");
        const uint64_t old_b = r.journal.Add(JournalTargetKind::PowerPlan, JournalEntryStatus::Pending, "old-plan");
        r.baseline_refs = {{1, L"rec-old"}};
        r.Start();
        const uint64_t mine_a = r.journal.Add(JournalTargetKind::RegistryValue, JournalEntryStatus::Committed, "HKLM\\mine");
        const uint64_t mine_b = r.journal.Add(JournalTargetKind::ProcessState, JournalEntryStatus::Pending, "mine-proc");
        if (!r.rec->Resolve(JC::RevertAll)) bad += " scoped-refused";
        if (Open(r.journal, old_a) || Open(r.journal, old_b)) bad += " scoped-old-open";
        if (!Open(r.journal, mine_a) || !Open(r.journal, mine_b)) bad += " scoped-session-reverted";
        if (r.undo.reverted_ids.size() != 2) bad += " scoped-count";
        if (r.restored_refs.size() != 1 || r.restored_refs[0].record != L"rec-old" || r.restored_refs[0].hive != 1) bad += " scoped-registry";
        // The session is still active: the journal's recovery state (unclean-exit detection) must not be reset by a filtered revert.
        if (!r.journal.unclean) bad += " scoped-reset-recovery";
        // dry_run limits to the ids and touches nothing.
        {
            Rig d;
            const uint64_t x = d.journal.Add(JournalTargetKind::RegistryValue, JournalEntryStatus::Committed, "HKLM-dry");
            const RestoreReport rep = s::RestoreRecordedChangesById(d.journal, d.undo, {x}, true);
            if (!Open(d.journal, x) || !d.undo.reverted_ids.empty() || !d.journal.unclean || rep.total_count != 1 || rep.summary_message.find("DRY-RUN") == std::string::npos) bad += " ids-dry-run";
        }
        if (r.rec->Resolve(JC::RevertAll)) bad += " scoped-second";
    }
    // Same key in both sessions: the earlier one left K=V1 (original of Windows V0 saved in RegBackup), this one rewrote it
    // (V1 -> V2, its own entry has orig V1). RevertAll must leave K at V0, consume the record once, and close BOTH entries:
    // an open entry with orig V1 would later write V1 and lose V0 for good.
    {
        struct World final : SystemUndoPort {
            std::map<std::string, std::string> values, backup;  // target -> value / saved original
            std::vector<std::string> writes;
            bool RevertEntry(const JournalEntry& e, std::string*) override { values[e.target] = e.before_value; writes.push_back(e.before_value); backup.erase(e.target); return true; }
            bool CreateRestorePoint(const std::string&, std::string*) override { return true; }
        } w;
        Rig r;
        r.undo_override = &w;
        const uint64_t id1 = r.journal.Add(JournalTargetKind::RegistryValue, JournalEntryStatus::Committed, "K");
        r.journal.entries.back().before_value = "V0";
        w.values["K"] = "V2"; w.backup["K"] = "V0";
        r.baseline_refs = {{0, L"K"}};
        r.restore_hook = [&](const std::vector<RegBackupRef>& refs) {  // RegRestoreRecord: put the original back, drop the record, close the key's entries
            for (const auto& ref : refs) {
                const std::string t(ref.record.begin(), ref.record.end());
                auto it = w.backup.find(t);
                if (it == w.backup.end()) continue;
                w.values[t] = it->second; w.writes.push_back(it->second); w.backup.erase(it);
                r.journal.MarkMatchingReverted(JournalTargetKind::RegistryValue, t);
            }
        };
        r.Start();
        const uint64_t id2 = r.journal.Add(JournalTargetKind::RegistryValue, JournalEntryStatus::Committed, "K");
        r.journal.entries.back().before_value = "V1";
        if (!r.rec->Resolve(JC::RevertAll)) bad += " collision-refused";
        if (w.values["K"] != "V0") bad += " collision-lost-original";
        if (!w.backup.empty()) bad += " collision-record-left";
        if (Open(r.journal, id1) || Open(r.journal, id2)) bad += " collision-entry-open";
        for (const auto& v : w.writes) if (v == "V1") bad += " collision-wrote-v1";
    }
    // Same key, but the RegBackup restore FAILS while the journal revert of the earlier entry succeeds (it writes V0 and drops the
    // record): this session's entry (orig V1) must be closed too, or a later UndoOne/GiveBackAll would write V1 and lose V0.
    {
        struct World final : SystemUndoPort {
            std::map<std::string, std::string> values;
            std::vector<std::string> writes;
            bool RevertEntry(const JournalEntry& e, std::string*) override { values[e.target] = e.before_value; writes.push_back(e.before_value); return true; }
            bool CreateRestorePoint(const std::string&, std::string*) override { return true; }
        } w;
        Rig r;
        r.undo_override = &w;
        const uint64_t id1 = r.journal.Add(JournalTargetKind::RegistryValue, JournalEntryStatus::Committed, "K");
        r.journal.entries.back().before_value = "V0";
        r.baseline_refs = {{0, L"K"}};
        r.registry_fails = true;
        r.Start();
        const uint64_t id2 = r.journal.Add(JournalTargetKind::RegistryValue, JournalEntryStatus::Committed, "K");
        r.journal.entries.back().before_value = "V1";
        r.rec->Resolve(JC::RevertAll);
        if (w.values["K"] != "V0") bad += " failed-restore-lost-original";
        if (Open(r.journal, id1) || Open(r.journal, id2)) bad += " failed-restore-entry-open";
    }
    // RegBackup records of the earlier session with NOTHING open in the journal still count as pending, and a failed restore of
    // a record is reported and keeps the question open (retry works once the registry lets it through).
    {
        Rig r;
        r.baseline_refs = {{0, L"orphan"}};
        r.registry_fails = true;
        r.Start();
        StartupPending p; r.rec->Fill(p);
        if (p.unclean_journal_count != 1) bad += " backups-not-counted";
        std::string msg;
        if (!r.rec->Resolve(JC::RevertAll, &msg)) bad += " backups-refused";
        if (msg.find("0 de 1") == std::string::npos) bad += " registry-failure-hidden";
        r.rec->Fill(p);
        if (p.unclean_journal_count != 1) bad += " failed-backup-closed";
        r.registry_fails = false;
        if (!r.rec->Resolve(JC::RevertAll, &msg)) bad += " retry-refused";
        r.rec->Fill(p);
        if (p.unclean_journal_count != 0 || !r.existing_backups.empty()) bad += " retry-left";
    }
    // The baseline is read BEFORE the session opens and starts changing things: what the session records right after
    // (journal entries, RegBackup records of its own) is never part of "what the earlier session left".
    {
        FakeJournal j;
        j.Add(JournalTargetKind::RegistryValue, JournalEntryStatus::Committed, "old");
        std::vector<RegBackupRef> backups = {{0, L"old"}};
        j.on_begin = [&] { j.Add(JournalTargetKind::RegistryValue, JournalEntryStatus::Committed, "vram-override"); backups.push_back({0, L"vram-override"}); };
        const s::StartupBaseline b = s::BeginSessionWithBaseline(j, [&] { return backups; }, true);
        if (b.open_entry_ids.size() != 1 || b.registry_backups.size() != 1 || b.registry_backups[0].record != L"old") bad += " baseline-late";
        FakeJournal clean;  // clean start: nothing left over, so nothing is asked
        std::vector<RegBackupRef> none;
        clean.unclean = false;
        clean.on_begin = [&] { clean.Add(JournalTargetKind::RegistryValue, JournalEntryStatus::Committed, "mine"); none.push_back({1, L"mine"}); };
        const s::StartupBaseline c = s::BeginSessionWithBaseline(clean, [&] { return none; }, true);
        if (!c.open_entry_ids.empty() || !c.registry_backups.empty()) bad += " clean-start-pending";
    }
    // A clean close that left RegBackup records saved ("Mantener") is not an unclean exit: no notice. A real unclean exit or an open entry still counts.
    {
        struct Row { const char* name; bool unclean; bool open_entry; uint32_t want; };
        const Row rows[] = {
            {"clean+backups", false, false, 0},
            {"unclean+backups", true, false, 1},
            {"clean+open entry", false, true, 2},
        };
        for (const Row& r : rows) {
            FakeJournal j;
            j.unclean = r.unclean;
            if (r.open_entry) j.Add(JournalTargetKind::RegistryValue, JournalEntryStatus::Committed, "open");
            FakeSystemUndo undo;
            const std::vector<RegBackupRef> backups = {{0, L"kept"}};
            const s::StartupBaseline b = s::BeginSessionWithBaseline(j, [&] { return backups; }, false);
            s::StartupRecovery rec(s::StartupRecoveryDeps{[&]() -> ChangeJournal* { return &j; }, undo, nullptr,
                                                          [&] { return backups; }, nullptr}, b);
            if (rec.PendingCount() != r.want) bad += std::string(" notice-") + r.name;
        }
    }
    // A restore that says "failed" without counts still keeps the question open and says so.
    {
        Rig r;
        r.baseline_refs = {{0, L"silent"}};
        r.registry_fails_silently = true;
        r.Start();
        std::string msg; StartupPending p;
        r.rec->Resolve(JC::RevertAll, &msg);
        if (msg.find("0 de 1") == std::string::npos) bad += " silent-failure-hidden";
        r.rec->Fill(p);
        if (p.unclean_journal_count != 1) bad += " silent-failure-closed";
    }
    // Discard changes nothing in the journal and closes the question.
    {
        Rig r;
        const uint64_t a = r.journal.Add(JournalTargetKind::RegistryValue, JournalEntryStatus::Committed, "HKLM\\a");
        r.baseline_refs = {{1, L"rec"}};
        r.Start();
        r.journal.Add(JournalTargetKind::RegistryValue, JournalEntryStatus::Committed, "mine");
        if (!r.rec->Resolve(JC::Discard)) bad += " discard-refused";
        if (!Open(r.journal, a) || !r.undo.reverted_ids.empty() || r.registry_restores != 0) bad += " discard-touched";
        StartupPending p; r.rec->Fill(p);
        if (p.unclean_journal_count != 0) bad += " discard-status";
        if (r.rec->Resolve(JC::RevertAll)) bad += " revert-after-discard";
    }
    // A failed revert keeps the question open (retry); entries recorded AFTER the baseline are not "pending".
    {
        Rig r;
        r.journal.Add(JournalTargetKind::RegistryValue, JournalEntryStatus::Committed, "stuck");
        r.undo.fail_targets.insert("stuck");
        r.Start();
        r.journal.Add(JournalTargetKind::RegistryValue, JournalEntryStatus::Committed, "this-session");
        StartupPending p; r.rec->Fill(p);
        if (p.unclean_journal_count != 1) bad += " baseline-only";
        r.rec->Resolve(JC::RevertAll);
        r.rec->Fill(p);
        if (p.unclean_journal_count != 1) bad += " failed-stays-open";
    }
    // No journal (corrupt): nothing is asked, both orders refused.
    {
        Rig r; r.journal.header.corrupt = true;
        r.journal.Add(JournalTargetKind::RegistryValue, JournalEntryStatus::Committed, "x");
        r.Start();
        StartupPending p; r.rec->Fill(p);
        if (p.unclean_journal_count != 0 || p.offer_restore_point || r.rec->Resolve(JC::RevertAll) || r.rec->AnswerOffer(true)) bad += " corrupt";
        Rig q; q.Start(); q.journal_present = false;
        if (q.rec->AnswerOffer(true) || q.rec->Resolve(JC::Discard)) bad += " no-journal";
    }
    // The restore-point offer: accept creates the point and marks the journal; decline creates nothing; answered once.
    {
        Rig r; r.Start();
        if (!r.rec->OfferOpen() || !r.rec->AnswerOffer(true) || r.undo.restore_point_calls != 1 || !r.journal.header.restore_point_prompted) bad += " accept";
        if (r.rec->OfferOpen() || r.rec->AnswerOffer(true) || r.undo.restore_point_calls != 1) bad += " twice";
        Rig n; n.Start();
        if (!n.rec->AnswerOffer(false) || n.undo.restore_point_calls != 0 || !n.journal.header.restore_point_prompted) bad += " decline";
        Rig f; f.undo.restore_point_succeeds = false; f.Start();
        std::string msg;
        if (!f.rec->AnswerOffer(true, &msg) || f.rec->OfferOpen() || msg.empty()) bad += " windows-refused";
        // Already prompted in main.cpp (visible console): no offer. Safe mode / --once: not allowed.
        Rig p1; p1.journal.header.restore_point_prompted = true; p1.Start();
        Rig p2; p2.Start(false);
        if (p1.rec->OfferOpen() || p2.rec->OfferOpen()) bad += " offer-gating";
    }
    RecordResult(bad.empty(), "Test 189: daemon start-up recovery: revert/discard/offer apply only while open, status shows them",
                 bad.empty() ? "all cases" : bad);
}

} // namespace vftest
