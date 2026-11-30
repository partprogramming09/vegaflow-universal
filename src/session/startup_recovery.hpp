#pragma once
// F6.4d: the two start-up questions of the journal (revert what an unclean exit left; offer a Windows restore point) for a
// daemon that has no dialogs. The GUI in process asks them with message boxes in main.cpp; here they are held open until
// the pipe GUI answers (ResolvePendingJournal / AnswerRestorePointOffer) and shown in GetStatus (StartupPending).
//
// The baseline is taken ONCE, before the daemon applies anything of its own: the entries a previous session left open.
// What the daemon records afterwards is not "pending": RevertAll puts back ONLY the baseline journal entries and the
// RegBackup records that existed at start, never what this session changed. Same undo as main.cpp, narrowed to the baseline; ExecuteRestorePointOffer for the offer; nothing new is written anywhere else.
// Not thread-safe: runs on the daemon loop thread, like DaemonControl.

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "model/ipc_protocol.hpp"
#include "model/status_snapshot.hpp"
#include "ports/change_journal.hpp"
#include "ports/registry.hpp"

namespace vegaflow::session {

struct StartupRecoveryDeps {
    std::function<ChangeJournal*()> journal;                // the active journal; null = none (corrupt or not started)
    SystemUndoPort& undo;
    std::function<void(const std::vector<RegBackupRef>&)> restore_registry_backups;  // RegBackup: put these saved originals back
    std::function<void(const std::string&)> audit;
};

// What main.cpp saw at start: ids of the open revertible entries, and whether the restore point is still to be offered.
struct StartupBaseline {
    std::vector<uint64_t> open_entry_ids;
    bool offer_restore_point = false;
    std::vector<RegBackupRef> registry_backups;  // RegBackup records that existed at start (filled by the daemon from the registry port)
};

// Reads the baseline from the journal. The offer is made only if `offer_allowed` (not safe mode, not a --once run).
StartupBaseline CaptureStartupBaseline(const ChangeJournal& journal, bool offer_allowed);

class StartupRecovery {
public:
    StartupRecovery(StartupRecoveryDeps deps, StartupBaseline baseline);

    uint32_t PendingCount() const;  // baseline entries still open; 0 once discarded or reverted
    bool OfferOpen() const { return offer_open_; }
    void Fill(StartupPending& out) const;  // sets unclean_journal_count and offer_restore_point only

    // false = nothing was pending (the order is Refused). RevertAll leaves the question open if some entry could not be
    // reverted, so the person can try again; its message is in `message`.
    bool Resolve(ipc::JournalChoice choice, std::string* message = nullptr);
    // false = no offer was open. The offer closes once answered (the journal remembers it), even if Windows refused the point.
    bool AnswerOffer(bool accepted, std::string* message = nullptr);

private:
    StartupRecoveryDeps deps_;
    std::vector<uint64_t> baseline_ids_;
    std::vector<RegBackupRef> baseline_backups_;
    bool offer_open_ = false;
    bool discarded_ = false;
};

} // namespace vegaflow::session
