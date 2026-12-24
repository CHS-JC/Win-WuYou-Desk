// What Windows leaves to its shell for windows and keys, done by WuYou while Explorer is closed (explorerMode off):
//   minimized windows  go out of sight; without a "task manager" window Windows leaves them as small title bars
//   dialogs            that come up half off the screen are moved onto it, as Explorer places them
//   shortcuts          Win+D, M, R, I, P, E, the arrows, and the screenshot keys: Windows' own capture does not come up
//                      without Explorer, WuYouFiles.exe takes the picture (rust/explorer/src/snip.rs). PrtSc lets a region
//                      be chosen, or takes the whole screen, as Windows' setting for the key says
//   media keys         volume, play, next, previous
// All of it ends with the object. The shortcuts are plain hot keys: one that another program has stays its own.
#pragma once

#include <windows.h>

#include <functional>
#include <vector>

namespace wuyou {

// Where Win + an arrow puts a window that is not maximized, on a display with the work area `work`: its left or right half.
RECT HalfOf(const RECT& work, bool left);
// `window` moved onto `work`, if it is no larger; unchanged otherwise.
RECT InsideOf(const RECT& window, const RECT& work);

// The shortcuts for windows as Stage Manager and the edge do them (ui/stage_host.h, ui/edge_dock.h). False: at once, as
// Windows does it.
struct WindowMoves {
    std::function<bool(HWND window, std::function<void()> release)> zoom, minimize; // about to be; `release` lets it
    std::function<bool(HWND window, const RECT& frame)> move;                       // it goes to that frame
    // Win+D: true if windows go; `open` keeps those that are to be minimized here. And back again.
    std::function<bool(std::vector<HWND>& open)> toDesktop;
    std::function<bool()> fromDesktop;
};
void SetWindowMoves(WindowMoves moves);

enum class Capture { Region, Screen, Window };
// A picture of the screen by WuYouFiles.exe, into the clipboard and Pictures\Screenshots.
bool TakeScreenshot(Capture what);

class ShellDuties {
public:
    explicit ShellDuties(HWND host);
    ~ShellDuties();
    ShellDuties(const ShellDuties&) = delete;
    ShellDuties& operator=(const ShellDuties&) = delete;

private:
    static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l);
    static void CALLBACK OnShown(HWINEVENTHOOK, DWORD event, HWND h, LONG object, LONG child, DWORD, DWORD);
    void OnHotKey(int id);
    bool OnAppCommand(int command);
    void ToggleDesktop(bool onlyMinimize);
    HWND window_ = nullptr;
    HWINEVENTHOOK shown_ = nullptr;
    UINT shellHook_ = 0;
    std::vector<int> keys_;
    std::vector<HWND> minimized_; // by Win+D, the front one first
};

} // namespace wuyou
