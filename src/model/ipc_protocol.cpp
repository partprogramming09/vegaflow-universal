#include "model/ipc_protocol.hpp"

namespace vegaflow::ipc {

namespace {

// Which payload shape an order carries.
enum class Shape { None, History, Setting, Journal, ConfigNumber, ConfigToggle, CategoryAction, Exception, GameResolution, ManualGame, App, JournalChoice, Flag };

Shape ShapeOf(Op op) {
    switch (op) {
        case Op::GetHistory: return Shape::History;
        case Op::SetSetting: return Shape::Setting;
        case Op::UndoOne: return Shape::Journal;
        case Op::SetConfigNumber: return Shape::ConfigNumber;
        case Op::SetConfigToggle: return Shape::ConfigToggle;
        case Op::SetCategoryAction: return Shape::CategoryAction;
        case Op::EditException: return Shape::Exception;
        case Op::EditManualGame: return Shape::ManualGame;
        case Op::SetGameInternalResolution: return Shape::GameResolution;
        case Op::ApplyEnginePreset:
        case Op::RestoreGame:
        case Op::ExcludeGame:
        case Op::IncludeGame:
        case Op::RemoveDxvk: return Shape::App;
        case Op::ResolvePendingJournal: return Shape::JournalChoice;
        case Op::AnswerRestorePointOffer:
        case Op::ShutdownDaemon: return Shape::Flag;
        default: return Shape::None;
    }
}

// Reads little-endian values inside [data, data+size). Past the end it returns 0 and sets failed: never reads outside.
class Reader {
public:
    Reader(const uint8_t* data, size_t size) : data_(data), size_(size) {}
    uint8_t U8() { return static_cast<uint8_t>(Take(1)); }
    uint16_t U16() { return static_cast<uint16_t>(Take(2)); }
    uint32_t U32() { return static_cast<uint32_t>(Take(4)); }
    uint64_t U64() { return Take(8); }
    bool Failed() const { return failed_; }
    size_t Left() const { return size_ - pos_; }
    const uint8_t* Here() const { return data_ + pos_; }
    void Skip(size_t n) { pos_ += n; }

private:
    uint64_t Take(size_t n) {
        if (failed_ || size_ - pos_ < n) {
            failed_ = true;
            return 0;
        }
        uint64_t v = 0;
        for (size_t i = 0; i < n; ++i) v |= static_cast<uint64_t>(data_[pos_ + i]) << (8 * i);
        pos_ += n;
        return v;
    }
    const uint8_t* data_;
    size_t size_;
    size_t pos_ = 0;
    bool failed_ = false;
};

void Put(std::vector<uint8_t>& out, uint64_t v, size_t n) {
    for (size_t i = 0; i < n; ++i) out.push_back(static_cast<uint8_t>(v >> (8 * i)));
}

bool NameChar(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == ' ' || c == '-';
}

bool AlnumChar(unsigned char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }

// <stem>.exe (any case): the stem starts with a letter or digit, does not end in '.' or ' ' and has no "..".
bool StemAndExeOk(const std::string& s) {
    if (s.size() <= 4) return false; // a stem is required
    const std::string tail = s.substr(s.size() - 4);
    if (!(tail[0] == '.' && (tail[1] | 0x20) == 'e' && (tail[2] | 0x20) == 'x' && (tail[3] | 0x20) == 'e')) return false;
    const std::string stem = s.substr(0, s.size() - 4);
    if (!AlnumChar(static_cast<unsigned char>(stem.front()))) return false;
    if (stem.back() == '.' || stem.back() == ' ') return false;
    return stem.find("..") == std::string::npos;
}

// Field checks, shared by the decoder and the check the encoder runs on its own output.
bool ReadBool(Reader& r, bool* out, Reject* why) {
    const uint8_t v = r.U8();
    if (r.Failed()) { *why = Reject::Truncated; return false; }
    if (v > 1) { *why = Reject::BadEnum; return false; }
    *out = v == 1;
    return true;
}

template <typename E>
bool ReadEnum(Reader& r, uint8_t count, E* out, Reject* why) {
    const uint8_t v = r.U8();
    if (r.Failed()) { *why = Reject::Truncated; return false; }
    if (v >= count) { *why = Reject::BadEnum; return false; }
    *out = static_cast<E>(v);
    return true;
}

bool ReadName(Reader& r, std::string* out, Reject* why) {
    const uint8_t len = r.U8();
    if (r.Failed()) { *why = Reject::Truncated; return false; }
    if (len > kMaxNameBytes) { *why = Reject::TooLong; return false; }
    if (len == 0) { *why = Reject::BadName; return false; }
    if (r.Left() < len) { *why = Reject::Truncated; return false; }
    std::string s(reinterpret_cast<const char*>(r.Here()), len);
    r.Skip(len);
    for (char c : s) {
        if (!NameChar(static_cast<unsigned char>(c))) { *why = Reject::BadName; return false; }
    }
    if (!StemAndExeOk(s)) { *why = Reject::BadName; return false; }
    *out = std::move(s);
    return true;
}

// Parses the payload of `op` from exactly `size` bytes.
Reject ParsePayload(Op op, const uint8_t* data, size_t size, Payload* out) {
    Reader r(data, size);
    Reject why = Reject::None;
    switch (ShapeOf(op)) {
        case Shape::None: *out = Empty{}; break;
        case Shape::History: {
            HistoryArgs a;
            a.since_revision = r.U64();
            if (r.Failed()) return Reject::Truncated;
            *out = a;
            break;
        }
        case Shape::Setting: {
            SettingArgs a;
            if (!ReadEnum(r, kSettingIdCount, &a.id, &why) || !ReadBool(r, &a.value, &why)) return why;
            *out = a;
            break;
        }
        case Shape::Journal: {
            JournalArgs a;
            a.journal_id = r.U64();
            if (r.Failed()) return Reject::Truncated;
            if (a.journal_id == 0) return Reject::OutOfRange;
            *out = a;
            break;
        }
        case Shape::ConfigNumber: {
            ConfigNumberArgs a;
            if (!ReadEnum(r, kConfigNumberIdCount, &a.id, &why)) return why;
            a.value = r.U32();
            if (r.Failed()) return Reject::Truncated;
            if (!NumberAllowed(a.id, a.value)) return Reject::OutOfRange;
            *out = a;
            break;
        }
        case Shape::ConfigToggle: {
            ConfigToggleArgs a;
            if (!ReadEnum(r, kConfigToggleIdCount, &a.id, &why) || !ReadBool(r, &a.value, &why)) return why;
            *out = a;
            break;
        }
        case Shape::CategoryAction: {
            CategoryActionArgs a;
            if (!ReadEnum(r, kCategoryCount, &a.category, &why) || !ReadEnum(r, kActionCount, &a.action, &why)) return why;
            *out = a;
            break;
        }
        case Shape::Exception: {
            ExceptionArgs a;
            if (!ReadEnum(r, kActionCount, &a.action, &why) || !ReadBool(r, &a.remove, &why) || !ReadName(r, &a.exe_name, &why)) return why;
            *out = std::move(a);
            break;
        }
        case Shape::GameResolution: {
            GameResolutionArgs a;
            a.percent = r.U8();
            if (r.Failed()) return Reject::Truncated;
            if (!NumberAllowed(ConfigNumberId::InternalResolution, a.percent)) return Reject::OutOfRange;
            if (!ReadBool(r, &a.remove, &why) || !ReadName(r, &a.exe_name, &why)) return why;
            *out = std::move(a);
            break;
        }
        case Shape::ManualGame: {
            ManualGameArgs a;
            if (!ReadBool(r, &a.remove, &why) || !ReadName(r, &a.exe_name, &why)) return why;
            *out = std::move(a);
            break;
        }
        case Shape::App: {
            AppArgs a;
            a.app_id = r.U32();
            if (r.Failed()) return Reject::Truncated;
            if (a.app_id == 0) return Reject::OutOfRange;
            *out = a;
            break;
        }
        case Shape::JournalChoice: {
            JournalChoiceArgs a;
            if (!ReadEnum(r, kJournalChoiceCount, &a.choice, &why)) return why;
            *out = a;
            break;
        }
        case Shape::Flag: {
            FlagArgs a;
            if (!ReadBool(r, &a.value, &why)) return why;
            *out = a;
            break;
        }
    }
    return r.Left() == 0 ? Reject::None : Reject::TrailingBytes;
}

struct Header {
    uint16_t op = 0;
    uint32_t request_id = 0;
    uint32_t payload_len = 0;
};

// Checks the fixed header and that the buffer holds exactly header + payload_len bytes.
Reject ParseHeader(const uint8_t* data, size_t size, uint32_t magic, size_t max_payload, Header* h) {
    if (data == nullptr || size < kHeaderBytes) return Reject::Truncated;
    Reader r(data, size);
    if (r.U32() != magic) return Reject::BadMagic;
    if (r.U16() != kProtocolVersion) return Reject::UnknownVersion;
    h->op = r.U16();
    if (!IsKnownOp(h->op)) return Reject::UnknownOp;
    h->request_id = r.U32();
    h->payload_len = r.U32();
    if (h->payload_len > max_payload) return Reject::PayloadTooLarge;
    if (size - kHeaderBytes < h->payload_len) return Reject::Truncated;
    if (size - kHeaderBytes > h->payload_len) return Reject::TrailingBytes;
    return Reject::None;
}

void PutHeader(std::vector<uint8_t>& out, uint32_t magic, Op op, uint32_t id, size_t payload_len) {
    Put(out, magic, 4);
    Put(out, kProtocolVersion, 2);
    Put(out, static_cast<uint16_t>(op), 2);
    Put(out, id, 4);
    Put(out, payload_len, 4);
}

bool PutName(std::vector<uint8_t>& out, const std::string& name) {
    if (name.size() > 255) return false; // the length byte; the decoder then names the real problem
    out.push_back(static_cast<uint8_t>(name.size()));
    out.insert(out.end(), name.begin(), name.end());
    return true;
}

template <typename T>
const T* As(const Payload& p) { return std::get_if<T>(&p); }

bool PutPayload(std::vector<uint8_t>& out, Op op, const Payload& p) {
    auto id = [](auto e) { return static_cast<uint8_t>(e); };
    switch (ShapeOf(op)) {
        case Shape::None: return As<Empty>(p) != nullptr;
        case Shape::History: if (auto* a = As<HistoryArgs>(p)) { Put(out, a->since_revision, 8); return true; } return false;
        case Shape::Setting: if (auto* a = As<SettingArgs>(p)) { out.push_back(id(a->id)); out.push_back(a->value); return true; } return false;
        case Shape::Journal: if (auto* a = As<JournalArgs>(p)) { Put(out, a->journal_id, 8); return true; } return false;
        case Shape::ConfigNumber:
            if (auto* a = As<ConfigNumberArgs>(p)) { out.push_back(id(a->id)); Put(out, a->value, 4); return true; }
            return false;
        case Shape::ConfigToggle:
            if (auto* a = As<ConfigToggleArgs>(p)) { out.push_back(id(a->id)); out.push_back(a->value); return true; }
            return false;
        case Shape::CategoryAction:
            if (auto* a = As<CategoryActionArgs>(p)) { out.push_back(id(a->category)); out.push_back(id(a->action)); return true; }
            return false;
        case Shape::Exception:
            if (auto* a = As<ExceptionArgs>(p)) { out.push_back(id(a->action)); out.push_back(a->remove); return PutName(out, a->exe_name); }
            return false;
        case Shape::GameResolution:
            if (auto* a = As<GameResolutionArgs>(p)) { out.push_back(a->percent); out.push_back(a->remove); return PutName(out, a->exe_name); }
            return false;
        case Shape::ManualGame:
            if (auto* a = As<ManualGameArgs>(p)) { out.push_back(a->remove); return PutName(out, a->exe_name); }
            return false;
        case Shape::App: if (auto* a = As<AppArgs>(p)) { Put(out, a->app_id, 4); return true; } return false;
        case Shape::JournalChoice: if (auto* a = As<JournalChoiceArgs>(p)) { out.push_back(id(a->choice)); return true; } return false;
        case Shape::Flag: if (auto* a = As<FlagArgs>(p)) { out.push_back(a->value); return true; } return false;
    }
    return false;
}

} // namespace

bool IsKnownOp(uint16_t value) {
    for (Op op : kAllOps) {
        if (static_cast<uint16_t>(op) == value) return true;
    }
    return false;
}

bool IsRead(Op op) { return op >= Op::GetStatus && op <= Op::GetGames; }

DecodeRequestResult DecodeRequest(const uint8_t* data, size_t size) {
    DecodeRequestResult result;
    Header h;
    result.reason = ParseHeader(data, size, kRequestMagic, kMaxPayloadBytes, &h);
    if (result.reason != Reject::None) return result;
    const Op op = static_cast<Op>(h.op);
    result.reason = ParsePayload(op, data + kHeaderBytes, h.payload_len, &result.request.payload);
    if (result.reason != Reject::None) {
        result.request = Request{};
        return result;
    }
    result.request.request_id = h.request_id;
    result.request.op = op;
    return result;
}

DecodeResponseResult DecodeResponse(const uint8_t* data, size_t size) {
    DecodeResponseResult result;
    Header h;
    result.reason = ParseHeader(data, size, kResponseMagic, kMaxResponsePayloadBytes, &h);
    if (result.reason != Reject::None) return result;
    const Op op = static_cast<Op>(h.op);
    Reader r(data + kHeaderBytes, h.payload_len);
    const uint8_t status = r.U8();
    Response rsp;
    rsp.request_id = h.request_id;
    rsp.op = op;
    if (r.Failed()) {
        result.reason = Reject::Truncated;
    } else if (status == 0) {
        rsp.ok = true;
        if (r.Left() > 0 && !IsRead(op)) {
            result.reason = Reject::TrailingBytes;
        } else {
            rsp.body.assign(r.Here(), r.Here() + r.Left());
        }
    } else if (status == 1) {
        rsp.ok = false;
        const uint8_t why = r.U8();
        if (r.Failed()) {
            result.reason = Reject::Truncated;
        } else if (why == 0 || why > static_cast<uint8_t>(Reject::LimitReached)) {
            result.reason = Reject::BadEnum;
        } else if (r.Left() > 0) {
            result.reason = Reject::TrailingBytes;
        } else {
            rsp.reason = static_cast<Reject>(why);
        }
    } else {
        result.reason = Reject::BadEnum;
    }
    if (result.reason == Reject::None) result.response = std::move(rsp);
    return result;
}

std::optional<std::vector<uint8_t>> EncodeRequest(const Request& request) {
    if (!IsKnownOp(static_cast<uint16_t>(request.op))) return std::nullopt;
    std::vector<uint8_t> payload;
    if (!PutPayload(payload, request.op, request.payload)) return std::nullopt;
    std::vector<uint8_t> out;
    PutHeader(out, kRequestMagic, request.op, request.request_id, payload.size());
    out.insert(out.end(), payload.begin(), payload.end());
    // Only what the decoder accepts, and reads back equal, leaves here.
    const DecodeRequestResult check = DecodeRequest(out.data(), out.size());
    if (check.reason != Reject::None || !(check.request == request)) return std::nullopt;
    return out;
}

std::optional<std::vector<uint8_t>> EncodeResponse(const Response& response) {
    if (!IsKnownOp(static_cast<uint16_t>(response.op))) return std::nullopt;
    // Every rule the decoder applies is checked here, so the frame is written once, straight into its final buffer
    // (a response can be 64 KiB: no second copy and no decoding pass over it).
    size_t payload_len = 0;
    if (response.ok) {
        if (response.reason != Reject::None) return std::nullopt;
        if (!response.body.empty() && !IsRead(response.op)) return std::nullopt;
        if (response.body.size() > kMaxResponsePayloadBytes - 1) return std::nullopt;
        payload_len = 1 + response.body.size();
    } else {
        if (!response.body.empty()) return std::nullopt;
        const uint8_t why = static_cast<uint8_t>(response.reason);
        if (why == 0 || why > static_cast<uint8_t>(Reject::LimitReached)) return std::nullopt;
        payload_len = 2;
    }
    std::vector<uint8_t> out;
    out.reserve(kHeaderBytes + payload_len);
    PutHeader(out, kResponseMagic, response.op, response.request_id, payload_len);
    if (response.ok) {
        out.push_back(0);
        out.insert(out.end(), response.body.begin(), response.body.end());
    } else {
        out.push_back(1);
        out.push_back(static_cast<uint8_t>(response.reason));
    }
    return out;
}

} // namespace vegaflow::ipc
