// Which keyboard layout is on, while Explorer is closed (explorerMode off): Windows' own list, shown on Win+Space, is
// Explorer's. A small sheet of glass lists the installed layouts, the one in use highlighted. It stands where the input
// method's bubble stands without a caret (ime_bubble_model.h), at the bottom of the display just above the bar, and comes
// out of the screen's edge as that does. It comes with a switch of the layout, and the highlight glides from the one
// before to the new one; further switches turn it round on its way. It goes a moment after the last, not before the
// Windows key is let go. It takes no input.
#pragma once

#include "shell/keyboard_layouts.h"
#include "ui/surface.h"

#include <windows.h>

#include <vector>

namespace wuyou {

class LayoutPanel {
public:
    explicit LayoutPanel(HINSTANCE instance);

    // False: there is only one, or none of them is in use; nothing is shown.
    // `area`: the part of the display the bars leave free.
    bool Show(KeyboardLayoutChoice choice, HMONITOR monitor, RECT area);
    // The same with the one in use looked up, `layout` as GetKeyboardLayout has it.
    bool Show(DWORD layout, HMONITOR monitor, RECT area);

private:
    static constexpr UINT_PTR kCloseTimer = 1;
    void Paint(Canvas& c);
    std::vector<KeyboardLayoutName> layouts_;
    size_t current_ = 0;
    size_t first_ = 0;               // of all, the one in the top row
    float at_ = 0, speed_ = 0;       // where the highlight is, in rows, and how fast it moves
    double lastMs_ = 0;              // the frame before; 0: none yet
    Surface panel_;
};

} // namespace wuyou
