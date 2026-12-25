// A window sliding in from the screen's edge, or out over it (ui/edge_dock.h): what is seen moving is its live picture
// (a DWM thumbnail) in a frame of our own, on a thread of its own, a step each frame of the screen. The window itself
// waits outside the screens meanwhile and is moved once, under its picture: moved step by step, each step waited for its
// app, and a busy one (a chat, a browser) made it stutter.
#pragma once

#include <windows.h>

#include <mutex>
#include <thread>
#include <unordered_set>
#include <vector>

namespace wuyou {

// How far it is on its way, 0..1. In: it comes at once and settles softly; out: it sets off softly.
float DockSlideEase(float t, bool in);
RECT DockSlideAt(const RECT& from, const RECT& to, float t, bool in);
// Away from another size than it has at the edge (`from`), in two steps: first it gets as narrow as it is docked (`by`), its
// outer side staying where it is; then it goes over the edge (`to`), as large as that. The second sets off as the first comes
// to rest, so that it does not stand still in between. One that is as narrow already has the second only.
struct DockLeave {
    RECT at{};
    LONG over = 0; // px it has gone in the second step; to the left: less than 0
};
bool DockLeaveNarrows(const RECT& from, const RECT& by, const RECT& to);
double DockLeaveMs(const RECT& from, const RECT& by, const RECT& to); // at normal speed
DockLeave DockLeaveAt(const RECT& from, const RECT& by, const RECT& to, double elapsed, double ms);

class DockSlide {
public:
    struct Way {
        HWND window = nullptr;
        RECT from{};  // where it is seen as it sets off; empty: where it is
        RECT to{};
        RECT aside{}; // outside the screens, as large as `to`: there it waits (and stays: to == aside)
        double ms = 0;
        bool in = false;
    };

    DockSlide(HWND notify, UINT message); // posted as one has arrived, or cannot be shown so (Failed)
    ~DockSlide();                         // those on their way are where they go
    DockSlide(const DockSlide&) = delete;
    DockSlide& operator=(const DockSlide&) = delete;

    void Go(const Way& way);  // from where it is seen now, should it be on its way already
    void Stop(HWND window);   // its picture goes; the window is wherever it is
    bool Moving(HWND window) const;
    bool Failed(HWND window); // no live picture of it: it is to go itself. Said once.

private:
    enum class Phase { Cover, Part, Slide, Land };
    struct Job;
    void Run();
    void Obey();
    bool Step(Job& job, double now); // false: done
    bool Open(Job& job);
    void Show(Job& job, const RECT& at);
    void Done(HWND window, bool failed);

    HWND notify_;
    UINT message_;
    mutable std::mutex lock_;
    std::vector<Way> orders_; // from empty and ms < 0: stop
    std::unordered_set<HWND> moving_, failed_;
    bool stop_ = false;
    HANDLE wake_ = nullptr;
    std::vector<Job> jobs_; // the thread's own
    std::thread thread_;
};

} // namespace wuyou
