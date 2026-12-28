// Whose window is this? Some apps leave a part of their work to a program of their own (a messenger's viewer, its mini
// programs): a window of that belongs over the window it was opened from, as one of the app itself.
#pragma once

#include <windows.h>

#include <span>
#include <string_view>

namespace wuyou {

// Both programs name the same company as their maker. Windows' own start any other program, and are made by the one who makes
// Office and Edge as well: they do not count.
bool SameMaker(std::wstring_view one, std::wstring_view other);

bool SameProgramWindow(HWND one, HWND other); // the same program file

// The one of `windows` whose program has started that of `window`, itself or through others, both from the same maker.
HWND OpenedFrom(HWND window, std::span<const HWND> windows);

} // namespace wuyou
