// A window of another app put beside the screens for a moment, but for a corner of a few px, while what it shows is drawn
// where the user sees it (ui/stage_glide.h, Aside). Where it belongs is kept on the window itself, so that one left there
// (WuYou ended in that moment) is put back: by the guard process at once, else at the next start.
#pragma once

#include <windows.h>

#include <cstdint>

namespace wuyou::stage_aside {

// A window rectangle in the one value a window's property holds: whole px, as far as any screen goes.
inline uint64_t Pack(const RECT& r)
{
    const auto part = [](LONG v) { return uint64_t(uint16_t(int16_t(v))); };
    return part(r.left) | part(r.top) << 16 | part(r.right) << 32 | part(r.bottom) << 48;
}

inline RECT Unpack(uint64_t v)
{
    const auto part = [](uint64_t x) { return LONG(int16_t(uint16_t(x & 0xFFFF))); };
    return RECT{part(v), part(v >> 16), part(v >> 32), part(v >> 48)};
}

inline bool Packs(const RECT& r)
{
    const RECT back = Unpack(Pack(r));
    return back.left == r.left && back.top == r.top && back.right == r.right && back.bottom == r.bottom && r.right > r.left && r.bottom > r.top;
}

bool Mark(HWND window, const RECT& home); // its window rectangle where it belongs
void Unmark(HWND window);
bool Is(HWND window);
// Back to where it belongs, and no longer marked. zoomed: it was maximized as it was put aside. Minimized or maximized
// meanwhile, that is where it goes once it is an ordinary window again.
void Put(HWND window, bool zoomed);
// Minimized, maximized or restored while it was there, a last order to go beside the screens can still reach it after that.
// normal: its place as an ordinary window, on the screen. Settled: all is as it should be; Settle puts it right.
RECT NormalOf(HWND window);
bool Settled(HWND window, const RECT& normal);
void Settle(HWND window, const RECT& normal);
void FitMaximized(HWND window, const RECT& on); // maximized, but not to be seen: over the work area of the screen `on` is on
// A dialog it opened in that moment, centred on it there: into the middle of where it is now.
void PutOwned(HWND window, const RECT& beside, const RECT& home);
void Sweep(); // all that are marked

} // namespace wuyou::stage_aside
