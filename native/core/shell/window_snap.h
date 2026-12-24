// Windows' own splitting of the screen (half of it for a window dragged to an edge, the bar at the top, the keys Win+arrow)
// is off while Stage Manager is on: the same gesture docks a window there, or puts it beside others.
//
// It is switched off for this session only, nothing of the user's settings is written; what they say is what comes back.
// snap.txt in the data directory says that it is off, for the guard and the next start, should WuYou end without a word.
#pragma once

#include <windows.h>

namespace wuyou::window_snap {

void Hold(bool off);                // Stage Manager is on, or not
void Look();                        // now and then while it is on
void Drag(HWND window, bool start); // the user takes hold of a window, or lets go of it
void UndoLeftover();                // a WuYou that ended left it off

// Whether Windows may arrange windows at this moment. Without it a maximized window cannot be dragged off the top of the
// screen: while one is seen it may (docking at the edges stays off), until that one is loose.
inline bool Allowed(bool dragging, bool draggedMaximized, bool maximizedSeen) { return dragging ? draggedMaximized : maximizedSeen; }

} // namespace wuyou::window_snap
