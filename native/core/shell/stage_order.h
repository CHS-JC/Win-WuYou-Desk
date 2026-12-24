// Which window lies over which, where WuYou's own desktop stands in for Explorer's (shell/shell_stand_in.h).
//
// Windows keeps the shell's desktop under every window for good; ours is an ordinary window at the bottom. A window
// that is minimized goes to the very bottom, under it, and one brought back without being activated stays where it lies
// there: up, but behind the wallpaper. Only the one activated was seen of a set that came back.
#pragma once

#include <windows.h>

#include <vector>

namespace wuyou::stage_order {

// Our desktop to the bottom again if a window lies under it. True: one did.
bool SinkDesktop();

// `others` right behind `front`, in their order (the front one first), without activating any.
void Behind(HWND front, const std::vector<HWND>& others);

// Whether a window of this kind, lying under the desktop, is one the user would miss.
inline bool Missed(bool visible, bool iconic, bool cloaked, bool desktopClass, bool empty) { return visible && !iconic && !cloaked && !desktopClass && !empty; }

} // namespace wuyou::stage_order
