#pragma once
// F6.3a-2: the byte layer of the six snapshots (bodies of the read responses). Little-endian scalars, bool as one byte
// (0 or 1), strings as u16 length + UTF-8 bytes (at most kMaxStringBytes, no NUL, valid UTF-8), lists as u32 count with a
// maximum chosen by each list. The first byte of every body is the snapshot version. No Windows, no project includes.
//
// The reader never reads outside its buffer and never throws: the first fault is kept as ONE closed reason and every
// later read returns a zero value, so a decoder can read straight through and check `reason()` once at the end.
// Lists: the count is checked against the bytes that are left (every element takes at least `min_element_bytes`)
// BEFORE anything is allocated, so a forged count with a few bytes cannot make the reader reserve memory.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace vegaflow::snapshot {

inline constexpr uint8_t kSnapshotVersion = 1;
inline constexpr size_t kMaxStringBytes = 512;

enum class ReadError : uint8_t {
    None = 0,
    Truncated,      // the buffer ends before the value does
    TooLong,        // a string longer than kMaxStringBytes, or with a NUL or invalid UTF-8
    TooMany,        // a list count above its maximum, or above what the remaining bytes could hold
    BadBool,        // a bool byte that is not 0 or 1
    TrailingBytes,  // the body is fully read and bytes are left
    UnknownVersion, // first byte is not kSnapshotVersion
    BadValue,       // an enum value or id that does not exist
};

class Writer {
public:
    void U8(uint8_t v);
    void U16(uint16_t v);
    void U32(uint32_t v);
    void U64(uint64_t v);
    void Bool(bool v) { U8(v ? 1 : 0); }
    // false (and nothing written) if the text is not a valid string for the wire; the writer is then `failed()`.
    void Str(const std::string& s);
    // A list header; false (and failed()) if count > max.
    void Count(size_t count, size_t max);
    bool failed() const { return failed_; }
    size_t size() const { return bytes_.size(); }
    std::vector<uint8_t> Take() { return std::move(bytes_); }

private:
    std::vector<uint8_t> bytes_;
    bool failed_ = false;
};

class Reader {
public:
    Reader(const uint8_t* data, size_t size) : data_(data), size_(size) {}
    explicit Reader(const std::vector<uint8_t>& v) : data_(v.data()), size_(v.size()) {}

    uint8_t U8();
    uint16_t U16();
    uint32_t U32();
    uint64_t U64();
    bool Bool();
    std::string Str();
    // Reads a list count: error TooMany if above `max` or if count * min_element_bytes does not fit in what is left.
    // Returns 0 after any error.
    uint32_t Count(uint32_t max, size_t min_element_bytes);
    // First byte of a body: must be kSnapshotVersion.
    void Version();
    // Call at the end: TrailingBytes if bytes are left (when no earlier error).
    void Finish();
    void Fail(ReadError why) { if (error_ == ReadError::None) error_ = why; }

    ReadError error() const { return error_; }
    bool ok() const { return error_ == ReadError::None; }
    size_t remaining() const { return size_ - pos_; }

private:
    bool Need(size_t n);
    const uint8_t* data_;
    size_t size_;
    size_t pos_ = 0;
    ReadError error_ = ReadError::None;
};

// True if `s` is at most kMaxStringBytes, has no NUL and is well-formed UTF-8 (no overlongs, surrogates or > U+10FFFF).
bool IsWireString(const std::string& s);

// Makes any text fit the wire: drops NUL bytes and invalid UTF-8, then cuts to kMaxStringBytes at a character boundary.
std::string Clip(const std::string& s);

} // namespace vegaflow::snapshot
