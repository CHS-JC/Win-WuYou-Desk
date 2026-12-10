// A precision touchpad's fingers, read as they move (Raw Input: the pad's own HID reports, whichever window is in
// front) on a thread of their own, into three- and four-finger swipes (PadRecognizer) for the UI thread
// (touchpadGestures). Meanwhile Windows' own three- and four-finger swipes are off, or both would act on one
// swipe; they are as they were again when this goes (WuYou quits, or the setting is turned off).
#pragma once

#include "shell/touchpad_gesture.h"

#include <windows.h>

#include <atomic>
#include <future>
#include <mutex>
#include <thread>
#include <vector>

namespace atrium {

class TouchpadInput {
public:
    // `msg` is posted to `notify` when there is news: Take it.
    TouchpadInput(HWND notify, UINT msg);
    ~TouchpadInput();
    TouchpadInput(const TouchpadInput&) = delete;
    TouchpadInput& operator=(const TouchpadInput&) = delete;

    // UI thread: what the fingers did since, in order (moves in a row as their last).
    std::vector<PadGesture> Take();

private:
    static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l);
    void Run(std::promise<void>* ready);
    void Push(const PadGesture& g);

    HWND notify_;
    UINT msg_;
    std::thread thread_;
    std::atomic<HWND> window_{nullptr};
    std::mutex mutex_;
    std::vector<PadGesture> queue_;
    std::atomic_bool posted_{false};
};

// A precision touchpad is there (one Windows' touchpad settings apply to).
bool HasPrecisionTouchpad();
// Windows' own three- and four-finger swipes: off (`take`), what they were kept (in WuYou's key, should it quit
// unasked); or back as they were (unless changed meanwhile).
void TakeWindowsSwipes(bool take);

} // namespace atrium
