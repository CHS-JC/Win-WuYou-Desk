// Calls that wait for other programs: Explorer that counts the strips at the screen's edges, every app whose maximized
// window Windows fits into a new work area. Made on the thread that draws, they held an animation for as long as those took
// (measured: 300 ms to a second). While one is under way they are made on a thread beside it, and its frames go on.
#pragma once

#include "clock.h"

#include <windows.h>

#include <functional>
#include <string>

namespace wuyou {

// The window whose frames (`message`, posted to it) go on during a PatientCall; null: none. From the thread that draws.
void PatientFrames(HWND window, UINT message);
// Makes the call and returns once it is done. Without frames to go on with, or from another thread: at once, here.
void PatientCall(const wchar_t* what, const std::function<void()>& call);

// One is under way: what it is to bring about has not come yet.
bool PatientCallUnderWay();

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

// What the thread that draws was busy with, for the log where an animation of its stood still: each message it saw to, and the
// tick a frame was called for. HeldSince: since `from`, in words; of a gap without any of it Windows, or the clock, is the cause.
void NoteHeld(UINT message, double ms);
void NoteCalled(double at, bool ticked); // from the frame pump's thread
std::wstring HeldSince(double from);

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
