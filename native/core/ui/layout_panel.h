// Which keyboard layout is on, while Explorer is closed (explorerMode off): Windows' own list, shown on Win+Space, is
// Explorer's. A small sheet of glass in the middle of the display lists the installed layouts, the one in use
// highlighted. It comes with a switch of the layout, follows further ones, and goes a moment after the last, not before
// the Windows key is let go. It takes no input.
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
    bool Show(KeyboardLayoutChoice choice, HMONITOR monitor);
    // The same with the one in use looked up, `layout` as GetKeyboardLayout has it.
    bool Show(DWORD layout, HMONITOR monitor);

private:
    static constexpr UINT_PTR kCloseTimer = 1;
    void Paint(Canvas& c);
    std::vector<KeyboardLayoutName> layouts_;
    size_t current_ = 0;
    Surface panel_;
};

} // namespace wuyou
