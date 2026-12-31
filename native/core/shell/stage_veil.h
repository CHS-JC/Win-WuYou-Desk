// A window of another app unseen for a moment while it stays up: it takes its new size, or comes back from being
// minimized, and draws itself anew, while its picture is seen on its way (ui/stage_slide.cpp). Seen doing it, its
// frame ran ahead of what is in it, with empty strips where the app had not drawn yet.
//
// Its opacity is 0 meanwhile (a layered window). Marked with a property, so that one left so (WuYou ended in that
// moment) is given back at the next start. For worker threads: the app may take a moment to answer.
#pragma once

#include <windows.h>

namespace wuyou::stage_veil {

// Unseen is On. Busy: it did not answer in time, asked again a frame later it may. Never: hung, not ours to change
// (elevated, our own), or it has a transparency of its own.
enum class Said { On, Busy, Never };
Said Try(HWND window);
inline bool On(HWND window) { return Try(window) == Said::On; }
bool Is(HWND window);
void Alpha(HWND window, BYTE alpha); // on its way back: 255 is seen whole
void Off(HWND window);               // as it was before On()
void Sweep();                        // all that are marked

} // namespace wuyou::stage_veil
