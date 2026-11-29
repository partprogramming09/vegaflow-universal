#pragma once
// F6.3a-2: the six reads of the pipe as bytes. For each model an Encode (model -> body of the read response) and a Decode
// (body -> model, what the GUI client will do). The body is: version u8 (=1) then the fields in the order of the structs
// below; the codec (model/snapshot_codec.hpp) fixes scalars, strings and lists. A body must fit one response:
// kMaxBodyBytes = kMaxResponsePayloadBytes - 1 (the status byte takes one). Encode returns nullopt when it does not fit
// (or a list is over its cap): ControlSurface then answers Refused / LimitReached and sends nothing.
//
// What each snapshot cuts, on purpose (the GUI shows the same screens either way):
//  - Every text field is clipped to 512 bytes at a character boundary (snapshot::Clip): a longer tip loses its tail.
//  - Status: the free text of SystemInfoSnapshot and active_game_path are not carried (see model/status_snapshot.hpp).
//  - Settings: per row only the catalog id travels, with the live state (on, labels, texts). The fixed part (name, target
//    registry key, change...) is the catalog the client already has, so no registry path is ever sent as free text. A row
//    whose id the client's catalog does not know is refused (BadValue).
//  - History: the newest kMaxHistoryRows rows; if they still do not fit, the oldest rows are dropped until they do.
//    GetHistory(since): when the revision did not change the body is only the "not modified" header and the client keeps its copy.
//  - Config: every group and row (at most kMaxConfigGroups x kMaxConfigRows); no row is cut, over the cap = nullopt.
//  - Programs: every category, exception and manual game up to their caps; over a cap = nullopt.
//  - Games: ALL rows up to kMaxGameRows, none cut; a library that does not fit in 64 KiB gives nullopt (LimitReached),
//    never a partial list.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "model/ipc_protocol.hpp"
#include "model/snapshot_codec.hpp"
#include "model/status_snapshot.hpp"
#include "session/config_screen.hpp"
#include "session/games_screen.hpp"
#include "session/history_screen.hpp"
#include "session/programs_screen.hpp"
#include "session/settings_screen.hpp"

namespace vegaflow::session {

inline constexpr size_t kMaxBodyBytes = ipc::kMaxResponsePayloadBytes - 1;
inline constexpr size_t kMaxHistoryRows = 100;
inline constexpr size_t kMaxGameRows = 1024;
inline constexpr size_t kMaxGameChanges = 32; // "key=value" lines per game
inline constexpr size_t kMaxConfigGroups = 16;
inline constexpr size_t kMaxConfigRows = 32;
inline constexpr size_t kMaxProgramCategories = 16;
inline constexpr size_t kMaxProgramExceptions = 256;
inline constexpr size_t kMaxProgramGames = 256;
inline constexpr size_t kMaxSettingFamilies = 8;
inline constexpr size_t kMaxSettingRows = 64;
inline constexpr size_t kMaxCpuSets = 1024;

template <typename T>
struct Decoded {
    snapshot::ReadError reason = snapshot::ReadError::None; // None = decoded
    T model{};
};

// The history reply: the revision of the journal and, unless the client already has it, its rows.
struct HistorySnapshot {
    uint64_t revision = 0;
    bool modified = true; // false: the client's copy at `revision` is current, `model` is empty
    HistoryScreenModel model;
};

using Body = std::optional<std::vector<uint8_t>>;

Body EncodeStatus(const StatusSnapshot& m);
Decoded<StatusSnapshot> DecodeStatus(const std::vector<uint8_t>& b);
Body EncodeSettings(const SettingsScreenModel& m);
Decoded<SettingsScreenModel> DecodeSettings(const std::vector<uint8_t>& b);
Body EncodeHistory(const HistorySnapshot& m);
Decoded<HistorySnapshot> DecodeHistory(const std::vector<uint8_t>& b);
Body EncodeConfig(const ConfigScreenModel& m);
Decoded<ConfigScreenModel> DecodeConfig(const std::vector<uint8_t>& b);
Body EncodePrograms(const ProgramsScreenModel& m);
Decoded<ProgramsScreenModel> DecodePrograms(const std::vector<uint8_t>& b);
Body EncodeGames(const GamesScreenModel& m);
Decoded<GamesScreenModel> DecodeGames(const std::vector<uint8_t>& b);

} // namespace vegaflow::session
