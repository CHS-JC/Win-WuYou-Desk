// Four fingers sideways and three down on the touchpad, moved as macOS moves them: the screen follows the
// fingers, live (DWM pictures of the windows over the desktop's own picture), on a layer over the screen the
// pointer is on, under the bars (as the windows are).
//  - Sideways: Windows' virtual desktops side by side. The one shown goes as the next one comes in; past the
//    first or the last, the screen gives a little and springs back. Let go past half (or with a flick):
//    Windows switches (Ctrl+Win+arrow) under the layer, which goes once it has, showing what Windows then shows.
//  - Down: the desktop (Windows' own Show Desktop, Win+D). Each window slides off the screen, away from its
//    middle. Up again, while the desktop is still in front: they come back from there.
// Short of half, all goes back as it was and nothing is done.
#pragma once

#include "ui/surface.h"

#include <dwmapi.h>
#include <shobjidl.h>
#include <winrt/base.h>

#include <functional>
#include <initializer_list>
#include <vector>

namespace atrium {

// The keys pressed in turn and let go the other way round, marked as WuYou's (its own keyboard hooks let them by
// to Windows): Win+D, Ctrl+Win+arrow, Alt+Tab.
void SendShortcut(std::initializer_list<WORD> keys);

class DesktopGestures {
public:
    explicit DesktopGestures(HINSTANCE instance);
    ~DesktopGestures();
    DesktopGestures(const DesktopGestures&) = delete;
    DesktopGestures& operator=(const DesktopGestures&) = delete;

    std::function<HWND()> underBars; // where the layer goes in the z-order (the bars stay over it)

    // Sideways: the desktops beside this one come in as the fingers go.
    bool BeginDesktops();
    // Down (`show`): the windows go off the screen; up (`show` false, while the desktop is in front of them):
    // they come back.
    bool BeginShowDesktop(bool show);
    static bool DesktopShown(); // Show Desktop is on: the desktop is in front of the windows
    // How far the fingers went, 1 all the way: sideways, screens (+: toward the desktop on the right); up or
    // down, the way they began. `velocity`: how fast they go (progress a second).
    void Move(float progress, float velocity);
    // They lifted: on to the end (`commit`, where there is one) or back, at `velocity` (progress a second).
    void Release(bool commit, float velocity);
    void Stop(); // the layer goes at once
    bool Active() const { return mode_ != Mode::None; }

private:
    enum class Mode { None, Desktops, ShowDesktop };
    struct Tile {
        HWND window = nullptr;
        HTHUMBNAIL thumb = nullptr;
        RECT source{};        // the window as it looks, in its picture's px
        D2D1_RECT_F home{};   // its place, DIP of the layer
        D2D1_POINT_2F away{}; // show desktop: how far it goes to be off the screen, DIP
        D2D1_RECT_F shown{};  // where it is drawn now
        int side = 0;         // desktops: -1 the one to the left, 0 this one, 1 the one to the right
        bool here = false;    // desktops: written down as on this one (Windows hides it as it switches away)
        bool opaque = true;   // nothing shows through it (not a layered window)
        bool covered = false; // wholly behind another's picture: its own put away
    };
    // The desktop's own windows (the wallpaper, the icons, WuYou's widgets): one picture for each desktop shown.
    struct Backdrop {
        HTHUMBNAIL thumb = nullptr;
        RECT source{}, dest{}; // px of its window, of the layer
        int side = 0;
    };

    bool Open(Mode mode);
    void Register();
    void AddTile(HWND window, int side, bool here, size_t index);
    int SideOf(HWND window, bool& here) const; // desktops: which one it is on (-2: none of the three)
    float Shown() const;           // desktops: how far the screen has gone, the fingers' way past the ends
    void Paint(Canvas& c);
    bool Message(UINT m, WPARAM w, LPARAM l, LRESULT& result);
    bool Done(double now, bool moving); // released: whether the layer can go
    void ReleaseDesktops(bool commit, float velocity);
    void Send();                        // Windows asked to do it (unless it already has)
    bool Switched(bool whole) const;    // desktops: Windows shows the desktop switched to
    void Finish();
    void Unregister();

    Surface layer_;
    winrt::com_ptr<IVirtualDesktopManager> desktops_;
    std::vector<Tile> tiles_;
    std::vector<Backdrop> backdrops_;
    Mode mode_ = Mode::None;
    RECT screen_{};
    bool following_ = false, caught_ = false, registered_ = false, revealed_ = false, readyFrame_ = false, ending_ = false;
    bool showing_ = false;    // show desktop: the windows go (else they come back)
    bool sendPosted_ = false; // the keys go from the message loop
    float p_ = 0, v_ = 0, target_ = 0, grab_ = 0, start_ = 0; // desktops: screens gone; show desktop: how far off (1: gone)
    float grabV_ = 0;                                          // the fingers' speed, in p_ a second
    double grabAt_ = 0;                                        // when they were last reported
    double lastMs_ = 0, releasedAt_ = -1, sentAt_ = -1, switchedAt_ = -1;
    bool hasLeft_ = false, hasRight_ = false;
    GUID current_{}, left_{}, right_{}, to_{}; // this desktop, those beside it; the one switched to
    double toAt_ = -1;                         // when (a swipe again right after: from there)
};

} // namespace atrium
