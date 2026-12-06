// Unit test (F6.1): the GUI<->daemon pipe protocol as pure code. Every request round-trips byte for byte, every rejection
// reason is reachable, and no truncated, oversized or random buffer makes the decoder read outside it.

#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "model/ipc_protocol.hpp"
#include "../test_support.hpp"

namespace vftest {

namespace {

using namespace vegaflow::ipc;
using Bytes = std::vector<uint8_t>;

void Put16(Bytes& b, uint16_t v) { for (int i = 0; i < 2; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i))); }
void Put32(Bytes& b, uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i))); }
void Put64(Bytes& b, uint64_t v) { for (int i = 0; i < 8; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i))); }

// A frame written by hand (not through Encode) so the wire layout is tested independently.
Bytes Frame(uint32_t magic, uint16_t version, uint16_t op, uint32_t id, const Bytes& payload, int64_t len_override = -1) {
    Bytes b;
    Put32(b, magic);
    Put16(b, version);
    Put16(b, op);
    Put32(b, id);
    Put32(b, len_override >= 0 ? static_cast<uint32_t>(len_override) : static_cast<uint32_t>(payload.size()));
    b.insert(b.end(), payload.begin(), payload.end());
    return b;
}
Bytes Req(uint16_t op, const Bytes& payload, int64_t len_override = -1) {
    return Frame(kRequestMagic, kProtocolVersion, op, 7, payload, len_override);
}
Bytes Name(const std::string& s) {
    Bytes b{static_cast<uint8_t>(s.size())};
    b.insert(b.end(), s.begin(), s.end());
    return b;
}
Bytes Cat(Bytes a, const Bytes& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

Reject Why(const Bytes& b) { return DecodeRequest(b.data(), b.size()).reason; }

struct Sample {
    Request request;
};

std::vector<Request> AllRequests() {
    auto r = [](Op op, Payload p) { return Request{42, op, std::move(p)}; };
    return {
        r(Op::GetStatus, Empty{}),
        r(Op::GetSettings, Empty{}),
        r(Op::GetHistory, HistoryArgs{0x0102030405060708ULL}),
        r(Op::GetConfig, Empty{}),
        r(Op::GetPrograms, Empty{}),
        r(Op::GetGames, Empty{}),
        r(Op::SetSetting, SettingArgs{SettingId::PowerProfile, true}),
        r(Op::PurgeMemory, Empty{}),
        r(Op::IsolateBackground, Empty{}),
        r(Op::RestoreAffinity, Empty{}),
        r(Op::UndoOne, JournalArgs{0xFFFFFFFFFFFFFFFFULL}),
        r(Op::GiveBackAll, Empty{}),
        r(Op::SetConfigNumber, ConfigNumberArgs{ConfigNumberId::PollInterval, 1500}),
        r(Op::SetConfigToggle, ConfigToggleArgs{ConfigToggleId::HeavyWorkAsGame, false}),
        r(Op::SetCategoryAction, CategoryActionArgs{Category::CloudSync, Action::Throttle}),
        r(Op::EditException, ExceptionArgs{"My Game-2.exe", Action::EcoOnly, false}),
        r(Op::EditManualGame, ManualGameArgs{"juego.EXE", true}),
        r(Op::SetGameInternalResolution, GameResolutionArgs{"Juego.exe", 85, false}),
        r(Op::SetGameInternalResolution, GameResolutionArgs{"Juego.exe", 0, true}),
        r(Op::RescanGames, Empty{}), // F6.4b: a rescan has no game, so no AppID
        r(Op::ApplyEnginePreset, AppArgs{1}),
        r(Op::RestoreGame, AppArgs{0xFFFFFFFFu}),
        r(Op::ExcludeGame, AppArgs{730}),
        r(Op::IncludeGame, AppArgs{730}),
        r(Op::RemoveDxvk, AppArgs{440}),
        r(Op::ResolvePendingJournal, JournalChoiceArgs{JournalChoice::Discard}),
        r(Op::AnswerRestorePointOffer, FlagArgs{true}),
        r(Op::FactoryResetConfig, Empty{}),
        r(Op::ShutdownDaemon, FlagArgs{true}),
    };
}

// Small deterministic generator (xorshift32): the same buffers on every run.
struct Rng {
    uint32_t s;
    uint32_t Next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
};

} // namespace

void Test172() {
    std::string failures;
    auto check = [&](bool ok, const std::string& what) {
        if (!ok) failures += what + "; ";
    };

    // 1. The 28 orders: all present once, each round-trips and encodes to a frame a second decode reads back.
    const std::vector<Request> all = AllRequests();
    std::set<uint16_t> seen;
    for (const Request& q : all) seen.insert(static_cast<uint16_t>(q.op));
    // 29 requests: order 28 has two rows (set and remove), every other order one.
    check(all.size() == 29 && seen.size() == 28 && kAllOps.size() == 28, "28 distinct orders");
    for (Op op : kAllOps) check(seen.count(static_cast<uint16_t>(op)) == 1, "table misses an Op");
    for (const Request& q : all) {
        const auto bytes = EncodeRequest(q);
        const std::string tag = "op " + std::to_string(static_cast<int>(q.op));
        check(bytes.has_value(), tag + " encodes");
        if (!bytes) continue;
        const auto back = DecodeRequest(bytes->data(), bytes->size());
        check(back.reason == Reject::None && back.request == q, tag + " round-trips");
        const auto again = EncodeRequest(back.request);
        check(again.has_value() && *again == *bytes, tag + " re-encodes the same bytes");
        // 2. Every shorter prefix is Truncated and never crashes.
        for (size_t len = 0; len < bytes->size(); ++len) {
            check(DecodeRequest(bytes->data(), len).reason == Reject::Truncated, tag + " prefix " + std::to_string(len));
        }
    }

    // 3. Wire layout: little-endian header and payload, written out by hand.
    {
        Bytes want;
        Put32(want, kRequestMagic);
        Put16(want, 1);
        Put16(want, static_cast<uint16_t>(Op::GetHistory));
        Put32(want, 42);
        Put32(want, 8);
        Put64(want, 0x0102030405060708ULL);
        const auto got = EncodeRequest(Request{42, Op::GetHistory, HistoryArgs{0x0102030405060708ULL}});
        check(got.has_value() && *got == want, "golden GetHistory bytes");
        check(kHeaderBytes == 16 && kMaxPayloadBytes == 4096 && kMaxResponsePayloadBytes == 65536 && kProtocolVersion == 1, "constants");
    }

    // 4. Every rejection reason, from raw frames.
    struct Case { const char* name; Bytes frame; Reject want; };
    const uint16_t kHist = static_cast<uint16_t>(Op::GetHistory);
    const uint16_t kSet = static_cast<uint16_t>(Op::SetSetting);
    const uint16_t kNum = static_cast<uint16_t>(Op::SetConfigNumber);
    const uint16_t kExc = static_cast<uint16_t>(Op::EditException);
    const uint16_t kMan = static_cast<uint16_t>(Op::EditManualGame);
    const uint16_t kRes = static_cast<uint16_t>(Op::SetGameInternalResolution);
    const uint16_t kApp = static_cast<uint16_t>(Op::RestoreGame);
    const uint16_t kStatus = static_cast<uint16_t>(Op::GetStatus);
    Bytes hist8; Put64(hist8, 1);
    const std::vector<Case> cases = {
        {"bad magic", Frame(0xDEADBEEF, 1, kStatus, 1, {}), Reject::BadMagic},
        {"response magic on a request", Frame(kResponseMagic, 1, kStatus, 1, {}), Reject::BadMagic},
        {"version 0", Frame(kRequestMagic, 0, kStatus, 1, {}), Reject::UnknownVersion},
        {"version 2", Frame(kRequestMagic, 2, kStatus, 1, {}), Reject::UnknownVersion},
        {"version 65535", Frame(kRequestMagic, 0xFFFF, kStatus, 1, {}), Reject::UnknownVersion},
        {"op 0", Req(0, {}), Reject::UnknownOp},
        {"op 999", Req(999, {}), Reject::UnknownOp},
        {"op 65535", Req(0xFFFF, {}), Reject::UnknownOp},
        {"payload_len over the maximum", Req(kStatus, {}, 4097), Reject::PayloadTooLarge},
        {"payload_len 0xFFFFFFFF", Req(kStatus, {}, 0xFFFFFFFFLL), Reject::PayloadTooLarge},
        {"payload_len above the buffer", Req(kHist, hist8, 9), Reject::Truncated},
        {"payload shorter than the order needs", Req(kHist, Bytes(7, 0)), Reject::Truncated},
        {"extra bytes after the payload", Req(kStatus, Bytes{1}), Reject::TrailingBytes},
        {"extra bytes inside payload_len", Req(kHist, Cat(hist8, Bytes{0})), Reject::TrailingBytes},
        {"buffer longer than payload_len", Cat(Req(kHist, hist8), Bytes{0}), Reject::TrailingBytes},
        {"setting id out of the enum", Req(kSet, Bytes{200, 1}), Reject::BadEnum},
        {"bool = 2", Req(kSet, Bytes{0, 2}), Reject::BadEnum},
        {"bool = 255", Req(kSet, Bytes{0, 255}), Reject::BadEnum},
        {"config number id out of the enum", Req(kNum, Cat(Bytes{99}, Bytes{1, 0, 0, 0})), Reject::BadEnum},
        {"poll interval below range", Req(kNum, Cat(Bytes{0}, Bytes{1, 0, 0, 0})), Reject::OutOfRange},
        {"poll interval above range", Req(kNum, Cat(Bytes{0}, Bytes{0xFF, 0xFF, 0xFF, 0xFF})), Reject::OutOfRange},
        {"app_id 0", Req(kApp, Bytes{0, 0, 0, 0}), Reject::OutOfRange},
        {"journal_id 0", Req(static_cast<uint16_t>(Op::UndoOne), Bytes(8, 0)), Reject::OutOfRange},
        {"action out of the enum", Req(static_cast<uint16_t>(Op::SetCategoryAction), Bytes{0, 9}), Reject::BadEnum},
        {"BoostAsGame is not a choice", Req(static_cast<uint16_t>(Op::SetCategoryAction), Bytes{0, 3}), Reject::BadEnum},
        {"category out of the enum", Req(static_cast<uint16_t>(Op::SetCategoryAction), Bytes{7, 1}), Reject::BadEnum},
        {"journal choice out of the enum", Req(static_cast<uint16_t>(Op::ResolvePendingJournal), Bytes{2}), Reject::BadEnum},
        {"name with ..\\", Req(kMan, Cat(Bytes{0}, Name("..\\x.exe"))), Reject::BadName},
        {"name with a path", Req(kMan, Cat(Bytes{0}, Name("C:\\Games\\a.exe"))), Reject::BadName},
        {"name with a slash", Req(kMan, Cat(Bytes{0}, Name("dir/a.exe"))), Reject::BadName},
        {"name without .exe", Req(kMan, Cat(Bytes{0}, Name("game"))), Reject::BadName},
        {"name .exe only", Req(kMan, Cat(Bytes{0}, Name(".exe"))), Reject::BadName},
        {"name with a quote", Req(kMan, Cat(Bytes{0}, Name("a\".exe"))), Reject::BadName},
        {"name with a NUL byte", Req(kMan, Cat(Bytes{0}, Name(std::string("a\0b.exe", 7)))), Reject::BadName},
        {"name with a high byte", Req(kMan, Cat(Bytes{0}, Name("\xC3\xA9.exe"))), Reject::BadName},
        {"stem ..", Req(kMan, Cat(Bytes{0}, Name("..exe"))), Reject::BadName},
        {"stem with .. inside", Req(kMan, Cat(Bytes{0}, Name("a..b.exe"))), Reject::BadName},
        {"stem of one space", Req(kMan, Cat(Bytes{0}, Name(" .exe"))), Reject::BadName},
        {"stem ending in a dot", Req(kMan, Cat(Bytes{0}, Name("a..exe"))), Reject::BadName},
        {"stem ending in a space", Req(kMan, Cat(Bytes{0}, Name("a .exe"))), Reject::BadName},
        {"stem starting with a dot", Req(kMan, Cat(Bytes{0}, Name(".a.exe"))), Reject::BadName},
        {"stem starting with a dash", Req(kMan, Cat(Bytes{0}, Name("-a.exe"))), Reject::BadName},
        {"stem starting with an underscore", Req(kMan, Cat(Bytes{0}, Name("_a.exe"))), Reject::BadName},
        {"stem starting with a space", Req(kMan, Cat(Bytes{0}, Name(" a.exe"))), Reject::BadName},
        {"config toggle id out of the enum", Req(static_cast<uint16_t>(Op::SetConfigToggle), Bytes{6, 1}), Reject::BadEnum},
        {"poll interval 249", Req(kNum, Cat(Bytes{0}, Bytes{249, 0, 0, 0})), Reject::OutOfRange},
        {"poll interval 60001", Req(kNum, Cat(Bytes{0}, Bytes{0x61, 0xEA, 0, 0})), Reject::OutOfRange},
        {"empty name", Req(kMan, Cat(Bytes{0}, Name(""))), Reject::BadName},
        {"game resolution 30", Req(kRes, Cat(Bytes{30, 0}, Name("a.exe"))), Reject::OutOfRange},
        {"game resolution 101", Req(kRes, Cat(Bytes{101, 0}, Name("a.exe"))), Reject::OutOfRange},
        {"game resolution bool = 2", Req(kRes, Cat(Bytes{85, 2}, Name("a.exe"))), Reject::BadEnum},
        {"game resolution name with a path", Req(kRes, Cat(Bytes{85, 0}, Name("C:\\Games\\a.exe"))), Reject::BadName},
        {"game resolution name without .exe", Req(kRes, Cat(Bytes{85, 0}, Name("a.txt"))), Reject::BadName},
        {"game resolution without a name", Req(kRes, Bytes{85, 0}), Reject::Truncated},
        {"game resolution with extra bytes", Req(kRes, Cat(Cat(Bytes{85, 0}, Name("a.exe")), Bytes{0})), Reject::TrailingBytes},
        {"name of 65 bytes", Req(kMan, Cat(Bytes{0}, Name(std::string(61, 'a') + ".exe"))), Reject::TooLong},
        {"name length byte 255", Req(kMan, Bytes{0, 255}), Reject::TooLong},
        {"name length beyond the payload", Req(kMan, Bytes{0, 10, 'a'}), Reject::Truncated},
        {"exception name with a path", Req(kExc, Cat(Bytes{1, 0}, Name("a\\b.exe"))), Reject::BadName},
        {"exception remove flag = 2", Req(kExc, Cat(Bytes{1, 2}, Name("a.exe"))), Reject::BadEnum},
    };
    std::set<uint8_t> reasons{static_cast<uint8_t>(Reject::None)};
    for (const Case& c : cases) {
        check(Why(c.frame) == c.want, std::string("reject: ") + c.name);
        reasons.insert(static_cast<uint8_t>(c.want));
    }
    // The server's own two reasons travel in responses.
    for (Reject server : {Reject::Refused, Reject::LimitReached}) {
        const auto bytes = EncodeResponse(Response{5, Op::GiveBackAll, false, server, {}});
        const auto back = bytes ? DecodeResponse(bytes->data(), bytes->size()) : DecodeResponseResult{Reject::Truncated, {}};
        check(back.reason == Reject::None && back.response.reason == server, "server reason round-trips");
        reasons.insert(static_cast<uint8_t>(server));
    }
    check(reasons.size() == 13, "every Reject value has a case (" + std::to_string(reasons.size()) + ")");

    // Names at the edge are accepted: 64 bytes, every allowed character, .exe in any case.
    check(Why(Req(kMan, Cat(Bytes{0}, Name(std::string(60, 'a') + ".exe")))) == Reject::None, "name of 64 bytes");
    check(Why(Req(kMan, Cat(Bytes{0}, Name("A-b_c.d 9.ExE")))) == Reject::None, "name with every allowed character");
    check(Why(Req(kMan, Cat(Bytes{0}, Name("a.b.exe")))) == Reject::None, "stem with single dots");
    check(Why(Req(kMan, Cat(Bytes{0}, Name("9 a-b_c.exe")))) == Reject::None, "stem starting with a digit");
    check(Why(Req(kNum, Cat(Bytes{0}, Bytes{250, 0, 0, 0}))) == Reject::None, "poll interval 250");
    check(Why(Req(kNum, Cat(Bytes{0}, Bytes{0x60, 0xEA, 0, 0}))) == Reject::None, "poll interval 60000");
    // F6.3a: every config number has its own range (the ones config_rules.rs enforces); the id after the last is a BadEnum.
    {
        struct Edge { uint8_t id; uint32_t min, max; };
        const Edge edges[] = {{0, 250, 60000}, {1, 128, 1048576}, {2, 128, 1048576}, {3, 10, 3600}, {4, 1, 100000}};
        check(kConfigNumberIdCount == 6, "six config numbers");
        for (const Edge& e : edges) {
            auto num = [&](uint32_t v) { Bytes p{e.id}; Put32(p, v); return Why(Req(kNum, p)); };
            check(num(e.min) == Reject::None && num(e.max) == Reject::None, "number id " + std::to_string(e.id) + " edges accepted");
            check(num(e.min - 1) == Reject::OutOfRange && num(e.max + 1) == Reject::OutOfRange, "number id " + std::to_string(e.id) + " outside refused");
            const ConfigNumberId id = static_cast<ConfigNumberId>(e.id);
            check(NumberRange(id).min == e.min && NumberRange(id).max == e.max, "NumberRange matches");
        }
        // I1: internal resolution is 0 (off) or 50..100, so its range stays 50..100 but 0 is accepted too.
        const NumberLimits internal = NumberRange(ConfigNumberId::InternalResolution);
        check(internal.min == kMinInternalResolution && internal.max == kMaxInternalResolution, "internal resolution range is 50..100");
        struct NumCase { uint8_t id; uint32_t value; Reject want; };
        const NumCase num_cases[] = {
            {5, 0, Reject::None},   {5, 50, Reject::None},  {5, 100, Reject::None},
            {5, 1, Reject::OutOfRange}, {5, 49, Reject::OutOfRange}, {5, 101, Reject::OutOfRange},
            {6, 0, Reject::BadEnum},
        };
        for (const NumCase& c : num_cases) {
            Bytes p{c.id};
            Put32(p, c.value);
            check(Why(Req(kNum, p)) == c.want, "config number id " + std::to_string(c.id) + " value " + std::to_string(c.value));
        }
        check(kSettingIdCount == 11 && kConfigToggleIdCount == 2 && kCategoryCount == 7, "enum sizes are the real id lists");
    }
    check(!EncodeRequest(Request{1, Op::EditManualGame, ManualGameArgs{"a..b.exe", false}}).has_value(), "encode stem with ..");
    check(!EncodeRequest(Request{1, Op::SetConfigToggle, ConfigToggleArgs{static_cast<ConfigToggleId>(kConfigToggleIdCount), true}}).has_value(),
          "encode toggle id out of range");
    // The encoder refuses what the decoder would refuse.
    check(!EncodeRequest(Request{1, Op::EditManualGame, ManualGameArgs{"..\\x.exe", false}}).has_value(), "encode bad name");
    check(!EncodeRequest(Request{1, Op::GetStatus, AppArgs{1}}).has_value(), "encode payload of another order");
    check(!EncodeRequest(Request{1, Op::RestoreGame, AppArgs{0}}).has_value(), "encode app_id 0");
    check(!EncodeRequest(Request{1, Op::RescanGames, AppArgs{1}}).has_value(), "encode RescanGames with an AppID (it carries none)");
    check(!EncodeRequest(Request{1, static_cast<Op>(0x7777), Empty{}}).has_value(), "encode unknown op");

    // 5. Responses: ok with and without a body (reads only), rejected with each reason, and bad ones.
    {
        const Response ok_read{9, Op::GetGames, true, Reject::None, Bytes{1, 2, 3}};
        const Response ok_write{9, Op::PurgeMemory, true, Reject::None, {}};
        const Response refused{9, Op::PurgeMemory, false, Reject::Refused, {}};
        for (const Response& r : {ok_read, ok_write, refused}) {
            const auto bytes = EncodeResponse(r);
            check(bytes.has_value(), "response encodes");
            if (!bytes) continue;
            const auto back = DecodeResponse(bytes->data(), bytes->size());
            check(back.reason == Reject::None && back.response == r, "response round-trips");
            for (size_t len = 0; len < bytes->size(); ++len) {
                check(DecodeResponse(bytes->data(), len).reason == Reject::Truncated, "response prefix");
            }
        }
        check(!EncodeResponse(Response{1, Op::PurgeMemory, true, Reject::None, Bytes{1}}).has_value(), "body on a non-read");
        // F6.3a: a response body may exceed the 4096 of a request, up to 65535 bytes (status byte + body = 65536).
        for (size_t n : {size_t{4095}, size_t{4096}, size_t{4097}, size_t{65535}}) {
            const Response big{1, Op::GetGames, true, Reject::None, Bytes(n, 0xAB)};
            const auto bytes = EncodeResponse(big);
            check(bytes.has_value() && bytes->size() == kHeaderBytes + 1 + n, "large body encodes");
            if (!bytes) continue;
            const auto back = DecodeResponse(bytes->data(), bytes->size());
            check(back.reason == Reject::None && back.response == big, "large body round-trips");
        }
        check(!EncodeResponse(Response{1, Op::GetGames, true, Reject::None, Bytes(65536, 0)}).has_value(), "body of 65536 too big");
        check(!EncodeResponse(Response{1, Op::GetGames, true, Reject::None, Bytes(65537, 0)}).has_value(), "body of 65537 too big");
        {   // payload_len 65536 (status + 65535) decodes; 65537 is refused from the header alone
            Bytes edge{0};
            edge.insert(edge.end(), 65535, 7);
            check(DecodeResponse(Frame(kResponseMagic, 1, 6, 3, edge).data(), kHeaderBytes + 65536).reason == Reject::None, "payload_len 65536");
            edge.push_back(7);
            const Bytes over = Frame(kResponseMagic, 1, 6, 3, edge);
            check(DecodeResponse(over.data(), over.size()).reason == Reject::PayloadTooLarge, "payload_len 65537");
        }
        // The request limit did not move: 4096 decodes, 4097 is refused.
        check(Why(Req(static_cast<uint16_t>(Op::GetStatus), Bytes(4096, 0))) == Reject::TrailingBytes, "request payload 4096 passes the header");
        check(Why(Req(static_cast<uint16_t>(Op::GetStatus), Bytes(4097, 0))) == Reject::PayloadTooLarge, "request payload 4097");
        check(!EncodeResponse(Response{1, Op::GetGames, false, Reject::None, {}}).has_value(), "rejected without a reason");
        const Bytes st_ok{0};
        auto rsp = [&](uint32_t magic, uint16_t version, uint16_t op, const Bytes& p) { return Frame(magic, version, op, 3, p); };
        const uint16_t g = static_cast<uint16_t>(Op::GetGames);
        const uint16_t pm = static_cast<uint16_t>(Op::PurgeMemory);
        auto why = [](const Bytes& b) { return DecodeResponse(b.data(), b.size()).reason; };
        check(why(rsp(kRequestMagic, 1, g, st_ok)) == Reject::BadMagic, "request magic on a response");
        check(why(rsp(kResponseMagic, 3, g, st_ok)) == Reject::UnknownVersion, "response version");
        check(why(rsp(kResponseMagic, 1, 999, st_ok)) == Reject::UnknownOp, "response op");
        check(why(rsp(kResponseMagic, 1, g, Bytes{})) == Reject::Truncated, "response without status");
        check(why(rsp(kResponseMagic, 1, g, Bytes{5})) == Reject::BadEnum, "response status 5");
        check(why(rsp(kResponseMagic, 1, g, Bytes{1})) == Reject::Truncated, "rejected without reason byte");
        check(why(rsp(kResponseMagic, 1, g, Bytes{1, 0})) == Reject::BadEnum, "rejected with reason None");
        check(why(rsp(kResponseMagic, 1, g, Bytes{1, 99})) == Reject::BadEnum, "rejected with unknown reason");
        check(why(rsp(kResponseMagic, 1, g, Bytes{1, 1, 0})) == Reject::TrailingBytes, "rejected with a body");
        check(why(rsp(kResponseMagic, 1, pm, Bytes{0, 7})) == Reject::TrailingBytes, "ok body on a non-read");
        check(DecodeResponse(Frame(kResponseMagic, 1, g, 3, {}, 65537).data(), kHeaderBytes).reason == Reject::PayloadTooLarge,
              "response payload_len over the maximum");
        check(DecodeResponse(Frame(kResponseMagic, 1, g, 3, {}, 4097).data(), kHeaderBytes).reason == Reject::Truncated,
              "response payload_len 4097 is no longer too large");
    }

    // 6. 1000 buffers from a fixed seed: pure noise, noise behind a valid magic, and valid frames with 1-3 bytes changed.
    //    Whatever the decoder accepts must encode back to the very same bytes; nothing may crash or read past the end.
    {
        Rng rng{0x9E3779B9u};
        size_t accepted = 0;
        size_t accepted_responses = 0;
        for (int i = 0; i < 1000; ++i) {
            Bytes b;
            const int kind = i % 5;
            if (kind == 0) {
                b.resize(rng.Next() % 64);
                for (auto& x : b) x = static_cast<uint8_t>(rng.Next());
            } else if (kind == 1) {
                b.resize(kHeaderBytes + rng.Next() % 24);
                for (auto& x : b) x = static_cast<uint8_t>(rng.Next());
                if (b.size() >= 6) { b[0] = 'V'; b[1] = 'F'; b[2] = 'R'; b[3] = 'Q'; b[4] = 1; b[5] = 0; }
            } else if (kind == 3) {
                // Noise behind the response magic, so DecodeResponse reaches its status checks.
                b.resize(kHeaderBytes + rng.Next() % 8);
                for (auto& x : b) x = static_cast<uint8_t>(rng.Next());
                if (b.size() >= 6) { b[0] = 'V'; b[1] = 'F'; b[2] = 'R'; b[3] = 'S'; b[4] = 1; b[5] = 0; }
                if (b.size() >= kHeaderBytes) {
                    b[6] = static_cast<uint8_t>(kAllOps[rng.Next() % kAllOps.size()]);
                    b[7] = 0;
                    b[12] = static_cast<uint8_t>(b.size() - kHeaderBytes); b[13] = b[14] = b[15] = 0;
                }
            } else if (kind == 4) {
                // A valid response with 1-2 bytes changed.
                Response base{3, Op::GetGames, true, Reject::None, Bytes(rng.Next() % 6, 9)};
                if (rng.Next() % 2) base = Response{3, Op::PurgeMemory, false, Reject::Refused, {}};
                b = *EncodeResponse(base);
                for (uint32_t n = 1 + rng.Next() % 2; n > 0; --n) b[rng.Next() % b.size()] = static_cast<uint8_t>(rng.Next());
            } else {
                b = *EncodeRequest(all[rng.Next() % all.size()]);
                for (uint32_t n = 1 + rng.Next() % 3; n > 0; --n) b[rng.Next() % b.size()] = static_cast<uint8_t>(rng.Next());
            }
            const auto got = DecodeRequest(b.data(), b.size());
            if (got.reason == Reject::None) {
                ++accepted;
                const auto again = EncodeRequest(got.request);
                check(again.has_value() && *again == b, "accepted random buffer re-encodes identically");
            }
            const auto rs = DecodeResponse(b.data(), b.size());
            if (rs.reason == Reject::None) {
                ++accepted_responses;
                const auto again = EncodeResponse(rs.response);
                check(again.has_value() && *again == b, "accepted random response re-encodes identically");
            }
        }
        check(accepted_responses > 30, "fuzzed responses reach the status checks (accepted=" + std::to_string(accepted_responses) + ")");
        check(accepted > 20, "mutated frames reach the payload checks (accepted=" + std::to_string(accepted) + ")");
    }
    // A null buffer of size 0 is simply too short.
    check(DecodeRequest(nullptr, 0).reason == Reject::Truncated, "null buffer");

    RecordResult(failures.empty(), "Test 172: IPC protocol v1 (28 orders) round-trips, rejects with closed reasons and never reads outside the buffer",
                 failures);
}

} // namespace vftest
