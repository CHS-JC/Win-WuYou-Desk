// What the genie effect's two parts share (genie_minimize.cpp: when a window pours; genie_flights.cpp: its
// way into the icon and back): what they ask of other apps' windows, and the messages between them.
#pragma once

#include "icon_image.h"
#include "shell/task_rules.h"
#include "ui/window_snapshot.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <string_view>

namespace wuyou {

// The shell's own windows, tooltips and helpers, which never pour.
inline bool IsProtectedGenieWindowClass(std::wstring_view className)
{
    if (className.empty() || IsSystemHelperWindowClass(className))
        return true;
    constexpr std::array<const wchar_t*, 8> kProtected = {
        L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"Progman", L"WorkerW", L"Windows.UI.Core.CoreWindow", L"tooltips_class32", L"SysShadow", L"#32768",
    };
    return std::ranges::any_of(kProtected, [className](const wchar_t* name) { return className == name; });
}

// Style/taskbar eligibility for Genie minimize: accepts standard captioned windows, frameless
// minimizable/resizable app windows (e.g. Qt/WPS), and owned WS_EX_APPWINDOW windows (e.g. WeCom),
// while rejecting tool windows, child windows, click-through overlays, and popups without taskbar identity.
inline bool IsMinimizableWindowCandidate(LONG_PTR style, LONG_PTR exStyle, bool hasOwner, LONG width, LONG height)
{
    if ((style & WS_CHILD) != 0 || (exStyle & WS_EX_TOOLWINDOW) != 0)
        return false;
    if (!IsTaskbarWindowCandidate(style, exStyle, hasOwner, false, width, height))
        return false;
    const bool hasCaption = (style & WS_CAPTION) == WS_CAPTION;
    const bool hasMinBox = (style & WS_MINIMIZEBOX) != 0;
    const bool isAppWindow = (exStyle & WS_EX_APPWINDOW) != 0;
    const bool isResizableApp = (style & WS_THICKFRAME) != 0 && (exStyle & WS_EX_TOPMOST) == 0;
    return hasCaption || hasMinBox || isAppWindow || isResizableApp;
}

// The picture asked for as the bar minimizes a window did not come: the window goes down without waiting on.
inline bool ShouldRunPendingOnSnapshotFailure(HWND completedWindow, HWND pendingWindow, uint64_t completedRequestId, uint64_t pendingRequestId, bool ok)
{
    return !ok && completedWindow != nullptr && completedWindow == pendingWindow && pendingRequestId != 0 && completedRequestId == pendingRequestId;
}

// An app's own window that can go down: live, on the screen, not the shell's (IsProtectedGenieWindowClass)
// and of a style that minimizes (IsMinimizableWindowCandidate).
bool IsGenieMinimizableWindow(HWND hwnd);

} // namespace wuyou

namespace wuyou::genie {

inline constexpr UINT WM_GENIE_RESTORE = WM_APP + 0x5F;
inline constexpr UINT_PTR kIdleTimer = 0x4752; // the layer goes once nothing has poured for kIdleMs
inline constexpr UINT kIdleMs = 4000;
inline constexpr double kDrawnProbeMs = 40; // a restored window still blank is looked at again this much later

// Round `frame`'s caption buttons, screen px: the buttons themselves, and a band about them (the pointer near).
struct CaptionZone {
    RECT buttons{}, band{};
};
CaptionZone CaptionZoneOf(HWND window, const RECT& frame);

bool QueryTransitionsDisabled(HWND h, BOOL& disabled);
void SetTransitionsDisabled(HWND h, bool disabled);

// Snapped to a half or a quarter of the screen: Win+Down moves it on there, it does not minimize it.
bool IsSnapped(HWND h);

// The user pressed a key or the mouse since `tick`.
bool UsedSince(ULONGLONG tick);
bool IsWindowCloaked(HWND h);
// The frame Windows puts round an app from the Store: its title bar and its buttons are drawn, and clicked, in another process.
bool StoreFrame(HWND h);
// Nothing of it is on the screen any more: closed, hidden, cloaked, or minimized and already moved away. Windows
// announces a minimize (EVENT_SYSTEM_MINIMIZESTART) before that, and some apps take a few frames to get there.
bool OffScreen(HWND h);
RECT Frame(HWND h);
RECT MonitorRect(const RECT& r);

// The large picture at the window's monitor resolution (1:1 for a 4K window), never below the old 1600 px;
// sharp, 1:1 up to an 8K screen.
int LargePictureMax(HWND h, bool sharp);

// What `window` says is at `pt` (screen px): HTMINBUTTON for its minimize button, as Windows draws it and as
// browsers, UWP and WinUI apps draw theirs; HTCLIENT where an app draws its own. Never more than a moment.
// Where it names no caption button, the window of its own at the point is asked too: a title bar that is a
// window of its own over the frame (WinUI's, as in File Explorer) answers for its buttons there.
int CaptionHit(HWND window, POINT pt);

// A press or release on the window itself, or on a window of its own over it (a title bar of its own): one on
// another window over it there (a notification card) is not its button's.
bool PressedOn(HWND window, POINT pt);

// `pt` (screen px) inside `button`, a caption button given in px from the top right of `probed`, the frame it
// was found at: the window `frame` now, of the same size (moved since: the button with it).
bool InButton(const RECT& button, const RECT& probed, const RECT& frame, POINT pt);
bool SameSize(const RECT& a, const RECT& b);

// A window covering its whole monitor (fullscreen video, presentations): no layer is laid over it ahead of time.
// A maximized window is not one of them: with Windows' taskbar hidden it covers its monitor too, and the
// windows people minimize most (an editor, a browser) are maximized; unprepared, their first frame came late.
bool FullscreenLike(HWND window, const RECT& frame);

// Where a minimized window comes back to, screen px, as its picture would show it: its restored place less
// the resize borders it does not draw, or its monitor's work area if it comes back maximized. (Its placement
// is in workspace coordinates: off by the work area's corner where a bar sits at the top or left.)
RECT ComebackFrame(HWND h, bool& maximized);

// A stand-in for a window with no picture of it: a plain panel `frame`'s shape with `icon` in the middle,
// drawn at most kStandInPx across (the GPU stretches it to the frame).
std::shared_ptr<const WindowPicture> StandInPicture(const RECT& frame, const IconImage& icon, float corner, float g);

inline bool Minimizable(HWND h) { return IsGenieMinimizableWindow(h); }

} // namespace wuyou::genie
