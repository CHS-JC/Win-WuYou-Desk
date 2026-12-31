// The windows behind an icon of Work&Flow's strip, spread side by side: a click on the icon, and they slide apart out of the
// card on a piece of the bars' glass beside it, each with its picture and its title. A click on one (or the arrow keys and
// Enter) brings it to the stage; dragged out, it is carried as a card is, onto the stage beside the windows there or onto
// another card. A click anywhere else, Esc or the icon again puts them back.
#pragma once

#include "motion.h"
#include "ui/stage_fan_layout.h"
#include "ui/surface.h"
#include "ui/window_snapshot.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace wuyou {

class StageFan {
public:
    struct Item {
        HWND window = nullptr;
        std::wstring title;
        std::shared_ptr<const WindowPicture> picture;
        std::wstring key; // the picture's
        IconImage icon;
        std::wstring iconKey;
    };

    explicit StageFan(HINSTANCE instance);
    StageFan(const StageFan&) = delete;
    StageFan& operator=(const StageFan&) = delete;

    // Beside the strip at an edge of `area` (screen px; onRight: at its right one), at the height of `from`, the icon.
    void Open(std::vector<Item> items, POINT from, const RECT& area, bool onRight);
    void Close();
    bool Visible() const { return surface_.Visible(); }
    bool Whole() const; // every window of it is still there
    // One was chosen; `picture`: where it is seen, screen px. add: with Shift, beside the windows on the stage.
    std::function<void(HWND window, const RECT& picture, bool add)> onPick;
    // One is dragged out (false: it cannot be). The others go; this keeps the mouse for it and tells of it, until onCarry says
    // that it was let go (false): moved, let go, or (any other message) taken away.
    std::function<bool(HWND window, const RECT& picture)> onDrag;
    std::function<bool(UINT m, WPARAM w)> onCarry;
    bool Carrying() const { return carried_; }
    void Leave() { before_ = nullptr; } // another window gets the keyboard as this closes
    HWND Hwnd() const { return surface_.Hwnd(); }

private:
    void Paint(Canvas& c);
    bool Message(UINT m, WPARAM w, LPARAM l);
    bool Key(WPARAM key);
    int CardAt(POINT pt) const;
    void Choose(int index);
    bool Drag(WPARAM w, POINT pt);
    void Carry(UINT m, WPARAM w);
    RECT PictureAt(size_t index) const; // screen px

    Surface surface_;
    std::vector<Item> items_;
    StageFanLayout layout_;
    std::vector<motion::Follow> light_, dim_;
    bool onRight_ = false;
    bool tracking_ = false;
    int hover_ = -1, pressed_ = -1, sel_ = -1; // sel_: by the keys
    HWND before_ = nullptr;                    // had the keyboard until it opened
    HWND gone_ = nullptr;                      // chosen: its picture flies already
    bool carried_ = false;                     // one of them is dragged: the window is unseen
    POINT pressAt_{};
    double openAt_ = 0;                        // the glass is there: they set off (0: not yet)
};

} // namespace wuyou
