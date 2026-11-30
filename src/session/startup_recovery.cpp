#include "session/startup_recovery.hpp"

#include <algorithm>

#include "session/restore.hpp"

namespace vegaflow::session {

StartupBaseline CaptureStartupBaseline(const ChangeJournal& journal, bool offer_allowed) {
    StartupBaseline b;
    const StartupJournalEvaluation eval = EvaluateStartupJournal(journal);
    if (eval.corrupt) return b;  // like main.cpp: a corrupt journal asks nothing
    for (const auto& e : eval.pending_recovery_entries) b.open_entry_ids.push_back(e.id);
    b.offer_restore_point = offer_allowed && ShouldOfferRestorePoint(journal);
    return b;
}

StartupRecovery::StartupRecovery(StartupRecoveryDeps deps, StartupBaseline baseline)
    : deps_(std::move(deps)), baseline_ids_(std::move(baseline.open_entry_ids)), baseline_backups_(std::move(baseline.registry_backups)), offer_open_(baseline.offer_restore_point) {}

uint32_t StartupRecovery::PendingCount() const {
    if (discarded_ || baseline_ids_.empty() || !deps_.journal) return 0;
    const ChangeJournal* j = deps_.journal();
    if (!j) return 0;
    uint32_t n = 0;
    for (const auto& e : j->Entries()) {
        if (!IsRevertibleKind(e.kind)) continue;
        if (e.status != JournalEntryStatus::Pending && e.status != JournalEntryStatus::Committed) continue;
        if (std::find(baseline_ids_.begin(), baseline_ids_.end(), e.id) != baseline_ids_.end()) ++n;
    }
    return n;
}

void StartupRecovery::Fill(StartupPending& out) const {
    out.unclean_journal_count = PendingCount();
    out.offer_restore_point = offer_open_;
}

bool StartupRecovery::Resolve(ipc::JournalChoice choice, std::string* message) {
    ChangeJournal* j = deps_.journal ? deps_.journal() : nullptr;
    if (!j || PendingCount() == 0) return false;
    if (choice == ipc::JournalChoice::Discard) {
        discarded_ = true;
        const std::string msg = "Aviso del diario descartado: los cambios pendientes siguen en el Historial";
        if (message) *message = msg;
        if (deps_.audit) deps_.audit(msg);
        return true;
    }
    // Only what an earlier session left: unrelated entries of this session stay applied.
    // Order matters: the RegBackup record holds the ORIGINAL of Windows. Restoring it first writes that original and closes
    // every open entry of the same key (also this session's, whose own "original" is the earlier session's value). Reverting the
    // journal first would write the earlier value, delete the record and leave this session's entry open to write it later.
    if (deps_.restore_registry_backups) deps_.restore_registry_backups(baseline_backups_);
    const RestoreReport rep = RestoreRecordedChangesById(*j, deps_.undo, baseline_ids_, false);
    if (message) *message = rep.summary_message;
    if (deps_.audit) deps_.audit("Diario pendiente: " + rep.summary_message);
    return true;
}

bool StartupRecovery::AnswerOffer(bool accepted, std::string* message) {
    ChangeJournal* j = deps_.journal ? deps_.journal() : nullptr;
    if (!j || !offer_open_) return false;
    offer_open_ = false;
    std::string msg;
    ExecuteRestorePointOffer(*j, deps_.undo, accepted, "VegaFlow Universal - Antes del primer cambio del registro", &msg);
    if (message) *message = msg;
    if (deps_.audit && !msg.empty()) deps_.audit("Punto de restauración: " + msg);
    return true;
}

} // namespace vegaflow::session
