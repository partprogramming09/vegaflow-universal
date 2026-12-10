#include "ui/status_bar_layout.hpp"

#include <algorithm>

namespace vegaflow::ui {

namespace {

constexpr int kLeft = 32;
constexpr int kRightPad = 10;
constexpr int kGap = 12;
constexpr int kBrandWidth = 270;
constexpr int kApuWidth = 165;
constexpr int kDaemonWidth = 155;
constexpr int kMinText = 140;
constexpr int kMinButton = 100;
constexpr int kMinVisibleText = 40;

} // namespace

StatusBarLayout PlanStatusBar(int width, bool daemon_button) {
    StatusBarLayout out;
    int right = std::max(width - kRightPad, 0);
    const int avail = std::max(right - kLeft, 0);

    int buttons = daemon_button ? 2 : 1;
    bool brand = false;
    int button_width = 0;
    for (;; --buttons) {
        const int fixed_buttons = buttons * kGap;
        // Full size first, with the brand; then without it; then the buttons give up width down to their minimum.
        const int full = (buttons == 2 ? kApuWidth + kDaemonWidth : (buttons == 1 ? kApuWidth : 0));
        if (buttons > 0 && avail >= kBrandWidth + kGap + full + fixed_buttons + kMinText) { brand = true; button_width = 0; break; }
        if (avail >= full + fixed_buttons + kMinText) { brand = false; button_width = 0; break; }
        if (buttons > 0) {
            const int each = (avail - fixed_buttons - kMinText) / buttons;
            if (each >= kMinButton) { brand = false; button_width = each; break; }
        }
        if (buttons <= 0) break;
    }
    if (buttons < 0) buttons = 0;

    if (brand) {
        out.brand = {right - kBrandWidth, right, true};
        right -= kBrandWidth + kGap;
    }
    // With one button left it is the APU one; the daemon button is the first to go.
    if (buttons >= 1) {
        const int w = button_width ? button_width : kApuWidth;
        out.apu = {right - w, right, true};
        right -= w + kGap;
    }
    if (buttons >= 2) {
        const int w = button_width ? button_width : kDaemonWidth;
        out.daemon = {right - w, right, true};
        right -= w + kGap;
    }
    // `right` already sits one gap left of the item to its right (or at the edge when nothing is shown).
    const int text_right = right;
    const int text_width = std::max(text_right - kLeft, 0);
    if (text_width >= kMinVisibleText) out.text = {kLeft, text_right, true};
    return out;
}

} // namespace vegaflow::ui
