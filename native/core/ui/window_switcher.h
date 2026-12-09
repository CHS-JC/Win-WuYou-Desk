// Alt+Tab, Atrium's (SwitchKey, altTabSwitcher). The open windows, most recently used first, in a piece of
// glass in the middle of the screen: each one live (a DWM thumbnail) under its app's icon and title. The
// choice is a plate that glides from card to card; resting on one peeks at its window (windowPeek). Letting
// Alt go, the chosen window's picture flies from its card to the window's place, the window comes to the
// front under it and the picture goes; one minimized (or waiting in Stage Manager's strip) comes back as the
// Dock or the strip brings it. A quick Alt+Tab shows no glass: the window comes to the front at once, and
// the one that was in front fades away over it instead of vanishing.
#pragma once

#include "icon_image.h"
#include "motion.h"
#include "shell/switch_key.h"
#include "ui/surface.h"
#include "ui/switcher_layout.h"
#include "ui/window_peek.h"

#include <dwmapi.h>

#include <functional>
#include <string>
#include <vector>

namespace atrium {

struct SwitchWindow {
    HWND window = nullptr;
    std::wstring key;  // its app (TaskItem::key): its icon
    std::wstring name; // its app's name: the card's title for a window with none
};

class WindowSwitcher {
public:
    // `windows`: the windows Alt+Tab may switch to (the bar's, every app), in any order. `icon(key, px)`.
    WindowSwitcher(HINSTANCE instance, std::function<std::vector<SwitchWindow>()> windows, std::function<IconImage(const std::wstring&, int)> icon);
    ~WindowSwitcher();
    WindowSwitcher(const WindowSwitcher&) = delete;
    WindowSwitcher& operator=(const WindowSwitcher&) = delete;

    void Command(SwitchCommand command); // SwitchKey's, UI thread
    void Foreground(HWND window);        // a window came to the front: first in the order
    void SetPeek(bool on);
    void Stop(); // Alt+Tab given back to Windows: an open switcher goes, nothing switched

private:
    struct Card {
        HWND window = nullptr;
        std::wstring key, title; // the window's title, else its app's name
        IconImage icon;
        bool iconic = false;
        HTHUMBNAIL thumb = nullptr;
        RECT source{};          // the window as it looks, in the thumbnail's px
        D2D1_RECT_F rect{};     // where it goes, content DIP
        float x = 0, y = 0, vx = 0, vy = 0; // where it is (its top left gliding there as others go)
        RECT shown{};           // its picture's last place, screen px
        motion::Follow chosen;
    };
    // A picture on the layer over the screen: the chosen window's flying from its card to its place (grow), or
    // the window that was in front fading over the one that comes (a quick switch).
    struct Flight {
        HWND picture = nullptr; // whose picture
        HWND raise = nullptr;   // the window that comes to the front
        HTHUMBNAIL thumb = nullptr;
        RECT source{};
        D2D1_RECT_F from{}, to{}; // screen px
        bool grow = false, raised = false;
        double start = 0, raisedAt = 0;
        int frames = 0;
    };

    void Begin(bool back);
    void Step(int by);
    void Across(int rows);
    void Choose(size_t index);
    void Commit();
    void Cancel();
    void CloseChosen();
    void ShowGlass();
    void CloseGlass(); // the glass goes; its pictures with it
    void Layout(); // the cards' places and the glass's (on the screen of the window in front)
    void Refresh(); // cards of windows gone (closed, Delete) go, the rest glide together
    void Paint(Canvas& c);
    bool UpdateThumbs(double now); // true: still coming
    bool Message(UINT m, WPARAM w, LPARAM l, LRESULT& result);
    int CardAt(POINT content) const;
    std::vector<Card> Collect();

    void FlyFromCard(size_t index);
    void FadeOver(HWND front, HWND target);
    bool StartFlight(Flight f, RECT layer);
    void PaintFlight(Canvas& c);
    void EndFlight();
    static void Raise(HWND window);

    Surface glass_, layer_;
    WindowPeek peek_;
    std::function<std::vector<SwitchWindow>()> windows_;
    std::function<IconImage(const std::wstring&, int)> icon_;
    std::vector<HWND> recent_; // most recently in front first
    std::vector<Card> cards_;
    size_t chosen_ = 0;
    HWND front_ = nullptr; // in front as switching began
    bool active_ = false, shown_ = false, peekOn_ = true;
    double readyAt_ = 0; // the glass is out: the pictures come
    struct Plate {
        float x = 0, y = 0, vx = 0, vy = 0, w = 0, h = 0;
        bool set = false;
    } plate_; // the choice, gliding from card to card
    double lastPaint_ = 0;
    POINT firstMouse_{};      // the pointer over the glass as it came: only a move away from it chooses
    bool mouseSeen_ = false, mouseMoved_ = false;
    D2D1_SIZE_F size_{};      // the glass, DIP
    RECT glassRect_{};        // the glass, screen px
    Flight flight_;
    bool hidePeek_ = false; // the flight's picture is over its window's place: the peek may go
    RECT layerRect_{};
};

} // namespace atrium
