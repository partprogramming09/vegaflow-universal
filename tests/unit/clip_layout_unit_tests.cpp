// V1 unit tests: the visible part of a screen control, in its own coordinates (pure, no Windows calls).
// Called by tests/test_main.cpp; see tests/test_support.hpp.

#include "ui/clip_layout.hpp"
#include "../test_support.hpp"

#include <string>

namespace vftest {

namespace {

std::string Str(const RECT& r) {
    return std::to_string(r.left) + "," + std::to_string(r.top) + "," + std::to_string(r.right) + "," + std::to_string(r.bottom);
}

} // namespace

void Test220() {
    using vegaflow::ui::VisiblePartOf;
    const RECT content{290, 16, 1120, 692}; // a real Settings content area measured on the laptop
    struct Case {
        RECT control;
        RECT want;
        const char* name;
    };
    const Case cases[] = {
        {{956, 300, 1088, 336}, {0, 0, 132, 36}, "fully inside keeps the whole control"},
        {{956, 668, 1088, 704}, {0, 0, 132, 24}, "straddling the status bar edge keeps only the top 24 px"},
        {{956, 736, 1088, 772}, {0, 0, 0, 0}, "below the content area shows nothing"},
        {{818, -12, 1088, 24}, {0, 28, 270, 36}, "straddling the top edge keeps only the bottom 8 px"},
        {{956, 692, 1088, 728}, {0, 0, 0, 0}, "touching the edge from below shows nothing"},
        {{200, 300, 332, 336}, {90, 0, 132, 36}, "under the sidebar keeps only the part right of it"},
    };
    for (const Case& c : cases) {
        const RECT got = VisiblePartOf(c.control, content);
        RecordResult(Str(got) == Str(c.want), std::string("Test 220: ") + c.name, Str(got));
    }
}

} // namespace vftest
