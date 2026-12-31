// The strips WuYou's own bars keep of the screen while Explorer, which keeps them otherwise, is closed (explorerMode
// off). The same questions as SHAppBarMessage's, answered here: the bars ask as ever (TryAppBarMessage), and the work
// area of the displays follows. Windows' setting for that lasts no longer than the session, and Explorer sets its own
// as it starts.
#pragma once

#include <windows.h>
#include <shellapi.h>

#include <vector>

namespace wuyou {

// Which strip belongs to whom, on displays given by their bounds; no window is asked.
class AppBarTable {
public:
    struct Entry {
        HWND window = nullptr;
        UINT notice = 0; // its callback message
        UINT edge = 0;
        RECT strip{}; // empty: it has asked for none yet
    };

    bool Add(HWND window, UINT notice); // false: it is there already
    bool Remove(HWND window);
    // `wanted` on the display with `bounds`, moved inwards past the strips that came first at its edge; along the edge,
    // one at the left or right leaves the top and the bottom to theirs.
    RECT Query(HWND window, UINT edge, RECT wanted, const RECT& bounds) const;
    bool Set(HWND window, UINT edge, const RECT& strip); // false: no such window, or as it was
    // What the strips leave of the display with `bounds`.
    RECT Free(const RECT& bounds) const;
    const std::vector<Entry>& Entries() const { return entries_; }

private:
    std::vector<Entry> entries_; // in the order they came
};

// From now on WuYou answers for its own bars, `host` standing for the taskbar; no strip is kept yet.
void HoldAppBars(HWND host);
// Explorer's again. `whole`: it is not there yet, and the displays are whole until it says otherwise.
void ReleaseAppBars(bool whole);
// A maximized window whose visible frame is not the work area it lies on. `shrink`: also one that reaches past it.
bool MisfitsWorkArea(const RECT& frame, const RECT& work, const RECT& bounds, bool shrink);
// Windows maximized before the work area changed keep their old size: not every app lays itself out again. Each is laid
// over its work area, its invisible borders outside it as Windows places a maximized window.
void RefitMaximized(bool shrink);
// The work areas once more, should Windows have set its own (a display came or changed).
void RenewWorkAreas();
// Explorer there, it counts the strips, and gives the work area that comes of them in steps, the last ones up to a second
// late. `work`, which it ends with: set at once, for all windows. Nothing to do where WuYou counts them itself.
void SettleWorkArea(HMONITOR monitor, const RECT& work);
// ABM_NEW, ABM_REMOVE, ABM_QUERYPOS and ABM_SETPOS while HoldAppBars is on. False: not one of these.
bool AnswerAppBar(DWORD message, APPBARDATA& abd, UINT_PTR& out);

// Several strips asked for at once: while one of these lives, the work areas wait, and follow in one step as the last goes.
// With Explorer there it is asked for all of them in one go (AsideTogether).
class AppBarsTogether {
public:
    AppBarsTogether();
    ~AppBarsTogether();
    AppBarsTogether(const AppBarsTogether&) = delete;
    AppBarsTogether& operator=(const AppBarsTogether&) = delete;
};

} // namespace wuyou
