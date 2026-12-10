#include "ui/clip_layout.hpp"

#include <algorithm>

namespace vegaflow::ui {

RECT VisiblePartOf(const RECT& control, const RECT& content) {
    const LONG left = std::max(control.left, content.left);
    const LONG top = std::max(control.top, content.top);
    const LONG right = std::min(control.right, content.right);
    const LONG bottom = std::min(control.bottom, content.bottom);
    if (left >= right || top >= bottom) return {0, 0, 0, 0};
    return {left - control.left, top - control.top, right - control.left, bottom - control.top};
}

} // namespace vegaflow::ui
