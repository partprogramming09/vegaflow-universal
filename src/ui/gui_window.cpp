#include "ui/gui_window.hpp"
#include "ui/app_identity.hpp"
#include "ui/gui_components.hpp"
#include "ui/choice_dialog.hpp"
#include "ui/config_view.hpp"
#include "ui/programs_view.hpp"
#include "ui/equipment_view.hpp"
#include "ui/requirements_view.hpp"
#include "ui/games_view.hpp"
#include "ui/history_view.hpp"
#include "ui/home_view.hpp"
#include "ui/memory_view.hpp"
#include "ui/clip_layout.hpp"
#include "ui/native_controls.hpp"
#include "ui/status_bar_layout.hpp"
#include "ui/sidebar_view.hpp"
#include "session/sidebar_nav.hpp"
#include "ui/settings_view.hpp"
#include "ui/texts.hpp"
#include "session/gui_cadence.hpp"
#include "session/wake_loop.hpp"
#include "session/window_fit.hpp"

#include <dwmapi.h>
#include <psapi.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <string>
#include <vector>

namespace vegaflow {

namespace {

// Resource id of the application icon (assets/vegaflow.rc). Only vegaflow_daemon.exe carries it; the test suite does not,
// so a missing resource falls back to the stock application icon.
constexpr int kAppIconResourceId = 1;

HICON LoadAppIcon(int width, int height) {
    HANDLE icon = LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(kAppIconResourceId), IMAGE_ICON, width, height, LR_DEFAULTCOLOR | LR_SHARED);
    if (icon) return static_cast<HICON>(icon);
    return LoadIconW(nullptr, MAKEINTRESOURCEW(32512)); // IDI_APPLICATION
}

HICON LoadSmallAppIcon() { return LoadAppIcon(GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON)); }
HICON LoadLargeAppIcon() { return LoadAppIcon(GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON)); }

// Design size of the client area and the smallest size the person may drag the window to (outer, frame included).
constexpr int kDesignClientWidth = 1120;
constexpr int kDesignClientHeight = 740;
constexpr int kMinTrackWidth = 960;
constexpr int kMinTrackHeight = 640;

// Usable area (screen minus taskbar) of the monitor the window is on; the process is DPI-unaware, so these are the
// same scaled units the window itself is measured in. Leaves both at 0 when Windows does not answer.
void WorkAreaOf(HWND hwnd, int* width, int* height) {
    *width = 0;
    *height = 0;
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    const HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    if (mon && GetMonitorInfoW(mon, &mi)) {
        *width = mi.rcWork.right - mi.rcWork.left;
        *height = mi.rcWork.bottom - mi.rcWork.top;
    }
}

// Moves and shrinks a normal (not maximised, not minimised) window that no longer fits the usable area.
void RefitToWorkArea(HWND hwnd) {
    if (IsIconic(hwnd) || IsZoomed(hwnd)) return;
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    const HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    RECT r = {};
    if (!mon || !GetMonitorInfoW(mon, &mi) || !GetWindowRect(hwnd, &r)) return;
    const int work_w = mi.rcWork.right - mi.rcWork.left;
    const int work_h = mi.rcWork.bottom - mi.rcWork.top;
    const session::WindowFit fit = session::FitWindowToWorkArea({r.right - r.left, r.bottom - r.top, kMinTrackWidth, kMinTrackHeight, work_w, work_h});
    int x = std::min<int>(r.left, mi.rcWork.right - fit.width);
    int y = std::min<int>(r.top, mi.rcWork.bottom - fit.height);
    x = std::max<int>(x, mi.rcWork.left);
    y = std::max<int>(y, mi.rcWork.top);
    if (x != r.left || y != r.top || fit.width != r.right - r.left || fit.height != r.bottom - r.top)
        SetWindowPos(hwnd, nullptr, x, y, fit.width, fit.height, SWP_NOZORDER | SWP_NOACTIVATE);
}

// F3d: the two status-bar buttons are native owner-drawn controls (Tab reaches them, they carry an accessible name).
// One window per process, so the handles live here instead of in GuiWindowState.
HWND g_status_daemon_btn = nullptr;
HWND g_status_apu_btn = nullptr;

std::wstring ApuButtonText(const GuiWindowState* state) {
    return state->data.apu_gpu_priority_active ? L"APU: GPU-PRIORITY" : L"APU: BALANCEADO";
}

bool IsStatusButtonId(int id) { return id == ID_ACT_TOGGLE_APU_POWER || id == ID_ACT_ACTIVATE_DAEMON; }

void SetTextIfChanged(HWND h, const std::wstring& text) {
    wchar_t cur[128] = {};
    GetWindowTextW(h, cur, 128);
    if (text != cur) SetWindowTextW(h, text.c_str());
}

// Where the status bar puts its buttons (client coordinates).
void StatusBarPlace(HWND hwnd, GuiWindowState* state) {
    if (!g_status_apu_btn || !g_status_daemon_btn) return;
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const bool daemon_button = !state->data.daemon_action_label.empty();
    const int top = rc.bottom - 26;
    const int h = 20;
    const ui::StatusBarLayout plan = ui::PlanStatusBar(rc.right, daemon_button);
    const auto put = [&](HWND btn, const ui::StatusSpan& span) {
        if (span.visible) SetWindowPos(btn, nullptr, span.left, top, span.right - span.left, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        else ShowWindow(btn, SW_HIDE);
    };
    put(g_status_apu_btn, plan.apu);
    put(g_status_daemon_btn, plan.daemon);
}

// Names, visibility and place of the status-bar buttons, and their Tab position: last, after the screen's own controls.
void StatusBarSync(HWND hwnd, GuiWindowState* state) {
    if (!g_status_apu_btn || !g_status_daemon_btn) return;
    SetTextIfChanged(g_status_apu_btn, ApuButtonText(state));
    SetTextIfChanged(g_status_daemon_btn, Utf8ToWide(state->data.daemon_action_label));
    StatusBarPlace(hwnd, state);
    for (HWND h : {g_status_daemon_btn, g_status_apu_btn}) {
        if (GetWindow(h, GW_HWNDLAST) != h) SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    InvalidateRect(g_status_apu_btn, nullptr, FALSE);
    InvalidateRect(g_status_daemon_btn, nullptr, FALSE);
}

void StatusBarDrawItem(const DRAWITEMSTRUCT* d, GuiWindowState* state) {
    const int id = static_cast<int>(d->CtlID);
    const bool pressed = (d->itemState & ODS_SELECTED) != 0;
    ui::DrawButtonFrame(d->hDC, d->rcItem, CLR_STATUSBAR_BG, pressed);
    SetBkMode(d->hDC, TRANSPARENT);
    const bool apu = id == ID_ACT_TOGGLE_APU_POWER;
    const std::wstring text = apu ? ApuButtonText(state) : Utf8ToWide(state->data.daemon_action_label);
    const COLORREF accent = apu && state->data.apu_gpu_priority_active ? CLR_ACCENT_GREEN : CLR_ACCENT_AMBER;
    DrawTextRect(d->hDC, d->rcItem, text, accent, state->hFontSmallBold, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    if (d->itemState & ODS_FOCUS) ui::DrawFocusRing(d->hDC, d->rcItem);
}

// V1: whatever a view placed, no screen control may show outside the content area (it would paint over the status bar).
// Each view already clips its own controls; this pass enforces the same rule for all of them after a scroll or resize.
void ClipScreenControls(HWND hwnd, GuiWindowState* state) {
    struct Ctx {
        const GuiWindowState* state;
        RECT content;
        HWND parent;
    } ctx{state, ui::ScreenContentRect(hwnd), hwnd};
    EnumChildWindows(
        hwnd,
        [](HWND child, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(lp);
            if (GetParent(child) != c->parent || !IsWindowVisible(child)) return TRUE;
            if (child == g_status_daemon_btn || child == g_status_apu_btn) return TRUE;
            if (std::find(c->state->sidebar_controls.begin(), c->state->sidebar_controls.end(), child) != c->state->sidebar_controls.end()) return TRUE;
            RECT r{};
            GetWindowRect(child, &r);
            MapWindowPoints(nullptr, c->parent, reinterpret_cast<POINT*>(&r), 2);
            const RECT vis = ui::VisiblePartOf(r, c->content);
            RECT have{};
            const int kind = GetWindowRgnBox(child, &have);
            if (kind != ERROR && kind != NULLREGION && EqualRect(&have, &vis)) return TRUE;
            if (kind == NULLREGION && IsRectEmpty(&vis)) return TRUE;
            HRGN rgn = CreateRectRgn(vis.left, vis.top, vis.right, vis.bottom);
            if (!SetWindowRgn(child, rgn, TRUE)) DeleteObject(rgn);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
}

// Ctrl+1..8: focus goes to the first control of the new screen, or to its sidebar entry when the screen has none to focus.
void FocusFirstOfTab(HWND hwnd, GuiWindowState* state) {
    if (state->sidebar_controls.empty()) return;
    HWND first = GetNextDlgTabItem(hwnd, state->sidebar_controls.back(), FALSE);
    if (first && first != g_status_daemon_btn && first != g_status_apu_btn &&
        std::find(state->sidebar_controls.begin(), state->sidebar_controls.end(), first) == state->sidebar_controls.end()) {
        SetFocus(first);
        return;
    }
    const size_t entry = static_cast<size_t>(session::SidebarEntryOfTab(state->current_tab));
    if (entry < state->sidebar_controls.size()) SetFocus(state->sidebar_controls[entry]);
}

// =============================================================================
// Main Dashboard painting (Sidebar + Tab Dispatch + Status Bar)
// =============================================================================
void PaintDashboard(HDC hdcMem, const RECT& rcClient, GuiWindowState* state) {
    if (!state) return;

    state->hit_boxes.clear();

    // 1. Overall window background
    HBRUSH hbrMainBg = CreateSolidBrush(CLR_BG_MAIN);
    FillRect(hdcMem, &rcClient, hbrMainBg);
    DeleteObject(hbrMainBg);

    SetBkMode(hdcMem, TRANSPARENT);

    // =========================================================================
    // 2. Left Side Menu (250 px sidebar)
    // =========================================================================
    RECT rcSidebar = { 0, 0, SIDEBAR_WIDTH, rcClient.bottom - STATUSBAR_HEIGHT };
    HBRUSH hbrSidebar = CreateSolidBrush(CLR_BG_SIDEBAR);
    FillRect(hdcMem, &rcSidebar, hbrSidebar);
    DeleteObject(hbrSidebar);

    // Vertical side divider
    HPEN hPenSidebarDiv = CreatePen(PS_SOLID, 1, CLR_SIDEBAR_BORDER);
    HPEN hOldPen = static_cast<HPEN>(SelectObject(hdcMem, hPenSidebarDiv));
    MoveToEx(hdcMem, SIDEBAR_WIDTH, 0, nullptr);
    LineTo(hdcMem, SIDEBAR_WIDTH, rcClient.bottom - STATUSBAR_HEIGHT);
    SelectObject(hdcMem, hOldPen);
    DeleteObject(hPenSidebarDiv);

    // Logo and title in the sidebar
    DrawTextAt(hdcMem, 22, 18, L"VEGAFLOW", CLR_ACCENT_CYAN, state->hFontTitle);
    DrawTextAt(hdcMem, 22, 44, L"UNIVERSAL TUNING", CLR_TEXT_MUTED, state->hFontSmall);

    RECT rcChip = { 158, 22, 234, 42 };
    DrawBadge(hdcMem, rcChip, L"v" + Utf8ToWide(ui::kVersion), CLR_ACCENT_AMBER, RGB(36, 30, 20), CLR_ACCENT_AMBER, state->hFontSmallBold);

    // Beta tag under the version chip (the divider below stays at 70), so the window says what the tray tip and README say.
    std::wstring channel = ui::kChannel;
    std::transform(channel.begin(), channel.end(), channel.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(std::towupper(c)); });
    RECT rcChannel = { 158, 48, 234, 64 };
    DrawBadge(hdcMem, rcChannel, channel, CLR_ACCENT_CYAN, RGB(20, 36, 44), CLR_ACCENT_CYAN, state->hFontSmallBold);

    // Divider line under the logo
    HPEN hPenHeadDiv = CreatePen(PS_SOLID, 1, CLR_SIDEBAR_BORDER);
    hOldPen = static_cast<HPEN>(SelectObject(hdcMem, hPenHeadDiv));
    MoveToEx(hdcMem, 16, 70, nullptr);
    LineTo(hdcMem, SIDEBAR_WIDTH - 16, 70);
    SelectObject(hdcMem, hOldPen);
    DeleteObject(hPenHeadDiv);

    // The eight tab buttons are native controls (ui/sidebar_view.cpp): Tab reaches them and they draw themselves.

    // Bottom of the sidebar (UAC, tray, memory usage)
    int sideBottomY = rcClient.bottom - STATUSBAR_HEIGHT;
    HPEN hPenSideLowDiv = CreatePen(PS_SOLID, 1, CLR_SIDEBAR_BORDER);
    hOldPen = static_cast<HPEN>(SelectObject(hdcMem, hPenSideLowDiv));
    MoveToEx(hdcMem, 16, sideBottomY - 145, nullptr);
    LineTo(hdcMem, SIDEBAR_WIDTH - 16, sideBottomY - 145);
    SelectObject(hdcMem, hOldPen);
    DeleteObject(hPenSideLowDiv);

    // UAC status
    RECT rcElevBadge = { 14, sideBottomY - 136, SIDEBAR_WIDTH - 14, sideBottomY - 110 };
    if (state->data.is_elevated) {
        DrawBadge(hdcMem, rcElevBadge, L"ADMINISTRADOR", CLR_ACCENT_GREEN, RGB(20, 36, 28), CLR_ACCENT_GREEN, state->hFontSmallBold);
    } else {
        DrawBadge(hdcMem, rcElevBadge, L"USUARIO ESTÁNDAR", CLR_ACCENT_AMBER, RGB(36, 30, 20), CLR_ACCENT_AMBER, state->hFontSmallBold);
    }

    // "Minimizar a Bandeja" is a native button too (ui/sidebar_view.cpp).

    // Daemon process usage
    wchar_t wsBuf[64];
    swprintf_s(wsBuf, L"Daemon WS: %llu KB", static_cast<unsigned long long>(state->data.daemon_private_ws_kb));
    DrawTextAt(hdcMem, 16, sideBottomY - 68, wsBuf, CLR_TEXT_MUTED, state->hFontSmall);
    // In safe mode VegaFlow changes nothing by itself, so the sidebar must not claim it does.
    if (state->data.automatic) {
        DrawTextAt(hdcMem, 16, sideBottomY - 50, L"Auto-Suspensión: ACTIVA", CLR_ACCENT_CYAN, state->hFontSmall);
    } else {
        DrawTextAt(hdcMem, 16, sideBottomY - 50, L"Modo seguro: sin cambios", CLR_ACCENT_AMBER, state->hFontSmall);
    }

    // =========================================================================
    // 3. Main Content Area (modular tab dispatch)
    // =========================================================================
    int padX = 16;
    int padY = 16;
    int contentLeft   = SIDEBAR_WIDTH + padX;
    int contentRight  = rcClient.right - padX;
    int contentTop    = padY;
    int contentBottom = rcClient.bottom - STATUSBAR_HEIGHT - padY;

    switch (state->current_tab) {
        case 0:
            ui::HomeViewPaint(hdcMem, state, RECT{contentLeft, contentTop, contentRight, contentBottom});
            break;
        case 1:
            ui::SettingsViewPaint(hdcMem, state, RECT{contentLeft, contentTop, contentRight, contentBottom});
            break;
        case 2:
            ui::MemoryViewPaint(hdcMem, state, RECT{contentLeft, contentTop, contentRight, contentBottom});
            break;
        case 3:
            ui::GamesViewPaint(hdcMem, state, RECT{contentLeft, contentTop, contentRight, contentBottom});
            break;
        case 4:
            ui::HistoryViewPaint(hdcMem, state, RECT{contentLeft, contentTop, contentRight, contentBottom});
            break;
        case 5:
            ui::ConfigViewPaint(hdcMem, state, RECT{contentLeft, contentTop, contentRight, contentBottom});
            break;
        case 6:
            ui::ProgramsViewPaint(hdcMem, state, RECT{contentLeft, contentTop, contentRight, contentBottom});
            break;
        case 7:
            ui::EquipmentViewPaint(hdcMem, state, RECT{contentLeft, contentTop, contentRight, contentBottom});
            break;
        case 8:
            ui::RequirementsViewPaint(hdcMem, state, RECT{contentLeft, contentTop, contentRight, contentBottom});
            break;
        default:
            ui::HomeViewPaint(hdcMem, state, RECT{contentLeft, contentTop, contentRight, contentBottom});
            break;
    }

    // =========================================================================
    // 4. Bottom Status Bar
    // =========================================================================
    RECT rcStatusBar = { 0, rcClient.bottom - STATUSBAR_HEIGHT, rcClient.right, rcClient.bottom };
    HBRUSH hbrStatus = CreateSolidBrush(CLR_STATUSBAR_BG);
    FillRect(hdcMem, &rcStatusBar, hbrStatus);
    DeleteObject(hbrStatus);

    HPEN hPenStatusDiv = CreatePen(PS_SOLID, 1, CLR_CARD_BORDER);
    hOldPen = static_cast<HPEN>(SelectObject(hdcMem, hPenStatusDiv));
    MoveToEx(hdcMem, 0, rcClient.bottom - STATUSBAR_HEIGHT, nullptr);
    LineTo(hdcMem, rcClient.right, rcClient.bottom - STATUSBAR_HEIGHT);
    SelectObject(hdcMem, hOldPen);
    DeleteObject(hPenStatusDiv);

    // Green circular indicator
    HBRUSH hbrDot = CreateSolidBrush(CLR_ACCENT_GREEN);
    HPEN hPenDot = CreatePen(PS_SOLID, 1, CLR_ACCENT_GREEN);
    HBRUSH hOldDotBr = static_cast<HBRUSH>(SelectObject(hdcMem, hbrDot));
    HPEN hOldDotPen = static_cast<HPEN>(SelectObject(hdcMem, hPenDot));
    Ellipse(hdcMem, 16, rcClient.bottom - 21, 24, rcClient.bottom - 13);
    SelectObject(hdcMem, hOldDotBr);
    SelectObject(hdcMem, hOldDotPen);
    DeleteObject(hbrDot);
    DeleteObject(hPenDot);

    std::wstring statusText = state->data.last_action_status.empty()
                                ? L"VegaFlow activo - vigilando juegos y memoria"
                                : Utf8ToWide(state->data.last_action_status);
    // One line that ends in an ellipsis before the APU button instead of running over it.
    // F6.4c: with no daemon the bar offers to start it, between the text and the APU button. Both buttons are native
    // controls placed by StatusBarSync.
    const bool daemon_button = !state->data.daemon_action_label.empty();
    const ui::StatusBarLayout plan = ui::PlanStatusBar(rcClient.right, daemon_button);
    if (plan.text.visible) {
        RECT rcStatus = { plan.text.left, rcClient.bottom - 24, plan.text.right, rcClient.bottom - 4 };
        DrawTextRect(hdcMem, rcStatus, statusText, CLR_TEXT_TITLE, state->hFontSmall, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }

    if (plan.brand.visible) DrawTextAt(hdcMem, plan.brand.left, rcClient.bottom - 23, L"VegaFlow Universal | Win32 GDI", CLR_TEXT_MUTED, state->hFontSmall);
}

// =============================================================================
// Interactive Action Dispatch (click handling on hit-boxes)
// =============================================================================
// Polls the screen with native controls that is in front, so its switches and fields show what is saved now.
void RefreshActiveScreen(HWND hwnd, GuiWindowState* state) {
    if (state->current_tab == 0) ui::HomeViewRefresh(hwnd, state);
    else if (state->current_tab == 1) ui::SettingsViewRefresh(hwnd, state);
    else if (state->current_tab == 2) ui::MemoryViewRefresh(hwnd, state);
    else if (state->current_tab == 3) ui::GamesViewRefresh(hwnd, state);
    else if (state->current_tab == 4) ui::HistoryViewRefresh(hwnd, state);
    else if (state->current_tab == 5) ui::ConfigViewRefresh(hwnd, state);
    else if (state->current_tab == 6) ui::ProgramsViewRefresh(hwnd, state);
    else if (state->current_tab == 8) ui::RequirementsViewRefresh(hwnd, state);
}

// F4.1: the telemetry and pad timers follow what the window is doing, so a hidden one with no game wakes only for events.
void ApplyCadence(HWND hwnd, GuiWindowState* state) {
    const session::GuiCadence c = session::PlanGuiCadence({state->shown, state->data.game_active, state->events_active});
    if (c.telemetry_ms != state->telemetry_ms) {
        SetTimer(hwnd, TIMER_TELEMETRY_ID, c.telemetry_ms, nullptr);
        state->telemetry_ms = c.telemetry_ms;
    }
    if (c.pad_active != state->pad_timer_on && state->xinput_get_state) {
        if (c.pad_active) SetTimer(hwnd, TIMER_PAD_ID, TIMER_PAD_INTERVAL, nullptr);
        else { KillTimer(hwnd, TIMER_PAD_ID); state->pad_nav.Reset(); }
        state->pad_timer_on = c.pad_active;
    }
}

// F3c: set once the close has begun (WM_CLOSE accepted, WM_ENDSESSION, WM_DESTROY): no new dialog may open after it.
bool g_closing = false;

// F6.4c: what the connected daemon says is pending, one dialog each, once per session; only while the window is visible and
// no other dialog is open (the next tick tries again).
void ShowStartupNotices(HWND hwnd, GuiWindowState* state) {
    if (!state->callbacks.on_TakeStartupNotice || !state->shown || g_closing) return;
    while (!ui::ChoiceDialogOpen() && !g_closing) {
        const auto notice = state->callbacks.on_TakeStartupNotice();
        if (!notice) return;
        std::wstring body; // an EDIT control breaks lines on CR LF
        for (wchar_t c : Utf8ToWide(notice->body)) {
            if (c == L'\n') body += L'\r';
            body += c;
        }
        std::vector<ui::DialogButton> buttons;
        for (size_t i = 0; i < notice->choices.size(); ++i) buttons.push_back({Utf8ToWide(notice->choices[i].label), static_cast<int>(i), true, nullptr, nullptr});
        const int last = static_cast<int>(notice->choices.size()) - 1;
        const int answer = ui::ShowChoiceDialog(hwnd, Utf8ToWide(notice->title), body, buttons, last); // the X is the way out
        if (answer >= 0 && answer < static_cast<int>(notice->choices.size()) && state->callbacks.on_AnswerStartupNotice) {
            const std::string res = state->callbacks.on_AnswerStartupNotice(notice->choices[static_cast<size_t>(answer)]);
            if (!res.empty()) state->data.last_action_status = res;
        }
    }
}

// One telemetry poll: the daemon part of this process runs its iteration inside it. A hidden window only keeps the data.
void PollTelemetryNow(HWND hwnd, GuiWindowState* state) {
    if (state->callbacks.on_PollTelemetry) {
        const std::string prev_status = state->data.last_action_status;
        state->data = state->callbacks.on_PollTelemetry();
        if (state->data.last_action_status.empty()) state->data.last_action_status = prev_status;
    }
    if (state->shown) {
        RefreshActiveScreen(hwnd, state);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    StatusBarSync(hwnd, state);
    ApplyCadence(hwnd, state); // a game that opened or closed changes the cadence
    ShowStartupNotices(hwnd, state);
}

// WM_SHOWWINDOW and WM_SIZE: showing the window refreshes it at once, before the next tick would.
void SetShown(HWND hwnd, GuiWindowState* state, bool shown) {
    if (state->shown == shown) return;
    const bool was = state->shown;
    state->shown = shown;
    if (session::PollWhenVisibilityChanges(was, shown)) PollTelemetryNow(hwnd, state);
    else ApplyCadence(hwnd, state);
}

void HandleActionClick(HWND hwnd, GuiWindowState* state, int id) {
    if (!state) return;

    // Tab switching
    if (id >= ID_TAB_0 && id <= ID_TAB_8) {
        ui::ConfigViewCommitPending(hwnd, state);
        state->current_tab = id - ID_TAB_0;
        RefreshActiveScreen(hwnd, state);
        ui::SettingsViewShow(state, state->current_tab == 1);
        ui::HomeViewShow(state, state->current_tab == 0);
        ui::MemoryViewShow(state, state->current_tab == 2);
        ui::SidebarViewSync(state);
        ui::GamesViewShow(state, state->current_tab == 3);
        ui::HistoryViewShow(state, state->current_tab == 4);
        ui::ConfigViewShow(state, state->current_tab == 5);
        ui::ProgramsViewShow(state, state->current_tab == 6);
        ui::RequirementsViewShow(state, state->current_tab == 8);
        StatusBarSync(hwnd, state);
        ClipScreenControls(hwnd, state);
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }

    std::string res;
    switch (id) {
        case ID_ACT_TOGGLE_APU_POWER: {
            if (state->callbacks.on_ToggleApuPowerMode) {
                res = state->callbacks.on_ToggleApuPowerMode();
                state->data.apu_gpu_priority_active = !state->data.apu_gpu_priority_active;
                state->data.last_action_status = res;
            }
            break;
        }

        case ID_ACT_ACTIVATE_DAEMON: {
            if (state->callbacks.on_ActivateDaemon) {
                res = state->callbacks.on_ActivateDaemon();
                state->data.last_action_status = res;
            }
            break;
        }

        case ID_ACT_PURGE_RAM: {
            if (state->callbacks.on_PurgeNow) {
                res = state->callbacks.on_PurgeNow();
                state->data.last_action_status = res;
            }
            break;
        }

        case ID_ACT_ISOLATE_BG: {
            if (state->callbacks.on_IsolateBackgroundNow) {
                res = state->callbacks.on_IsolateBackgroundNow();
                state->data.last_action_status = res;
            }
            break;
        }

        case ID_ACT_RESTORE_CPU: {
            if (state->callbacks.on_RestoreCpuAffinity) {
                res = state->callbacks.on_RestoreCpuAffinity();
                state->data.last_action_status = res;
            }
            break;
        }

        case ID_ACT_MINIMIZE_TRAY: {
            ShowWindow(hwnd, SW_HIDE);
            SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
            return;
        }

        default:
            break;
    }

    if (state->callbacks.on_PollTelemetry) {
        state->data = state->callbacks.on_PollTelemetry();
        if (!res.empty()) {
            state->data.last_action_status = res;
        }
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

// Scrolls the active screen. Each view moves its native controls one by one, and every move repaints that control
// at once while the window behind it only repaints later (WM_PAINT waits for an empty queue): mid-scroll the old
// copies stay on screen as ghosts. Redraw is held off while the controls move, then everything paints in one pass.
bool ScrollActiveView(HWND hwnd, GuiWindowState* state, int delta_px) {
    void (*scroll)(GuiWindowState*, int) = nullptr;
    switch (state->current_tab) {
        case 0: scroll = ui::HomeViewScroll; break;
        case 1: scroll = ui::SettingsViewScroll; break;
        case 2: scroll = ui::MemoryViewScroll; break;
        case 3: scroll = ui::GamesViewScroll; break;
        case 4: scroll = ui::HistoryViewScroll; break;
        case 5: scroll = ui::ConfigViewScroll; break;
        case 6: scroll = ui::ProgramsViewScroll; break;
        case 7: scroll = ui::EquipmentViewScroll; break;
        case 8: scroll = ui::RequirementsViewScroll; break;
        default: return false;
    }
    SendMessageW(hwnd, WM_SETREDRAW, FALSE, 0);
    scroll(state, delta_px);
    ClipScreenControls(hwnd, state);
    SendMessageW(hwnd, WM_SETREDRAW, TRUE, 0);
    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    return true;
}

// =============================================================================
// Win32 Window Procedure (DashboardWndProc)
// =============================================================================
LRESULT CALLBACK DashboardWndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<GuiWindowState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    // A second launch asks the running window to come forward (the one message let through UIPI, see app_identity.hpp).
    static const UINT restore_msg = RegisterWindowMessageW(ui::kRestoreWindowMessage);
    if (uMsg == restore_msg && state) {
        ShowWindow(hwnd, IsIconic(hwnd) ? SW_RESTORE : SW_SHOW);
        SetForegroundWindow(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    switch (uMsg) {
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            // DefWindowProc copies the title from the CREATESTRUCT; returning TRUE here left the title bar and taskbar entry empty.
            return DefWindowProcW(hwnd, uMsg, wParam, lParam);
        }

        case WM_CREATE: {
            state = reinterpret_cast<GuiWindowState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (!state) return -1;

            // Segoe UI fonts with ClearType
            state->hFontTitle = CreateFontW(-20, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

            state->hFontHeader = CreateFontW(-15, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

            state->hFontRegular = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                              CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

            state->hFontBold = CreateFontW(-13, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

            state->hFontSmall = CreateFontW(-11, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

            state->hFontSmallBold = CreateFontW(-11, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                                CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

            state->hFontMetric = CreateFontW(-24, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

            // System Tray icon
            state->nid.cbSize = sizeof(NOTIFYICONDATAW);
            state->nid.hWnd = hwnd;
            state->nid.uID = ID_TRAY_ICON;
            state->nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
            state->nid.uCallbackMessage = WM_APP_TRAYICON;
            state->nid.hIcon = LoadSmallAppIcon();
            wcscpy_s(state->nid.szTip, ui::kTrayTip);
            state->tray_registered = (Shell_NotifyIconW(NIM_ADD, &state->nid) == TRUE);

            // E2.7 panic shortcut: Windows sends one WM_HOTKEY per press (MOD_NOREPEAT). A taken shortcut is only a notice.
            const session::PanicHotkeyPlan plan = session::PlanPanicHotkey(state->panic_hotkey);
            state->panic_registered = plan.vk != 0 && RegisterHotKey(hwnd, ID_HOTKEY_PANIC, plan.modifiers, plan.vk) != 0;
            state->hotkey_notice = session::PanicHotkeyNotice(state->panic_hotkey, state->panic_registered);

            // E2.7 game pad: xinput1_4.dll is loaded at run time, so a PC without it (or without a pad) runs the same window.
            state->xinput = LoadLibraryW(L"xinput1_4.dll");
            if (state->xinput) {
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-function-type"
#endif
                state->xinput_get_state = reinterpret_cast<void*>(GetProcAddress(state->xinput, "XInputGetState"));
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
            }

            ChangeWindowMessageFilterEx(hwnd, RegisterWindowMessageW(ui::kRestoreWindowMessage), MSGFLT_ALLOW, nullptr);

            ui::SidebarViewCreate(hwnd, state); // first, so Tab starts on the sidebar
            g_status_daemon_btn = ui::MakeOwnerButton(hwnd, ID_ACT_ACTIVATE_DAEMON, L"Activar");
            g_status_apu_btn = ui::MakeOwnerButton(hwnd, ID_ACT_TOGGLE_APU_POWER, L"APU");
            StatusBarSync(hwnd, state);

            if (state->callbacks.on_AttachWake) state->events_active = state->callbacks.on_AttachWake(hwnd, WM_APP_WAKE);

            // Initial query; the timers start once the window is shown (WM_SHOWWINDOW)
            if (state->callbacks.on_PollTelemetry) {
                state->data = state->callbacks.on_PollTelemetry();
            }

            return 0;
        }

        case WM_GETMINMAXINFO: {
            // The minimum may not exceed the monitor's usable area: at 175 % on 1080p that area is shorter than 640 px
            // and a fixed minimum kept the window taller than it, hiding the status bar under the taskbar.
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            int work_w = 0, work_h = 0;
            WorkAreaOf(hwnd, &work_w, &work_h);
            const session::WindowFit fit = session::FitWindowToWorkArea({kMinTrackWidth, kMinTrackHeight, kMinTrackWidth, kMinTrackHeight, work_w, work_h});
            mmi->ptMinTrackSize.x = fit.min_width;
            mmi->ptMinTrackSize.y = fit.min_height;
            return 0;
        }

        case WM_DISPLAYCHANGE:
        case WM_SETTINGCHANGE: {
            // Scale, resolution, taskbar or monitor changed: pull the window back inside the usable area.
            if (uMsg == WM_DISPLAYCHANGE || wParam == SPI_SETWORKAREA) RefitToWorkArea(hwnd);
            break;
        }

        case WM_SIZE: {
            if (state && wParam == SIZE_MINIMIZED) SetShown(hwnd, state, false);
            else if (state && (wParam == SIZE_RESTORED || wParam == SIZE_MAXIMIZED)) SetShown(hwnd, state, IsWindowVisible(hwnd) != FALSE);
            if (state) ui::SidebarViewRelayout(state);
            if (state) StatusBarPlace(hwnd, state);
            if (state && state->current_tab == 2) ui::MemoryViewRelayout(state);
            if (state && state->current_tab == 1) ui::SettingsViewRelayout(state);
            if (state && state->current_tab == 0) ui::HomeViewRelayout(state);
            if (state && state->current_tab == 3) ui::GamesViewRelayout(state);
            if (state && state->current_tab == 4) ui::HistoryViewRelayout(state);
            if (state && state->current_tab == 5) ui::ConfigViewRelayout(state);
            if (state && state->current_tab == 6) ui::ProgramsViewRelayout(state);
            if (state && state->current_tab == 8) ui::RequirementsViewRelayout(state);
            if (state) ClipScreenControls(hwnd, state);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_MOUSEWHEEL:
            if (state && ScrollActiveView(hwnd, state, -GET_WHEEL_DELTA_WPARAM(wParam) / 2)) return 0;
            break;

        case WM_DRAWITEM: {
            auto* item = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
            if (state && item && item->CtlType == ODT_BUTTON) {
                if (IsStatusButtonId(static_cast<int>(item->CtlID))) { StatusBarDrawItem(item, state); return TRUE; }
                if (ui::SidebarViewOwnsId(static_cast<int>(item->CtlID))) { ui::SidebarViewDrawItem(item, state); return TRUE; }
                // V1: WS_EX_COMPOSITED paints children into one buffer that ignores their window regions, so a screen
                // control must clip its own drawing to the part inside the content area (or skip it when none is).
                RECT placed{};
                GetWindowRect(item->hwndItem, &placed);
                MapWindowPoints(nullptr, hwnd, reinterpret_cast<POINT*>(&placed), 2);
                const RECT vis = ui::VisiblePartOf(placed, ui::ScreenContentRect(hwnd));
                if (IsRectEmpty(&vis)) return TRUE;
                const int saved = SaveDC(item->hDC);
                IntersectClipRect(item->hDC, vis.left, vis.top, vis.right, vis.bottom);
                if (ui::MemoryViewOwnsId(static_cast<int>(item->CtlID))) ui::MemoryViewDrawItem(item, state);
                else if (static_cast<int>(item->CtlID) >= ui::kHomeEquipmentId) ui::HomeViewDrawItem(item, state);
                else if (static_cast<int>(item->CtlID) >= ui::kGamesRowBaseId) ui::GamesViewDrawItem(item, state);
                else if (static_cast<int>(item->CtlID) == ui::kRequirementsBackId) ui::RequirementsViewDrawItem(item, state);
                else if (static_cast<int>(item->CtlID) >= ui::kProgKindBaseId) ui::ProgramsViewDrawItem(item, state);
                else if (static_cast<int>(item->CtlID) >= ui::kConfigResetId) ui::ConfigViewDrawItem(item, state);
                else if (static_cast<int>(item->CtlID) >= ui::kHistoryRestoreAllId) ui::HistoryViewDrawItem(item, state);
                else ui::SettingsViewDrawItem(item, state);
                RestoreDC(item->hDC, saved);
                return TRUE;
            }
            break;
        }

        case WM_CTLCOLORBTN:
            // V1: an owner-drawn button erases with this brush before WM_DRAWITEM, and under WS_EX_COMPOSITED that erase
            // ignores the window region; a hollow brush leaves the status bar visible under the clipped part.
            if ((GetWindowLongPtrW(reinterpret_cast<HWND>(lParam), GWL_STYLE) & BS_TYPEMASK) == BS_OWNERDRAW)
                return reinterpret_cast<LRESULT>(GetStockObject(NULL_BRUSH));
            break;

        case WM_CTLCOLOREDIT: {
            if (state) return ui::ConfigViewColorEdit(reinterpret_cast<HDC>(wParam), state);
            break;
        }

        case WM_ERASEBKGND:
            return 1; // WM_PAINT handles everything with double buffering

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc;
            GetClientRect(hwnd, &rc);

            HDC hdcMem = CreateCompatibleDC(hdc);
            HBITMAP hbmMem = CreateCompatibleBitmap(hdc, rc.right - rc.left, rc.bottom - rc.top);
            HBITMAP hbmOld = static_cast<HBITMAP>(SelectObject(hdcMem, hbmMem));

            PaintDashboard(hdcMem, rc, state);

            BitBlt(hdc, 0, 0, rc.right - rc.left, rc.bottom - rc.top, hdcMem, 0, 0, SRCCOPY);

            SelectObject(hdcMem, hbmOld);
            DeleteObject(hbmMem);
            DeleteDC(hdcMem);

            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!state) return 0;
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            int new_hovered = 0;
            for (const auto& hb : state->hit_boxes) {
                if (PtInRect(&hb.rect, pt)) {
                    new_hovered = hb.id;
                    break;
                }
            }

            if (new_hovered != state->hovered_id) {
                state->hovered_id = new_hovered;
                InvalidateRect(hwnd, nullptr, FALSE);
            }

            TRACKMOUSEEVENT tme = {};
            tme.cbSize = sizeof(TRACKMOUSEEVENT);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);
            return 0;
        }

        case WM_MOUSELEAVE: {
            if (state && state->hovered_id != 0) {
                state->hovered_id = 0;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONDOWN: {
            if (!state) return 0;
            POINT pt = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            int clicked_id = 0;
            for (const auto& hb : state->hit_boxes) {
                if (PtInRect(&hb.rect, pt)) {
                    clicked_id = hb.id;
                    break;
                }
            }

            if (clicked_id != 0) {
                HandleActionClick(hwnd, state, clicked_id);
            }
            return 0;
        }

        case WM_TIMER: {
            if (wParam == TIMER_PAD_ID && state) {
                // Only with the window in front and no dialog open: a pad must not press buttons behind a game or a dialog.
                if (GetForegroundWindow() != hwnd || ui::ChoiceDialogOpen() || !IsWindowVisible(hwnd) || IsIconic(hwnd)) {
                    state->pad_nav.Reset();
                    return 0;
                }
                struct PadState { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; }; // XINPUT_STATE
                const auto action = session::PollPad(state->pad_nav, [&](uint16_t* out) {
                    PadState ps = {};
                    if (!state->xinput_get_state) return false;
                    using GetStateFn = DWORD(WINAPI*)(DWORD, void*);
                    if (reinterpret_cast<GetStateFn>(state->xinput_get_state)(0, &ps) != ERROR_SUCCESS) return false;
                    *out = ps.buttons;
                    return true;
                });
                constexpr int kTabs = 8; // the sidebar tabs; Requisitos is reached from Configuración
                switch (action) {
                    case session::PadAction::FocusNext: SendMessageW(hwnd, WM_NEXTDLGCTL, 0, FALSE); break;
                    case session::PadAction::FocusPrev: SendMessageW(hwnd, WM_NEXTDLGCTL, 1, FALSE); break;
                    case session::PadAction::Press: {
                        HWND f = GetFocus();
                        if (f && f != hwnd && IsChild(hwnd, f)) SendMessageW(f, BM_CLICK, 0, 0);
                        break;
                    }
                    case session::PadAction::TabNext:
                        if (state->current_tab < kTabs - 1) SelectTab(hwnd, state, state->current_tab + 1);
                        break;
                    case session::PadAction::TabPrev:
                        if (state->current_tab > 0 && state->current_tab < kTabs) SelectTab(hwnd, state, state->current_tab - 1);
                        break;
                    case session::PadAction::None: break;
                }
                return 0;
            }
            if (wParam == TIMER_TELEMETRY_ID && state) PollTelemetryNow(hwnd, state);
            if (wParam == TIMER_WAKE_ID && state) {
                KillTimer(hwnd, TIMER_WAKE_ID);
                state->wake_pending = false;
                if (session::WakeNeedsPoll(state->shown)) PollTelemetryNow(hwnd, state);
            }
            return 0;
        }

        case WM_APP_WAKE: {
            // A foreground, adapter or power event: a burst (Alt+Tab) is merged into one poll after the minimum gap.
            if (state && session::WakeNeedsPoll(state->shown) && !state->wake_pending) {
                state->wake_pending = true;
                SetTimer(hwnd, TIMER_WAKE_ID, session::kMinWakeGapMs, nullptr);
            }
            return 0;
        }

        case WM_SHOWWINDOW: {
            if (state) SetShown(hwnd, state, wParam != FALSE && !IsIconic(hwnd));
            break; // DefWindowProc still handles it
        }

        case WM_APP_TRAYICON: {
            if (LOWORD(lParam) == WM_LBUTTONUP || LOWORD(lParam) == WM_LBUTTONDBLCLK) {
                if (IsIconic(hwnd)) {
                    ShowWindow(hwnd, SW_RESTORE);
                } else {
                    ShowWindow(hwnd, SW_SHOW);
                }
                SetForegroundWindow(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (LOWORD(lParam) == WM_RBUTTONUP) {
                POINT pt;
                GetCursorPos(&pt);
                HMENU hMenu = CreatePopupMenu();
                if (hMenu) {
                    AppendMenuW(hMenu, MF_STRING, ID_TRAY_RESTORE, L"Restaurar VegaFlow");
                    AppendMenuW(hMenu, MF_STRING, ID_TRAY_PURGE, L"Purgar Standby RAM Ahora");
                    AppendMenuW(hMenu, MF_STRING, ID_TRAY_REPORT, ui::text::kTrayReport);
                    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
                    AppendMenuW(hMenu, MF_STRING, ID_TRAY_EXIT, L"Cerrar VegaFlow Universal");
                    SetForegroundWindow(hwnd);
                    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd, nullptr);
                    DestroyMenu(hMenu);
                }
            }
            return 0;
        }

        case WM_COMMAND: {
            int wmId = LOWORD(wParam);
            if (!state) break;
            if (IsStatusButtonId(wmId)) {
                const HWND from = reinterpret_cast<HWND>(lParam);
                // Only our own two buttons may act, and only on a click.
                if (HIWORD(wParam) == BN_CLICKED && from && (from == g_status_daemon_btn || from == g_status_apu_btn) && GetDlgCtrlID(from) == wmId) {
                    HandleActionClick(hwnd, state, wmId);
                    StatusBarSync(hwnd, state);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            {
                int act = 0;
                if (ui::SidebarViewCommand(state, wmId, HIWORD(wParam), reinterpret_cast<HWND>(lParam), &act)) {
                    if (act) HandleActionClick(hwnd, state, act);
                    return 0;
                }
                if (ui::MemoryViewCommand(hwnd, state, wmId, HIWORD(wParam), reinterpret_cast<HWND>(lParam), &act)) {
                    if (act) HandleActionClick(hwnd, state, act);
                    if (act) ui::MemoryViewRefresh(hwnd, state); // native children are not repainted by the parent: show the new roles now
                    return 0;
                }
            }
            if (ui::HomeViewCommand(hwnd, state, wmId, HIWORD(wParam), reinterpret_cast<HWND>(lParam))) return 0;
            if (ui::GamesViewCommand(hwnd, state, wmId, HIWORD(wParam), reinterpret_cast<HWND>(lParam))) return 0;
            if (ui::RequirementsViewCommand(hwnd, state, wmId, HIWORD(wParam), reinterpret_cast<HWND>(lParam))) return 0;
            if (ui::ProgramsViewCommand(hwnd, state, wmId, HIWORD(wParam), reinterpret_cast<HWND>(lParam))) return 0;
            if (ui::ConfigViewCommand(hwnd, state, wmId, HIWORD(wParam), reinterpret_cast<HWND>(lParam))) return 0;
            if (ui::HistoryViewCommand(hwnd, state, wmId, HIWORD(wParam), reinterpret_cast<HWND>(lParam))) return 0;
            if (ui::SettingsViewCommand(hwnd, state, wmId, HIWORD(wParam), reinterpret_cast<HWND>(lParam))) return 0;

            switch (wmId) {
                case ID_TRAY_RESTORE: {
                    if (IsIconic(hwnd)) {
                        ShowWindow(hwnd, SW_RESTORE);
                    } else {
                        ShowWindow(hwnd, SW_SHOW);
                    }
                    SetForegroundWindow(hwnd);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    break;
                }
                case ID_TRAY_PURGE: {
                    if (state->callbacks.on_PurgeNow) {
                        std::string res = state->callbacks.on_PurgeNow();
                        state->data.last_action_status = res;
                        if (state->callbacks.on_PollTelemetry) {
                            state->data = state->callbacks.on_PollTelemetry();
                            if (!res.empty()) state->data.last_action_status = res;
                        }
                    }
                    break;
                }
                case ID_TRAY_REPORT: {
                    // F4.6: a hidden window holds data up to 30 s old, and the report must show the machine now.
                    PollTelemetryNow(hwnd, state);
                    ui::CopyReportAndNote(hwnd, state);
                    break;
                }
                case ID_TRAY_EXIT: {
                    PostMessageW(hwnd, WM_CLOSE, 0, 0); // E2.7: through the same exit notice as the window's X
                    break;
                }
                default:
                    break;
            }
            return 0;
        }

        case WM_HOTKEY: {
            // E2.7 "Algo va mal" from the keyboard: one restore at a time; a press queued behind a running one is dropped.
            if (wParam != ID_HOTKEY_PANIC || !state || !state->callbacks.on_RestoreAllDefaults) return 0;
            if (!state->panic_guard.TryBegin(std::chrono::steady_clock::now())) return 0;
            const std::string res = state->callbacks.on_RestoreAllDefaults();
            state->panic_guard.End(std::chrono::steady_clock::now());
            state->data.last_action_status = res;
            if (state->callbacks.on_NoteStatus) state->callbacks.on_NoteStatus(res);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_CLOSE: {
            // E2.7: closing does not undo anything, so with changes in force the window asks first (session/gui_flow.hpp).
            if (!state) break;
            if (state->callbacks.on_RemoteCloseQuery) { // F6.4c: the pipe GUI asks about the daemon, not about its own changes
                if (ui::ChoiceDialogOpen()) { // F3c: not silent; the open dialog comes to the front
                    ui::RaiseOpenChoiceDialog();
                    return 0;
                }
                const session::CloseMode mode = state->callbacks.on_RemoteCloseQuery() == session::remote::CloseDecision::GiveBackAndClose
                                                    ? session::CloseMode::GiveBackAndShutdown
                                                    : session::CloseMode::Keep;
                g_closing = true;
                // F3a: the close may wait seconds on the daemon; hide the window and its tray icon first so it never looks frozen.
                ShowWindow(hwnd, SW_HIDE);
                if (state->tray_registered) {
                    Shell_NotifyIconW(NIM_DELETE, &state->nid);
                    state->tray_registered = false;
                }
                if (state->callbacks.on_RemoteCloseRun) state->callbacks.on_RemoteCloseRun(mode, false);
                DestroyWindow(hwnd);
                return 0;
            }
            std::string question;
            const session::HistoryScreenModel history = state->callbacks.on_PollHistory ? state->callbacks.on_PollHistory() : session::HistoryScreenModel{};
            const session::CloseStep step = state->close_flow.OnClose(history, &question);
            if (step == session::CloseStep::Ignore) return 0;
            if (step == session::CloseStep::Close) {
                g_closing = true;
                DestroyWindow(hwnd);
                return 0;
            }
            std::wstring body; // an EDIT control breaks lines on CR LF
            for (wchar_t c : Utf8ToWide(question)) {
                if (c == L'\n') body += L'\r';
                body += c;
            }
            const int answer = ui::ShowChoiceDialog(hwnd, ui::text::kExitTitle, body,
                                                    {{ui::text::kExitRestore, 1, true, nullptr}, {ui::text::kExitKeep, 2, true, nullptr}, {ui::text::kExitCancel, 0, true, nullptr}}, 0);
            const session::CloseChoice choice = answer == 1 ? session::CloseChoice::RestoreAndClose
                                                : answer == 2 ? session::CloseChoice::KeepAndClose
                                                              : session::CloseChoice::Cancel;
            if (state->close_flow.OnChoice(choice, [&] {
                    if (state->callbacks.on_RestoreAllDefaults) state->callbacks.on_RestoreAllDefaults();
                })) {
                g_closing = true;
                DestroyWindow(hwnd);
            }
            return 0;
        }

        case WM_ACTIVATE: {
            if (LOWORD(wParam) != WA_INACTIVE) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_QUERYENDSESSION: {
            return TRUE;
        }

        case WM_ENDSESSION: {
            if (wParam == TRUE) {
                g_closing = true;
                ui::CancelOpenChoiceDialogs(); // F3b: their own message loops would otherwise outlive the window
                // Windows gives a few seconds: keep the changes (the daemon has its own way back when it stops).
                if (state && state->callbacks.on_RemoteCloseQuery && state->callbacks.on_RemoteCloseRun) state->callbacks.on_RemoteCloseRun(session::CloseMode::Keep, false);
                DestroyWindow(hwnd);
            }
            return 0;
        }

        case WM_DESTROY: {
            g_closing = true;
            if (state) {
                KillTimer(hwnd, TIMER_TELEMETRY_ID);
                KillTimer(hwnd, TIMER_PAD_ID);
                KillTimer(hwnd, TIMER_WAKE_ID);
                if (state->panic_registered) UnregisterHotKey(hwnd, ID_HOTKEY_PANIC);
                state->panic_registered = false;
                if (state->xinput) FreeLibrary(state->xinput);
                state->xinput = nullptr;
                state->xinput_get_state = nullptr;
                ui::ConfigViewDestroy(state);
                ui::ProgramsViewDestroy(state);
                ui::HomeViewDestroy(state);
                ui::MemoryViewDestroy(state);
                ui::SidebarViewDestroy(state);
                ui::GamesViewDestroy(state);
                ui::RequirementsViewDestroy(state);

                if (state->tray_registered) {
                    Shell_NotifyIconW(NIM_DELETE, &state->nid);
                    state->tray_registered = false;
                }

                if (state->hFontTitle)     DeleteObject(state->hFontTitle);
                if (state->hFontHeader)    DeleteObject(state->hFontHeader);
                if (state->hFontRegular)   DeleteObject(state->hFontRegular);
                if (state->hFontBold)      DeleteObject(state->hFontBold);
                if (state->hFontSmall)     DeleteObject(state->hFontSmall);
                if (state->hFontSmallBold) DeleteObject(state->hFontSmallBold);
                if (state->hFontMetric)    DeleteObject(state->hFontMetric);
            }
            PostQuitMessage(0);
            return 0;
        }

        default:
            break;
    }

    return DefWindowProcW(hwnd, uMsg, wParam, lParam);
}

} // namespace

void SelectTab(HWND hwnd, GuiWindowState* state, int tab) { HandleActionClick(hwnd, state, ID_TAB_0 + tab); }

int GuiWindow::RunGuiLoop(const GuiCallbacks& callbacks) {
    // The layout is drawn in fixed pixels, so the window asks Windows to scale it (crisp GDI text) instead of being
    // per-monitor aware, which left it tiny at 125 % and 150 %. Older Windows ignores the call and scales it anyway.
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        using SetProcessDpiAwarenessContextProc = BOOL (WINAPI *)(HANDLE);
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-function-type"
#endif
        auto pfnSetDpi = reinterpret_cast<SetProcessDpiAwarenessContextProc>(
            GetProcAddress(hUser32, "SetProcessDpiAwarenessContext"));
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
        if (pfnSetDpi) {
            pfnSetDpi(reinterpret_cast<HANDLE>(-5)); // DPI_AWARENESS_CONTEXT_UNAWARE_GDISCALED
        }
    }

    HINSTANCE hInstance = GetModuleHandleW(nullptr);
    const wchar_t* const CLASS_NAME = ui::kWindowClass;

    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(WNDCLASSEXW);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = DashboardWndProc;
    wc.cbClsExtra    = 0;
    wc.cbWndExtra    = 0;
    wc.hInstance     = hInstance;
    wc.hIcon         = LoadLargeAppIcon();
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszMenuName  = nullptr;
    wc.lpszClassName = CLASS_NAME;
    wc.hIconSm       = LoadSmallAppIcon();

    RegisterClassExW(&wc);

    // Wide 1120 x 740 window, centered, limited to the usable area (screen minus taskbar): at 175 % scale a 1080p screen is
    // about 1097 x 590 for this window, smaller than the design size.
    RECT rc = { 0, 0, kDesignClientWidth, kDesignClientHeight };
    DWORD dwStyle = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    AdjustWindowRect(&rc, dwStyle, FALSE);
    RECT work = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const session::WindowFit fit = session::FitWindowToWorkArea(
        {rc.right - rc.left, rc.bottom - rc.top, kMinTrackWidth, kMinTrackHeight, static_cast<int>(work.right - work.left), static_cast<int>(work.bottom - work.top)});
    const int winWidth = fit.width;
    const int winHeight = fit.height;
    const int posX = work.left + std::max<int>(0, (work.right - work.left - winWidth) / 2);
    const int posY = work.top + std::max<int>(0, (work.bottom - work.top - winHeight) / 2);

    GuiWindowState state;
    state.callbacks = callbacks;

    // WS_EX_COMPOSITED: Windows paints the window and all its controls off screen and shows them at once, so a scroll
    // never shows a frame where the background moved but the controls still hold their old pixels.
    HWND hwnd = CreateWindowExW(
        WS_EX_COMPOSITED,
        CLASS_NAME,
        ui::kWindowTitle,
        dwStyle,
        posX, posY, winWidth, winHeight,
        nullptr,
        nullptr,
        hInstance,
        &state
    );

    if (!hwnd) {
        UnregisterClassW(CLASS_NAME, hInstance);
        return -1;
    }
    const BOOL dark_title = TRUE; // DWMWA_USE_IMMERSIVE_DARK_MODE (20): the title bar follows the palette; ignored where unsupported
    DwmSetWindowAttribute(hwnd, 20, &dark_title, sizeof(dark_title));

    ui::SettingsViewRefresh(hwnd, &state);
    ui::SettingsViewShow(&state, false);
    ui::HomeViewRefresh(hwnd, &state);
    ui::HomeViewShow(&state, true);
    ui::MemoryViewRefresh(hwnd, &state);
    ui::MemoryViewShow(&state, false);
    ui::GamesViewRefresh(hwnd, &state);
    ui::GamesViewShow(&state, false);
    ui::HistoryViewRefresh(hwnd, &state);
    ui::HistoryViewShow(&state, false);
    ui::ConfigViewRefresh(hwnd, &state);
    ui::ConfigViewShow(&state, false);
    ui::ProgramsViewRefresh(hwnd, &state);
    ui::ProgramsViewShow(&state, false);
    ui::RequirementsViewRefresh(hwnd, &state);
    ui::RequirementsViewShow(&state, false);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    // E2.7 welcome: until the mark file exists; the mark is written once the person has seen it.
    if (callbacks.on_ShouldShowWelcome && callbacks.on_ShouldShowWelcome()) {
        ui::ShowChoiceDialog(hwnd, ui::text::kWelcomeTitle, ui::text::kWelcomeBody, {{ui::text::kWelcomeButton, 1, true, nullptr}}, 1);
        if (callbacks.on_MarkWelcomeSeen) callbacks.on_MarkWelcomeSeen();
    }

    // Standard message loop
    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        // Ctrl+1..8 jump to a tab from anywhere (the sidebar buttons are also reachable with Tab).
        if (msg.message == WM_KEYDOWN && session::TabOfDigit(static_cast<int>(msg.wParam)) >= 0 && (GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_MENU) & 0x8000) &&
            GetAncestor(msg.hwnd, GA_ROOT) == hwnd) {
            HandleActionClick(hwnd, &state, ID_TAB_0 + session::TabOfDigit(static_cast<int>(msg.wParam)));
            FocusFirstOfTab(hwnd, &state);
            continue;
        }
        // F4.2: IsDialogMessage answers Enter with IDOK (this window is not a dialog), so Enter presses the focused sidebar or Memoria button itself;
        // the arrows move between the sidebar entries. Space and Tab already work through the button class and IsDialogMessage.
        if (msg.message == WM_KEYDOWN && GetAncestor(msg.hwnd, GA_ROOT) == hwnd && !(GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_MENU) & 0x8000)) {
            if (ui::SidebarViewKey(&state, msg.hwnd, msg.wParam)) continue;
            if (msg.wParam == VK_RETURN && msg.hwnd && (msg.hwnd == g_status_daemon_btn || msg.hwnd == g_status_apu_btn)) {
                SendMessageW(msg.hwnd, BM_CLICK, 0, 0);
                continue;
            }
            const int fid = GetDlgCtrlID(msg.hwnd);
            if (msg.wParam == VK_RETURN && state.current_tab == 2 && ui::MemoryViewOwnsId(fid) && fid != ui::kMemGridId) {
                SendMessageW(msg.hwnd, BM_CLICK, 0, 0);
                continue;
            }
            if (state.current_tab == 2 && (msg.wParam == VK_NEXT || msg.wParam == VK_PRIOR)) {
                ScrollActiveView(hwnd, &state, msg.wParam == VK_NEXT ? 240 : -240);
                continue;
            }
        }
        // The read-only screens have no field to focus: Page Up/Down, Home and End (and the arrows on Tu equipo) scroll them.
        if (msg.message == WM_KEYDOWN && (state.current_tab == 0 || state.current_tab == 7 || state.current_tab == 8) && GetAncestor(msg.hwnd, GA_ROOT) == hwnd &&
            !(GetKeyState(VK_CONTROL) & 0x8000) && !(GetKeyState(VK_MENU) & 0x8000)) {
            int delta = 0;
            if (msg.wParam == VK_NEXT) delta = 240;
            else if (msg.wParam == VK_PRIOR) delta = -240;
            else if (msg.wParam == VK_HOME) delta = -100000;
            else if (msg.wParam == VK_END) delta = 100000;
            else if (state.current_tab == 7 && msg.wParam == VK_DOWN) delta = 40;
            else if (state.current_tab == 7 && msg.wParam == VK_UP) delta = -40;
            if (delta != 0) {
                ScrollActiveView(hwnd, &state, delta);
                continue;
            }
        }
        if (IsDialogMessageW(hwnd, &msg)) continue; // Tab, Shift+Tab, arrows and Space reach the native controls
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    UnregisterClassW(CLASS_NAME, hInstance);
    return static_cast<int>(msg.wParam);
}

} // namespace vegaflow
