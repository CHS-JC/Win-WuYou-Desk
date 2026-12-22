// The installed keyboard layouts by name, in Windows' order of switching (Win+Space).
#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace wuyou {

struct KeyboardLayoutName {
    DWORD layout = 0;      // GetKeyboardLayout's low 32 bits
    std::wstring tag;      // DE, EN; the script's own sign for Chinese, Japanese and Korean
    std::wstring language; // in the language of Windows
    std::wstring keyboard; // "German", "US"; empty where Windows has no name for it
};

std::vector<KeyboardLayoutName> InstalledKeyboardLayouts();

// Where Windows keeps the layout's name: the key under Keyboard Layouts. With a high word of 0xFnnn it is the one whose
// "Layout Id" is nnn, which is not part of this name: empty then.
std::wstring KeyboardLayoutKey(DWORD layout);

} // namespace wuyou
