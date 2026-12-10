#pragma once
// V1: which part of a screen control lies inside the scrolling content area. No Windows calls, so tests can drive it.

#include <windows.h>

namespace vegaflow::ui {

// The part of `control` (parent coordinates) inside `content`, in the control's own coordinates; {0,0,0,0} when none.
RECT VisiblePartOf(const RECT& control, const RECT& content);

} // namespace vegaflow::ui
