// Win+Tab, Atrium's (winTabOverview): every window of the screen at once, as macOS's Mission Control shows them.
// One layer over the screen (under the bars, as the windows lie under them) starts as the screen itself: the
// desktop and each window live (DWM thumbnails) where they are. Then the windows glide apart into rows, each as
// large as all fit, while the desktop darkens behind them; minimized ones fade in among them (as they last
// looked). Each one's app icon and title sit under it. The pointer on a window lifts it and rings it; a click
// sends every window back to its place, the one chosen in front (a minimized one grows to its place and comes
// up under its picture, its own animation off), and the layer goes with the windows under it exactly as it
// showed them. Esc, Win+Tab again or a click on the desktop: all go back, nothing changed. Arrow keys, Tab and
// Enter choose too; a middle click or the title row's × closes a window. Windows' own Task View (its virtual
// desktops) stays a button away. A three-finger swipe up (touchpad) opens it as far as the fingers go, and down
// closes it so: let go past half (or with a flick), it goes on; else it goes back.
#pragma once

#include "icon_image.h"
#include "motion.h"
#include "ui/surface.h"
#include "ui/window_snapshot.h"
#include "ui/window_switcher.h"

#include <dwmapi.h>

#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace atrium {

class WindowOverview {
public:
    // `windows`: the windows to show, in Alt+Tab's order (most recently in front first). `icon(key, px)`.
    WindowOverview(HINSTANCE instance, std::function<std::vector<SwitchWindow>()> windows, std::function<IconImage(const std::wstring&, int)> icon);
    ~WindowOverview();
    WindowOverview(const WindowOverview&) = delete;
    WindowOverview& operator=(const WindowOverview&) = delete;

    void Toggle();       // Win+Tab: opens, or (open) all go back
    void Stop();         // given back to Windows: an open overview goes at once, nothing changed
    bool Open() const;   // shown and not on its way out
    // A swipe (touchpad): Grab opens it, at nothing spread yet (or takes an open one where it is); Drag spreads
    // the windows as far as the fingers went (0: at their places, 1: in their slots), `velocity` how fast they go
    // (spread a second); Release lets it go, on to open or all back, at the fingers' speed. Grab false: on its way
    // out, nothing to follow.
    bool Grab();
    void Drag(float spread, float velocity);
    void Release(bool open, float velocity);
    bool Grabbed() const { return grabbed_; }
    // overviewSpeed: how long the windows take to spread and to go back, against the usual (motion::SpeedPace).
    void SetSpeed(float pace) { pace_ = std::clamp(pace, 0.25f, 4.f); }
    // As the switcher's (WindowSwitcher::SetPictures, SetQuiet).
    void SetPictures(std::function<std::shared_ptr<const WindowPicture>(HWND)> pictures) { pictures_ = std::move(pictures); }
    void SetQuiet(std::function<void(HWND, bool)> quiet) { quiet_ = std::move(quiet); }
    std::function<HWND()> underBars;      // where the layer goes in the z-order (the bars stay over it)
    std::function<RECT(HMONITOR)> area;   // the part of a screen the windows spread in (the work area less the bars), px
    std::function<void()> taskView;       // Windows' own Task View, after the overview has gone

private:
    struct Tile {
        HWND window = nullptr;
        std::wstring key, title;
        IconImage icon, bigIcon; // the title row's; the one standing in for a picture
        int iconPx = 0, bigIconPx = 0;
        bool iconic = false;
        bool flies = false; // between its place and its slot (minimized: only the one chosen, back to its place)
        HTHUMBNAIL thumb = nullptr;
        RECT source{};                              // the window as it looks, in the thumbnail's px
        std::shared_ptr<const WindowPicture> still; // no live picture: the one last kept of it
        RECT place{};                               // its window's place (minimized: where it comes back to), px
        D2D1_RECT_F home{};                         // the same, DIP of the layer
        D2D1_RECT_F slot{}, slotFrom{};             // its place among the others, and the one it glides from (one went)
        double slotAt = 0;
        motion::Follow hover, close; // chosen (the pointer on it, or the keys); the pointer on its ×
        bool gone = false;           // closed: it fades out
        double goneAt = 0;
        D2D1_RECT_F shown{}, closeRect{}; // where it was last drawn, and its ×, DIP
        float opacity = 1;
        int z = 0;             // the order DWM draws its picture in (higher: in front)
        bool opaque = true;    // its window shows nothing through it (not a layered one)
        bool covered = false;  // wholly behind another's picture this frame: its own not asked for
        float titleW = -1;     // its title's width, DIP (measured once)
        float rest = 0;        // how far its ring has come in: none while it moves (kRingInMs)
    };
    struct Backdrop {
        HTHUMBNAIL thumb = nullptr;
        RECT source{}, dest{}; // px of the desktop window, of the layer
    };
    enum class Phase { Hidden, Open, Closing };

    void Show();
    void Back(HWND chosen, bool raise); // all go back: `chosen` comes up in front (none with `raise` false)
    void Land();                        // nearly back: the chosen window comes up in front under its picture
    void Raise();                       // Land's own part, from the message loop as the frame asks (kRaiseMessage)
    void Finish();                      // the layer goes
    void ReleaseQuietLate();
    void Register(); // the desktop's and the windows' DWM thumbnails, back to front
    void Unregister();
    void Spread(); // the slots
    D2D1_RECT_F Slot(const Tile& t, double now) const;
    void PushThumb(HTHUMBNAIL thumb, const Tile& t, D2D1_RECT_F r, float opacity) const;
    void Paint(Canvas& c);
    void DrawIcon(Canvas& c, Tile& t, D2D1_RECT_F r, float opacity, bool big = false);
    bool Message(UINT m, WPARAM w, LPARAM l, LRESULT& r);
    void Refresh(); // windows closed meanwhile go
    int TileAt(float x, float y) const; // DIP; -1 none
    void Select(int index);
    void Choose(int index);
    void CloseWindow(int index);

    Surface layer_;
    std::function<std::vector<SwitchWindow>()> windows_;
    std::function<IconImage(const std::wstring&, int)> icon_;
    std::function<std::shared_ptr<const WindowPicture>(HWND)> pictures_;
    std::function<void(HWND, bool)> quiet_;
    std::vector<Tile> tiles_;
    std::vector<Backdrop> desktop_; // the desktop behind the windows (darkening as they spread)
    Phase phase_ = Phase::Hidden;
    RECT screen_{};         // the layer, px (the screen it opened on)
    HWND front_ = nullptr;  // the window in front as it opened
    HWND chosen_ = nullptr; // comes up in front as the windows land
    bool raise_ = false;    // anything comes up at all (not when another window took the front)
    bool landed_ = false, revealed_ = false, readyFrame_ = false, registered_ = false, toTaskView_ = false, quietOn_ = false;
    bool ending_ = false;  // done: the layer goes from the message loop (never inside its own frame)
    bool raising_ = false; // landed: the chosen window comes up from the message loop (kRaiseMessage)
    HWND quietLate_ = nullptr; // a window that was not up yet as the layer went: its animations back later
    double landedAt_ = 0, upAt_ = -1;
    float pace_ = 1;      // SetSpeed
    float p_ = 0, v_ = 0; // how far the windows have spread (0: at their places, 1: in their slots), its speed
    bool grabbed_ = false; // the fingers have it: p_ is grabP_, no spring (once caught_ up with them)
    bool caught_ = false;
    float grabP_ = 0, grabV_ = 0; // where the fingers have it, how fast they go
    double grabAt_ = 0;           // when they were last reported
    double lastMs_ = 0;
    int hover_ = -1, selected_ = -1;
    bool hoverClose_ = false, hoverTaskView_ = false, pressed_ = false;
    motion::Follow taskViewHover_;
    D2D1_RECT_F taskViewButton_{}; // DIP
    std::unordered_map<HWND, double> asked_; // windows asked to close, when
};

} // namespace atrium
