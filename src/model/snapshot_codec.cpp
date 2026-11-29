#include "model/snapshot_codec.hpp"

#include <utility>

namespace vegaflow::snapshot {

bool IsWireString(const std::string& s) {
    if (s.size() > kMaxStringBytes) return false;
    size_t i = 0;
    while (i < s.size()) {
        const uint8_t c = static_cast<uint8_t>(s[i]);
        size_t extra = 0;
        uint32_t cp = 0;
        if (c == 0) return false;
        if (c < 0x80) { ++i; continue; }
        if (c >= 0xC2 && c <= 0xDF) { extra = 1; cp = c & 0x1F; }
        else if (c >= 0xE0 && c <= 0xEF) { extra = 2; cp = c & 0x0F; }
        else if (c >= 0xF0 && c <= 0xF4) { extra = 3; cp = c & 0x07; }
        else return false;
        if (i + extra >= s.size()) return false;
        for (size_t k = 1; k <= extra; ++k) {
            const uint8_t cc = static_cast<uint8_t>(s[i + k]);
            if ((cc & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (extra == 2 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) return false;
        if (extra == 3 && (cp < 0x10000 || cp > 0x10FFFF)) return false;
        i += extra + 1;
    }
    return true;
}

std::string Clip(const std::string& s) {
    std::string out;
    size_t i = 0;
    while (i < s.size() && out.size() < kMaxStringBytes) {
        // Try the longest well-formed character starting here (1 to 4 bytes); a byte that starts none is dropped.
        size_t len = 0;
        for (size_t n = 1; n <= 4 && i + n <= s.size(); ++n) {
            if (IsWireString(s.substr(i, n))) { len = n; break; }
        }
        if (len == 0) { ++i; continue; }
        if (out.size() + len > kMaxStringBytes) break;
        out.append(s, i, len);
        i += len;
    }
    return out;
}

void Writer::U8(uint8_t v) { bytes_.push_back(v); }
void Writer::U16(uint16_t v) { for (int i = 0; i < 2; ++i) bytes_.push_back(static_cast<uint8_t>(v >> (8 * i))); }
void Writer::U32(uint32_t v) { for (int i = 0; i < 4; ++i) bytes_.push_back(static_cast<uint8_t>(v >> (8 * i))); }
void Writer::U64(uint64_t v) { for (int i = 0; i < 8; ++i) bytes_.push_back(static_cast<uint8_t>(v >> (8 * i))); }

void Writer::Str(const std::string& s) {
    if (!IsWireString(s)) { failed_ = true; return; }
    U16(static_cast<uint16_t>(s.size()));
    bytes_.insert(bytes_.end(), s.begin(), s.end());
}

void Writer::Count(size_t count, size_t max) {
    if (count > max || count > 0xFFFFFFFFu) { failed_ = true; return; }
    U32(static_cast<uint32_t>(count));
}

bool Reader::Need(size_t n) {
    if (error_ != ReadError::None) return false;
    if (n > size_ - pos_) { error_ = ReadError::Truncated; return false; }
    return true;
}

uint8_t Reader::U8() { return Need(1) ? data_[pos_++] : 0; }

uint16_t Reader::U16() {
    if (!Need(2)) return 0;
    const uint16_t v = static_cast<uint16_t>(data_[pos_] | (data_[pos_ + 1] << 8));
    pos_ += 2;
    return v;
}

uint32_t Reader::U32() {
    if (!Need(4)) return 0;
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) v |= static_cast<uint32_t>(data_[pos_ + i]) << (8 * i);
    pos_ += 4;
    return v;
}

uint64_t Reader::U64() {
    if (!Need(8)) return 0;
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v |= static_cast<uint64_t>(data_[pos_ + i]) << (8 * i);
    pos_ += 8;
    return v;
}

bool Reader::Bool() {
    const uint8_t b = U8();
    if (error_ != ReadError::None) return false;
    if (b > 1) { error_ = ReadError::BadBool; return false; }
    return b == 1;
}

std::string Reader::Str() {
    const uint16_t len = U16();
    if (error_ != ReadError::None) return {};
    if (len > kMaxStringBytes) { error_ = ReadError::TooLong; return {}; }
    if (!Need(len)) return {};
    std::string s(reinterpret_cast<const char*>(data_ + pos_), len);
    pos_ += len;
    if (!IsWireString(s)) { error_ = ReadError::TooLong; return {}; }
    return s;
}

uint32_t Reader::Count(uint32_t max, size_t min_element_bytes) {
    const uint32_t n = U32();
    if (error_ != ReadError::None) return 0;
    if (n > max || (min_element_bytes > 0 && static_cast<uint64_t>(n) * min_element_bytes > remaining())) {
        error_ = ReadError::TooMany;
        return 0;
    }
    return n;
}

void Reader::Version() {
    const uint8_t v = U8();
    if (error_ == ReadError::None && v != kSnapshotVersion) error_ = ReadError::UnknownVersion;
}

void Reader::Finish() {
    if (error_ == ReadError::None && pos_ != size_) error_ = ReadError::TrailingBytes;
}

} // namespace vegaflow::snapshot
