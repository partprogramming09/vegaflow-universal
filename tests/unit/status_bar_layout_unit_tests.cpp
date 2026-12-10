// F3e unit tests: the status bar shares its width without overlaps or negative widths (pure, no Windows calls).
// Called by tests/test_main.cpp; see tests/test_support.hpp.

#include "ui/status_bar_layout.hpp"
#include "../test_support.hpp"

#include <string>
#include <vector>

namespace vftest {

namespace {

using vegaflow::ui::PlanStatusBar;
using vegaflow::ui::StatusBarLayout;
using vegaflow::ui::StatusSpan;

// Visible spans only, none crossing another, none with a negative width or past the bar.
bool Sane(const StatusBarLayout& l, int width) {
    std::vector<StatusSpan> v;
    for (const StatusSpan* s : {&l.text, &l.daemon, &l.apu, &l.brand}) {
        if (s->right < s->left || s->left < 0) return false;
        if (s->visible) v.push_back(*s);
    }
    for (size_t i = 0; i < v.size(); ++i) {
        if (v[i].right > width) return false;
        for (size_t j = 0; j < v.size(); ++j) {
            if (i != j && v[i].left < v[j].right && v[j].left < v[i].right) return false;
        }
    }
    return true;
}

} // namespace

void Test219() {
    { // roomy window: everything shows at its design width
        const StatusBarLayout l = PlanStatusBar(1136, true);
        RecordResult(l.text.visible && l.daemon.visible && l.apu.visible && l.brand.visible && Sane(l, 1136) && l.apu.right - l.apu.left == 165,
                     "Test 219.1: wide bar shows text, both buttons and the brand without overlaps", std::to_string(l.text.right));
    }
    { // the 960 px minimum window with the daemon button: text and both buttons stay
        const StatusBarLayout l = PlanStatusBar(960, true);
        RecordResult(l.text.visible && l.daemon.visible && l.apu.visible && Sane(l, 960),
                     "Test 219.2: minimum window keeps text and buttons", std::to_string(l.text.right - l.text.left));
    }
    { // every width from 1400 down to 0, with and without the daemon button: never crossing, never negative
        bool ok = true;
        int bad = -1;
        for (int w = 1400; w >= 0; --w) {
            for (bool d : {false, true}) {
                if (!Sane(PlanStatusBar(w, d), w)) { ok = false; bad = w; }
            }
        }
        RecordResult(ok, "Test 219.3: no width from 0 to 1400 makes the items cross or go negative", std::to_string(bad));
    }
    { // narrow: the brand drops out before any button, the daemon button before the APU one
        const StatusBarLayout mid = PlanStatusBar(700, true);
        const StatusBarLayout narrow = PlanStatusBar(400, true);
        RecordResult(!mid.brand.visible && !narrow.brand.visible && !narrow.daemon.visible && narrow.apu.visible,
                     "Test 219.4: narrow bar hides the brand, then the daemon button, and keeps the APU button", "");
    }
    { // without a daemon button its span stays hidden
        const StatusBarLayout l = PlanStatusBar(1136, false);
        RecordResult(!l.daemon.visible && l.apu.visible, "Test 219.5: no daemon button, no daemon span", "");
    }
}

} // namespace vftest
