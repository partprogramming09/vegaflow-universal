#pragma once
// F6.1: the GUI <-> daemon pipe protocol v1 as pure code: closed types for the 27 orders, a binary encoder and a
// validating decoder. No Windows, no pipe: the server (F6.3) and the client (F6.4) only move these bytes.
//
// Wire format, little-endian, every frame = 16-byte header + payload:
//   magic u32 | version u16 (=1) | op u16 | request_id u32 | payload_len u32 (requests <= kMaxPayloadBytes, responses <= kMaxResponsePayloadBytes)
// Request payloads are fixed by the order (see Op). A response keeps the header (its own magic, the request's op and
// id) and its payload is: status u8 (0 ok, 1 rejected) then, if rejected, the reason u8; if ok, an opaque body that
// only the six reads may carry (the content of the snapshots belongs to F6.3/F6.4).
//
// Nothing here is free text: ids are closed enums with validated ranges, games go by AppID, programs by a bare
// .exe name of [A-Za-z0-9._ -]. How MANY exceptions or manual games exist is the server's rule, not checked here.
// Decoding never reads outside the buffer, never throws on bad input and refuses with one closed reason.

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace vegaflow::ipc {

inline constexpr uint32_t kRequestMagic = 0x51524656;  // "VFRQ"
inline constexpr uint32_t kResponseMagic = 0x53524656; // "VFRS"
inline constexpr uint16_t kProtocolVersion = 1;
inline constexpr size_t kHeaderBytes = 16;
inline constexpr size_t kMaxPayloadBytes = 4096;           // a REQUEST payload
inline constexpr size_t kMaxResponsePayloadBytes = 65536;  // a RESPONSE payload (status byte + body): lists of games, history
inline constexpr size_t kMaxNameBytes = 64;
inline constexpr uint32_t kMinPollIntervalMs = 250;
inline constexpr uint32_t kMaxPollIntervalMs = 60000;

// Why a frame was refused. The first ten come from the decoder; the last two are the server's own refusals.
enum class Reject : uint8_t {
    None = 0,
    BadMagic = 1,
    UnknownVersion = 2,
    UnknownOp = 3,
    PayloadTooLarge = 4,
    Truncated = 5,
    TrailingBytes = 6,
    BadEnum = 7,
    OutOfRange = 8,
    BadName = 9,
    TooLong = 10,
    Refused = 11,      // the server will not do it (not allowed, not the interactive user, nothing to do)
    LimitReached = 12, // cardinality or rate limit, decided by the server
};

// The 27 orders. Values are the wire numbers and never change.
enum class Op : uint16_t {
    // Reads (6): a snapshot of the state
    GetStatus = 1, // state and pending start-up business
    GetSettings = 2,
    GetHistory = 3, // changes since a revision
    GetConfig = 4,
    GetPrograms = 5,
    GetGames = 6,
    // System (6)
    SetSetting = 16, // replaces the six Toggle*
    PurgeMemory = 17,
    IsolateBackground = 18,
    RestoreAffinity = 19,
    UndoOne = 20, // one journal entry
    GiveBackAll = 21,
    // Configuration and programs (5)
    SetConfigNumber = 32,
    SetConfigToggle = 33,
    SetCategoryAction = 34,
    EditException = 35,  // add or change (remove=false) or delete (remove=true) one program exception
    EditManualGame = 36, // add or delete one manual game
    // Games, by AppID, never by path (6)
    RescanGames = 48,
    ApplyEnginePreset = 49,
    RestoreGame = 50,
    ExcludeGame = 51,
    IncludeGame = 52,
    RemoveDxvk = 53,
    // Life cycle (4)
    ResolvePendingJournal = 64,
    AnswerRestorePointOffer = 65,
    FactoryResetConfig = 66,
    ShutdownDaemon = 67,
};

inline constexpr std::array<Op, 27> kAllOps = {
    Op::GetStatus,         Op::GetSettings,     Op::GetHistory,       Op::GetConfig,         Op::GetPrograms,
    Op::GetGames,          Op::SetSetting,      Op::PurgeMemory,      Op::IsolateBackground, Op::RestoreAffinity,
    Op::UndoOne,           Op::GiveBackAll,     Op::SetConfigNumber,  Op::SetConfigToggle,   Op::SetCategoryAction,
    Op::EditException,     Op::EditManualGame,  Op::RescanGames,      Op::ApplyEnginePreset, Op::RestoreGame,
    Op::ExcludeGame,       Op::IncludeGame,     Op::RemoveDxvk,       Op::ResolvePendingJournal,
    Op::AnswerRestorePointOffer, Op::FactoryResetConfig, Op::ShutdownDaemon,
};

// The six reads: the only responses that may carry a body.
bool IsRead(Op op);
bool IsKnownOp(uint16_t value);

// Closed ids (one byte on the wire). Members are provisional names for what the server maps to its own switches.
enum class SettingId : uint8_t { VramReporting = 0, PrioritySeparation, GameDvrOff, PowerProfile, EnginePresets, MemoryCompression };
enum class ConfigNumberId : uint8_t { PollIntervalMs = 0 };
enum class ConfigToggleId : uint8_t {
    RestrictGameCpuSets = 0,
    AutoVramReporting,
    AutoPrioritySeparation,
    AutoGameDvrOff,
    AutoPowerProfile,
    AutoEnginePresets
};
enum class Category : uint8_t { RecordingStreaming = 0, CallsVoice, Messaging, Browsers, StoresLaunchers, Music, CloudSync };
// The three choices of the Programs screen; "boost as game" is not an action a person can ask for.
enum class Action : uint8_t { DoNotTouch = 0, EcoOnly = 1, Throttle = 2 };
enum class JournalChoice : uint8_t { RevertAll = 0, Discard = 1 };

// How many members each enum has: the decoder's bounds. Keep each equal to its last member + 1.
inline constexpr uint8_t kSettingIdCount = static_cast<uint8_t>(SettingId::MemoryCompression) + 1;
inline constexpr uint8_t kConfigNumberIdCount = static_cast<uint8_t>(ConfigNumberId::PollIntervalMs) + 1;
inline constexpr uint8_t kConfigToggleIdCount = static_cast<uint8_t>(ConfigToggleId::AutoEnginePresets) + 1;
inline constexpr uint8_t kCategoryCount = static_cast<uint8_t>(Category::CloudSync) + 1;
inline constexpr uint8_t kActionCount = static_cast<uint8_t>(Action::Throttle) + 1;
inline constexpr uint8_t kJournalChoiceCount = static_cast<uint8_t>(JournalChoice::Discard) + 1;

// Payloads. One struct per shape; several orders share one.
struct Empty { bool operator==(const Empty&) const = default; };
struct HistoryArgs { uint64_t since_revision = 0; bool operator==(const HistoryArgs&) const = default; };
struct SettingArgs { SettingId id = SettingId::VramReporting; bool value = false; bool operator==(const SettingArgs&) const = default; };
struct JournalArgs { uint64_t journal_id = 0; bool operator==(const JournalArgs&) const = default; }; // != 0
struct ConfigNumberArgs {
    ConfigNumberId id = ConfigNumberId::PollIntervalMs;
    uint32_t value = 0;
    bool operator==(const ConfigNumberArgs&) const = default;
};
struct ConfigToggleArgs { ConfigToggleId id = ConfigToggleId::RestrictGameCpuSets; bool value = false; bool operator==(const ConfigToggleArgs&) const = default; };
struct CategoryActionArgs {
    Category category = Category::RecordingStreaming;
    Action action = Action::DoNotTouch;
    bool operator==(const CategoryActionArgs&) const = default;
};
struct ExceptionArgs {
    std::string exe_name;
    Action action = Action::DoNotTouch;
    bool remove = false;
    bool operator==(const ExceptionArgs&) const = default;
};
struct ManualGameArgs { std::string exe_name; bool remove = false; bool operator==(const ManualGameArgs&) const = default; };
struct AppArgs { uint32_t app_id = 0; bool operator==(const AppArgs&) const = default; }; // != 0
struct JournalChoiceArgs { JournalChoice choice = JournalChoice::RevertAll; bool operator==(const JournalChoiceArgs&) const = default; };
struct FlagArgs { bool value = false; bool operator==(const FlagArgs&) const = default; }; // restore-point accept, revert_all

using Payload = std::variant<Empty, HistoryArgs, SettingArgs, JournalArgs, ConfigNumberArgs, ConfigToggleArgs,
                             CategoryActionArgs, ExceptionArgs, ManualGameArgs, AppArgs, JournalChoiceArgs, FlagArgs>;

struct Request {
    uint32_t request_id = 0;
    Op op = Op::GetStatus;
    Payload payload;
    bool operator==(const Request&) const = default;
};

struct Response {
    uint32_t request_id = 0;
    Op op = Op::GetStatus;
    bool ok = true;
    Reject reason = Reject::None; // only when !ok
    std::vector<uint8_t> body;    // only when ok and op is a read (at most kMaxResponsePayloadBytes - 1 bytes)
    bool operator==(const Response&) const = default;
};

struct DecodeRequestResult {
    Reject reason = Reject::None; // None = decoded
    Request request;
};
struct DecodeResponseResult {
    Reject reason = Reject::None;
    Response response;
};

// Decoders: exactly one frame must fill the buffer. Safe with any input, including null with size 0.
DecodeRequestResult DecodeRequest(const uint8_t* data, size_t size);
DecodeResponseResult DecodeResponse(const uint8_t* data, size_t size);

// Encoders: nullopt if the value is not one the decoder would accept (wrong payload for the op, bad enum, bad name...),
// so every frame we write is a frame we read back identically.
std::optional<std::vector<uint8_t>> EncodeRequest(const Request& request);
std::optional<std::vector<uint8_t>> EncodeResponse(const Response& response);

} // namespace vegaflow::ipc
