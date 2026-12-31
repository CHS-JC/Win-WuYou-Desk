// Calls that wait for other programs: Explorer that counts the strips at the screen's edges, every app whose maximized
// window Windows fits into a new work area. Made on the thread that draws, they held an animation for as long as those took
// (measured: 300 ms to a second). While one is under way they are made on a thread beside it, and its frames go on. And no
// answer is waited for without end: twice WuYou stood still for good in such a call, and Windows ended it.
#pragma once

#include "clock.h"

#include <windows.h>

#include <functional>
#include <string>

namespace wuyou {

// The window whose frames (`message`, posted to it) go on during a PatientCall; null: none. From the thread that draws.
void PatientFrames(HWND window, UINT message);
// This thread makes its calls that way from now on, whether there are frames or not.
void PatientHere();

// Whom it is that is asked: one that does not answer keeps no question to the other waiting.
enum class PatientTo { Explorer, Windows };
constexpr double kPatientMostMs[] = {2000, 3000};

// Makes the call and returns once it is done: true. False: it has not come back in that time, or the one before it has not
// yet, or this is a frame, or a message, in the midst of another. It may still be done, any time later: the call owns all it
// touches. From another thread than those above it is made at once, there.
bool PatientCall(const wchar_t* what, std::function<void()> call, PatientTo to = PatientTo::Windows);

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
// wanted: when the first who waits for it asked; clock: how long the compositor's clock was waited for, in ms.
void NoteHeld(UINT message, double ms);
void NoteCalled(double at, bool ticked, double wanted, double clock); // from the frame pump's thread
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
