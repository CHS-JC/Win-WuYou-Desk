// A window's invisible borders: what its window rectangle (which it is placed by) has more than its frame (which is seen),
// each side as an offset.
//
// The two come from different places: the rectangle from Windows, at once; the frame from DWM, a moment later. Measured
// right after a window got another size, the "border" is all it has lost since, and the next size is as much too small: a
// window told to fill its place stood in the corner of it, as small as its app allows. So a border counts once the window
// stands still, and is remembered from then on; what cannot be a border never counts.
#pragma once

#include <windows.h>

namespace wuyou {

struct WindowBorder {
    static constexpr double kStillMs = 250;

    // `measured`: rectangle less frame. most: a side of the widest border there is, px.
    static bool Likely(const RECT& measured, LONG most)
    {
        return measured.left <= 1 && measured.left >= -most && measured.right >= -1 && measured.right <= most && measured.bottom >= -1 &&
               measured.bottom <= most && measured.top <= 1 && measured.top >= -most;
    }

    // One look at it, now. style: what its borders depend on. usual: as Windows gives them to a window of its kind.
    RECT Look(const RECT& window, const RECT& frame, UINT dpi, LONG_PTR style, LONG most, const RECT& usual, double now);
    // Without a look: it is minimized, say.
    RECT Known(UINT dpi, LONG_PTR style, const RECT& usual) const;

private:
    RECT window_{}, frame_{}, border_{};
    double since_ = 0;
    UINT dpi_ = 0; // of border_; 0: not known yet
    LONG_PTR style_ = 0;
};

// Where Windows keeps a minimized window, as small as an icon. On its way up from there it is still found there for a moment
// though it is no longer minimized: a size taken from it then, and asked for a moment later, leaves it as small as it gets.
inline bool IconPlace(const RECT& r) { return r.left <= -30000 && r.top <= -30000; }
bool UpRect(HWND window, RECT& rect);   // its rectangle; false: minimized, or not up yet
bool UpFrame(HWND window, RECT& frame); // its frame, the same

RECT BorderOf(HWND window);         // as it is up now
RECT OrdinaryBorderOf(HWND window); // as an ordinary window, also while it is minimized or maximized
void NoteBorder(HWND window);       // looked at in passing: known by the time it is needed

} // namespace wuyou
