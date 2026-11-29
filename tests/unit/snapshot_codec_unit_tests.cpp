// Unit tests (F6.3a-2): the byte layer of the snapshots. Scalars round-trip, strings are bounded and valid UTF-8, lists
// cannot make the reader allocate on a forged count, and no input (truncated, random, forged) reads outside the buffer.

#include <cstdint>
#include <string>
#include <vector>

#include "model/snapshot_codec.hpp"
#include "../test_support.hpp"

namespace vftest {

namespace {
namespace sn = vegaflow::snapshot;
using sn::ReadError;

uint32_t Lcg(uint32_t& s) { s = s * 1664525u + 1013904223u; return s >> 8; }
} // namespace

void Test175() {
    std::string failures;
    auto check = [&](bool ok, const std::string& what) { if (!ok) failures += what + "; "; };

    // Scalars round-trip and are little-endian.
    {
        sn::Writer w;
        w.U8(sn::kSnapshotVersion);
        w.U16(0xBEEF); w.U32(0xDEADBEEF); w.U64(0x0123456789ABCDEFull); w.Bool(true); w.Bool(false);
        w.Str("Ñandú — 日本語"); w.Str("");
        check(!w.failed(), "writer ok");
        const auto bytes = w.Take();
        check(bytes[1] == 0xEF && bytes[2] == 0xBE, "u16 little-endian");
        check(bytes[3] == 0xEF && bytes[6] == 0xDE, "u32 little-endian");
        sn::Reader r(bytes);
        r.Version();
        check(r.U16() == 0xBEEF && r.U32() == 0xDEADBEEFu && r.U64() == 0x0123456789ABCDEFull, "ints round-trip");
        check(r.Bool() == true && r.Bool() == false, "bools round-trip");
        check(r.Str() == "Ñandú — 日本語" && r.Str().empty(), "strings round-trip");
        r.Finish();
        check(r.ok(), "clean read");
    }
    // Strings at the 512-byte edge: 512 passes, 513 is refused by the writer and by the reader.
    {
        const std::string edge(512, 'a');
        sn::Writer w; w.Str(edge);
        check(!w.failed(), "512 bytes accepted");
        auto b = w.Take();
        sn::Reader r(b);
        check(r.Str() == edge && r.ok(), "512 bytes read back");
        sn::Writer w2; w2.Str(std::string(513, 'a'));
        check(w2.failed(), "513 bytes refused by writer");
        std::vector<uint8_t> forged = {0x01, 0x02}; // length 513
        forged.insert(forged.end(), 513, 'a');
        sn::Reader r2(forged);
        r2.Str();
        check(r2.error() == ReadError::TooLong, "513 bytes refused by reader");
        // 2-byte letters ending exactly at 512
        std::string acc;
        for (int i = 0; i < 256; ++i) acc += "é";
        sn::Writer w3; w3.Str(acc);
        check(!w3.failed(), "256 accented letters = 512 bytes accepted");
    }
    // NUL and invalid UTF-8 are refused both ways.
    {
        const std::string bad[] = {std::string("a\0b", 3), "\xC0\xAF", "\xE0\x80\x80", "\xED\xA0\x80", "\xF4\x90\x80\x80", "\xC3", "\x80", "\xFF"};
        for (const auto& s : bad) {
            sn::Writer w; w.Str(s);
            check(w.failed(), "writer refuses invalid string");
            std::vector<uint8_t> raw = {static_cast<uint8_t>(s.size()), 0};
            raw.insert(raw.end(), s.begin(), s.end());
            sn::Reader r(raw);
            r.Str();
            check(r.error() == ReadError::TooLong, "reader refuses invalid string");
        }
    }
    // Bool, version, trailing bytes, truncation.
    {
        const std::vector<uint8_t> two = {2};
        sn::Reader rb(two);
        rb.Bool();
        check(rb.error() == ReadError::BadBool, "bool byte 2");
        const std::vector<uint8_t> v2 = {2};
        sn::Reader rv(v2);
        rv.Version();
        check(rv.error() == ReadError::UnknownVersion, "unknown version");
        const std::vector<uint8_t> extra = {1, 9};
        sn::Reader rt(extra);
        rt.Version(); rt.Finish();
        check(rt.error() == ReadError::TrailingBytes, "trailing bytes");
        const std::vector<uint8_t> shortv = {1, 2, 3};
        sn::Reader rs(shortv);
        rs.U32();
        check(rs.error() == ReadError::Truncated, "truncated u32");
        check(rs.U64() == 0 && rs.error() == ReadError::Truncated, "after an error reads give zero and keep the first reason");
        sn::Reader rn(nullptr, 0);
        rn.U8();
        check(rn.error() == ReadError::Truncated, "null buffer");
    }
    // Lists: a huge count with few bytes is refused before any allocation; a count above the max is TooMany.
    {
        const std::vector<uint8_t> forged = {0xFF, 0xFF, 0xFF, 0x7F, 0, 0, 0, 0};
        sn::Reader r(forged);
        check(r.Count(0xFFFFFFFFu, 4) == 0 && r.error() == ReadError::TooMany, "forged count vs remaining bytes");
        sn::Writer w; w.Count(5, 4);
        check(w.failed(), "writer refuses count over max");
        const std::vector<uint8_t> ok3 = {3, 0, 0, 0, 1, 2, 3};
        sn::Reader r2(ok3);
        check(r2.Count(10, 1) == 3 && r2.ok(), "count that fits");
        sn::Reader r3(ok3);
        check(r3.Count(2, 1) == 0 && r3.error() == ReadError::TooMany, "count over max");
    }
    // Every truncated prefix and 1000 seeded random buffers: never throws, never crashes, ends with a closed reason or clean.
    {
        sn::Writer w;
        w.U8(1); w.U64(7); w.Str("héllo"); w.Bool(true); w.Count(2, 8); w.U32(1); w.U32(2);
        const auto full = w.Take();
        for (size_t n = 0; n < full.size(); ++n) {
            sn::Reader r(full.data(), n);
            r.Version(); r.U64(); r.Str(); r.Bool();
            const uint32_t c = r.Count(8, 4);
            for (uint32_t i = 0; i < c; ++i) r.U32();
            r.Finish();
            check(!r.ok(), "prefix " + std::to_string(n) + " is refused");
        }
        uint32_t seed = 12345;
        for (int i = 0; i < 1000; ++i) {
            std::vector<uint8_t> b(Lcg(seed) % 64);
            for (auto& x : b) x = static_cast<uint8_t>(Lcg(seed));
            sn::Reader r(b);
            r.Version(); r.U64(); r.Str(); r.Bool();
            const uint32_t c = r.Count(8, 4);
            for (uint32_t k = 0; k < c; ++k) r.U32();
            r.Finish();
            check(r.ok() || r.error() != ReadError::None, "random buffer ends in a closed state");
        }
    }
    RecordResult(failures.empty(), "Test 175: snapshot codec bounds strings and lists and never reads outside the buffer", failures);
}

} // namespace vftest
