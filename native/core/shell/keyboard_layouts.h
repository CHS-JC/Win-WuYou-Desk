// The installed keyboard layouts and input methods by name, and going to the next one (Win+Space). While Explorer is
// closed WuYou does the latter itself: the switcher behind that shortcut is Explorer's.
#pragma once

#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace wuyou {

struct KeyboardLayoutName {
    DWORD layout = 0;      // GetKeyboardLayout's low 32 bits
    std::wstring tag;      // DE, EN; the script's own sign for Chinese, Japanese and Korean
    std::wstring language; // in the language of Windows
    std::wstring keyboard; // "German", "US"; empty where Windows has no name for it
    // Chinese, Japanese, Korean: several input methods can share one layout.
    bool method = false;
    GUID service{}, profile{};
};

std::vector<KeyboardLayoutName> InstalledKeyboardLayouts();
// Which of `all` is in use with `layout` on; all.size() if none.
size_t CurrentKeyboardLayout(const std::vector<KeyboardLayoutName>& all, DWORD layout);
// The one after (`back`: before) `current` of `count`, round the ends.
size_t NextKeyboardLayout(size_t current, size_t count, bool back);

struct KeyboardLayoutChoice {
    std::vector<KeyboardLayoutName> all;
    size_t current = 0;
    size_t before = SIZE_MAX; // the one it comes from; SIZE_MAX: not known
};

// Win+Space: the window in front is asked to take the next layout, once more if it did not.
class LayoutSwitch {
public:
    static constexpr UINT kSettleMs = 250; // Settle is due that long after Next and each Again

    // The layouts with the one asked for. None: there is nothing to switch to, or no window to ask.
    std::optional<KeyboardLayoutChoice> Next(bool back);
    enum class Outcome { Done, Again, Kept };
    // Whether the window took it. Kept: it stays with its own.
    Outcome Settle();
    // Asked, the answer still to come: what is read of the layout meanwhile may be of before.
    bool Pending() const { return window_ != nullptr; }

private:
    HWND window_ = nullptr; // the one in front as it was asked
    KeyboardLayoutName wanted_;
    bool again_ = false;
};

// Where Windows keeps the layout's name: the key under Keyboard Layouts. With a high word of 0xFnnn it is the one whose
// "Layout Id" is nnn, which is not part of this name: empty then.
std::wstring KeyboardLayoutKey(DWORD layout);

} // namespace wuyou
