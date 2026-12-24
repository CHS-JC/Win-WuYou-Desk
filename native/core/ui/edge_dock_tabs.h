// The apps docked at one edge of the screen (ui/edge_dock.h), beside the one that is out: their icons. A click, or the
// wheel over them, brings another one in its place.
#pragma once

#include "icon_image.h"
#include "motion.h"
#include "ui/edge_dock_rules.h"
#include "ui/surface.h"

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace wuyou {

class EdgeDockTabs {
public:
    struct Tab {
        HWND window = nullptr;
        std::wstring key;
        bool operator==(const Tab&) const = default;
    };

    explicit EdgeDockTabs(HINSTANCE instance);
    // out: the frame of the window that is out, in `free`; current: its tab.
    void Show(const std::vector<Tab>& tabs, HWND current, const RECT& out, const RECT& free, bool right);
    void Hide();
    bool Shown() const { return shown_; }
    HWND At(POINT screen) const; // the tab there
    bool Over(POINT screen) const { return shown_ && PtInRect(&place_, screen); }

    std::function<IconImage(const std::wstring& key, int px)> icon;
    std::function<void(HWND)> pick;

private:
    struct Look {
        motion::Follow hot, on;
    };

    void Paint(Canvas& c);
    bool Message(UINT m, WPARAM w, LPARAM l, LRESULT& result);

    Surface surface_;
    std::vector<Tab> tabs_;
    std::vector<Look> looks_;
    HWND current_ = nullptr;
    RECT place_{};
    int hot_ = -1, pressed_ = -1, wheel_ = 0;
    bool shown_ = false, tracking_ = false;
};

} // namespace wuyou
