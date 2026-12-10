#pragma once
// F3e: how the status bar shares its width between the text, the daemon button, the APU button and the brand line.
// No Windows calls, so tests can drive it.

namespace vegaflow::ui {

struct StatusSpan {
    int left = 0;
    int right = 0; // right >= left always; an invisible span is empty
    bool visible = false;
};

struct StatusBarLayout {
    StatusSpan text;
    StatusSpan daemon;
    StatusSpan apu;
    StatusSpan brand;
};

// Items never cross: the brand goes first when the bar is narrow, then the buttons shrink to a minimum, then the daemon
// button and the APU button drop out, and the text takes what is left.
StatusBarLayout PlanStatusBar(int width, bool daemon_button);

} // namespace vegaflow::ui
