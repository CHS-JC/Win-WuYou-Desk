// Alt+Tab, Atrium's (SwitchKey, altTabSwitcher). The open windows, most recently used first, in a piece of
// glass in the middle of the screen: each one as it looks (a DWM thumbnail; minimized, as it last looked;
// with none from DWM, the picture the genie or Stage Manager kept of it) under its app's icon and title. The
// choice is a plate that glides from card to card; resting on one shows nothing (no peek): only letting Alt
// go switches. Then the chosen window's picture grows from its card to the window's place, the window comes
// to the front under it and the picture goes; a minimized one too (it comes up under its picture, Windows'
// own animation off), never out of the Dock. A quick Alt+Tab shows no glass: the window comes to the front at
// once, and the one that was in front fades away over it instead of vanishing; a minimized one grows into its
// place out of nothing.
#pragma once

#include "icon_image.h"
#include "motion.h"
#include "shell/switch_key.h"
#include "ui/surface.h"
#include "ui/switcher_layout.h"
#include "ui/window_snapshot.h"

#include <dwmapi.h>

#include <functional>
#include <memory>
#include <string>
#include <unordered_set>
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
    void Stop(); // Alt+Tab given back to Windows: an open switcher goes, nothing switched
    // A three-finger swipe sideways (touchpad), as Windows' own: switching begins with the glass at once and
    // stays on with no Alt held (`back`: from the last window); each step of the fingers chooses the next one
    // (or the one before); lifting them switches to the one chosen (`commit` false: nothing switched).
    void GestureBegin(bool back);
    void GestureStep(int by);
    void GestureEnd(bool commit);
    // The windows as Alt+Tab lists them, the one in front first, then those most recently in front (Win+Tab's
    // overview shows them in this order); `name` is each one's title.
    std::vector<SwitchWindow> Ordered();
    // A window's picture as it last looked, kept by the genie or Stage Manager: shown on its card when DWM
    // gives no live one (and flown from it). None: its app's icon.
    void SetPictures(std::function<std::shared_ptr<const WindowPicture>(HWND)> pictures) { pictures_ = std::move(pictures); }
    // `quiet(window, true)`: Windows' own animations off for a window this brings back from minimized (its picture
    // grows to its place, then the window comes up under it at once); `false`: back as they were.
    void SetQuiet(std::function<void(HWND, bool)> quiet) { quiet_ = std::move(quiet); }
    // switcherSpeed: how long the cards, the choice and the flight to the window take, against the usual
    // (motion::SpeedPace).
    void SetSpeed(float pace) { pace_ = std::clamp(pace, 0.25f, 4.f); }

private:
    struct Card {
        HWND window = nullptr;
        std::wstring key, title; // the window's title, else its app's name
        IconImage icon, bigIcon; // the title row's; the one standing in for a picture (as large as drawn)
        int bigIconPx = 0;
        bool iconic = false;
        HTHUMBNAIL thumb = nullptr;
        int tries = 0;          // DwmRegisterThumbnail attempts (again as the glass refreshes, a few times)
        RECT source{};          // the window as it looks, in the thumbnail's px
        RECT place{};           // where the window is, or comes back to if minimized, screen px
        float aspect = 1.6f;    // its width over its height there
        std::shared_ptr<const WindowPicture> still; // no live picture: the one last kept of it
        bool stillAsked = false;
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
        std::shared_ptr<const WindowPicture> still; // drawn instead when DWM gives no live picture
        RECT source{};
        D2D1_RECT_F from{}, to{}; // screen px
        bool grow = false, raised = false;
        bool fadeIn = false;  // comes out of nothing at its place (a quick switch to a minimized window)
        bool restore = false; // its window is minimized: it comes up under the picture, its animations off (quiet_)
        bool quiet = false;   // quiet_ was asked: given back as the flight ends
        bool ending = false;  // done: ends from the message loop (kEndMessage), never inside the layer's own frame
        bool landing = false; // Land asked of the message loop (kLandMessage)
        double start = 0, raisedAt = 0, upAt = -1; // upAt: its window seen in front under it (restore: seen up)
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
    void AttachPictures(); // live pictures (DWM thumbnails) on the cards, else the ones kept (pictures_)
    void CloseGlass(); // the glass goes; its pictures with it
    void Layout(); // the cards' places and the glass's (on the screen of the window in front)
    void Refresh(); // cards of windows gone (closed, Delete) go, the rest glide together
    void Paint(Canvas& c);
    bool UpdateThumbs(double now); // true: still coming
    float Appear(size_t index, double now) const; // how far card `index`'s picture has come, 0..1
    D2D1_RECT_F PictureRect(const Card& card, float k) const; // its picture on its card, content DIP, `k` its scale
    bool Message(UINT m, WPARAM w, LPARAM l, LRESULT& result);
    int CardAt(POINT content) const;
    std::vector<Card> Collect();

    void FlyFromCard(size_t index);
    void FadeOver(HWND front, HWND target);
    void ComeUp(HWND target); // a quick switch to a minimized window: it grows into its place out of nothing
    bool StartFlight(Flight f, RECT layer);
    void PaintFlight(Canvas& c);
    void EndFlight();
    void AskLand(Flight& f); // Land, from the message loop (never inside the layer's frame)
    void Land(Flight& f);    // the flight is over its window's place: the window comes up (to the front) under it
    void ReleaseQuietLate(); // quietLate_'s own animations back
    static void Raise(HWND window);

    Surface glass_, layer_;
    std::function<std::vector<SwitchWindow>()> windows_;
    std::function<IconImage(const std::wstring&, int)> icon_;
    std::function<std::shared_ptr<const WindowPicture>(HWND)> pictures_;
    std::function<void(HWND, bool)> quiet_;
    HWND quietLate_ = nullptr; // a cut-short flight's window: its own animations back once it is up (kQuietTimer)
    std::unordered_set<HWND> noThumbLogged_;
    std::vector<HWND> recent_; // most recently in front first
    std::vector<Card> cards_;
    size_t chosen_ = 0;
    HWND front_ = nullptr; // in front as switching began
    bool active_ = false, shown_ = false;
    bool held_ = false; // by the fingers (GestureBegin): Alt is not watched
    double readyAt_ = 0; // the glass is out: the pictures come
    double shownAt_ = 0; // the glass was shown (the pictures come a moment after, should onReady not come)
    struct Plate {
        float x = 0, y = 0, vx = 0, vy = 0, w = 0, h = 0;
        bool set = false;
    } plate_; // the choice, gliding from card to card
    double lastPaint_ = 0;
    float pace_ = 1; // SetSpeed
    POINT firstMouse_{};      // the pointer over the glass as it came: only a move away from it chooses
    bool mouseSeen_ = false, mouseMoved_ = false;
    D2D1_SIZE_F size_{};      // the glass, DIP
    RECT glassRect_{};        // the glass, screen px
    Flight flight_;
    RECT layerRect_{};
};

} // namespace atrium
