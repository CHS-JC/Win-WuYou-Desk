// Calls that wait for other programs: Explorer that counts the strips at the screen's edges, every app whose maximized
// window Windows fits into a new work area. Made on the thread that draws, they held an animation for as long as those took
// (measured: 300 ms to a second). While one is under way they are made on a thread beside it, and its frames go on.
#pragma once

#include "clock.h"

#include <windows.h>

#include <functional>

namespace wuyou {

// The window whose frames (`message`, posted to it) go on during a PatientCall; null: none. From the thread that draws.
void PatientFrames(HWND window, UINT message);
// Makes the call and returns once it is done. Without frames to go on with, or from another thread: at once, here.
// False: it was given up, done or not (Windows, or an app it waits for, did not answer in seconds): this thread never hangs on
// it. It may still be going on then, so it owns all it touches. No lock is held round it: a frame, or what another program
// sends meanwhile, can come back to where the call was made.
bool PatientCall(const wchar_t* what, std::function<void()> call);

// One is under way: what it is to bring about has not come yet.
bool PatientCallUnderWay();

// First thing in a WINEVENTPROC (`self`) of the thread that draws: true if one is under way, and the event comes again after it,
// from the message loop. Looking for frames lets events in too, and what they set off (a bar that comes back, a card for a
// minimized window) asked for the strips at the screen's edges while those were being changed: WuYou crashed.
bool HoldWinEvent(WINEVENTPROC self, HWINEVENTHOOK hook, DWORD event, HWND window, LONG object, LONG child, DWORD thread, DWORD time);

// Says so in the log where something took this thread longer than a frame or two.
class Took {
public:
    explicit Took(const wchar_t* what) : what_(what), from_(ClockMs()) {}
    ~Took();
    Took(const Took&) = delete;
    Took& operator=(const Took&) = delete;

private:
    const wchar_t* what_;
    double from_;
};

// In a window's procedure: says so where a message another thread sent (answered inside GetMessage, unseen by the loop's own
// watch) held this one for several frames.
class SentHere {
public:
    explicit SentHere(UINT message) : message_(message), from_(InSendMessageEx(nullptr) & (ISMEX_SEND | ISMEX_NOTIFY | ISMEX_CALLBACK) ? ClockMs() : 0) {}
    ~SentHere();
    SentHere(const SentHere&) = delete;
    SentHere& operator=(const SentHere&) = delete;

private:
    UINT message_;
    double from_;
};

} // namespace wuyou
