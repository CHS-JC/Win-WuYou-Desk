// What a window shows, as it shows it, on the graphics card: Windows' own capture of a single window
// (Windows.Graphics.Capture), for the moment it goes to another size (ui/stage_follow.cpp). Its frames are drawn right from
// where Windows puts them, nothing is copied through the processor.
//
// Starting one takes Windows a few frames, ending it some time too: both on a thread of its own. A window that cannot be
// captured (an older Windows, one whose app forbids it) says so, and its picture does.
#pragma once

#include "ui/draw_device.h"
#include "ui/stage_empty.h"

#include <windows.h>
#include <d2d1_1.h>
#include <winrt/base.h>

#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace wuyou {

class LiveWindow {
public:
    enum class State { Starting, Runs, Failed };
    struct Frame {
        winrt::com_ptr<ID2D1Bitmap1> bitmap; // larger than what is in it
        SIZE size{};                         // what is in it, from its top left
        double at = 0;                       // when Windows drew it (ClockMs)
        unsigned nth = 0;                    // since it was opened
    };
    struct Seen {
        StageLines lines;
        unsigned nth = 0; // of this frame
    };

    struct Core;
    struct Key { // only LiveWindows makes one
        explicit Key() = default;
    };
    LiveWindow(Key, std::shared_ptr<Core> core, class LiveWindows* owner);
    ~LiveWindow();
    LiveWindow(const LiveWindow&) = delete;
    LiveWindow& operator=(const LiveWindow&) = delete;

    State Now() const;
    // UI thread. The newest frame since the last one taken, if there is one; those made between `blindFrom` and `blindTo`
    // (the window was unseen then) are passed over. The one taken before it is good until the call after this.
    bool Next(ID2D1DeviceContext* context, double blindFrom, double blindTo, Frame& frame);
    // What is in the frame taken last, asked of the graphics card a frame before it is answered, so that nothing waits for it.
    // ask: a newer one than was looked at last is looked at now.
    std::optional<Seen> Look(bool ask);
    // A part of the frame taken last, for its window's next pictures. Copying a window as large as a 4K screen is work for another
    // thread: here the graphics card is only told to (Keep), and asked, a frame or more later, whether it has (Kept). Room: the
    // memory for that made ahead, while nothing moves.
    struct Copy {
        winrt::com_ptr<ID3D11Texture2D> hold; // what `bgra` is in: to be kept as long as that is read
        const uint8_t* bgra = nullptr;
        int stride = 0;
        SIZE size{};
    };
    void Room(SIZE size);
    bool Keep(POINT from, SIZE size);
    std::optional<Copy> Kept();
    void Back(); // the frame taken last is of no use: the one before it is good until the call after the next
    // A captured picture starts at the window's frame (else its window rectangle; Other: at neither, of no use).
    int Origin() const;

private:
    friend class LiveWindows;
    std::shared_ptr<Core> core_;
    LiveWindows* owner_;
};

// Outlives all it opened.
class LiveWindows {
public:
    LiveWindows() = default;
    ~LiveWindows();
    LiveWindows(const LiveWindows&) = delete;
    LiveWindows& operator=(const LiveWindows&) = delete;

    // most: the largest it will be on its way, px. Null: not on this PC, or not this window.
    std::shared_ptr<LiveWindow> Open(HWND window, SIZE most, const std::shared_ptr<DrawDevice>& device);

private:
    friend class LiveWindow;
    void Do(std::function<void()> work);
    void Run();

    std::mutex lock_;
    std::condition_variable wake_;
    std::vector<std::function<void()>> work_;
    bool stop_ = false;
    std::thread thread_;
};

} // namespace wuyou
