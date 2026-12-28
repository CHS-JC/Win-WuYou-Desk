#include "shell/patient_call.h"

#include "log.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

namespace wuyou {

namespace {

constexpr double kTookMs = 12;
constexpr double kStillMs = 40;
constexpr DWORD kLookMs = 8; // no word of a frame for so long: looked at all the same

constexpr double kMostMs = 6000; // no longer than this, whatever Windows waits for
constexpr size_t kHeldMost = 2048;

struct Frames {
    HWND window = nullptr;
    UINT message = 0;
    DWORD thread = 0;
};
Frames g_frames; // of the thread that draws, and only asked there
std::atomic<DWORD> g_under{0}; // the thread a call is under way for: that one

struct Call {
    std::function<void()> call;
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    explicit Call(std::function<void()> c) : call(std::move(c)) {}
    ~Call()
    {
        if (done)
            CloseHandle(done);
    }
    Call(const Call&) = delete;
    Call& operator=(const Call&) = delete;
};

// One thread for all of them, in turn. It is made with the first call and ends with the program.
class Beside {
public:
    Beside() : thread_([this] { Run(); }) {}
    ~Beside()
    {
        if (busy_)
            TerminateProcess(GetCurrentProcess(), 0); // in one that was given up: all else has ended by now
        {
            std::lock_guard lock(lock_);
            over_ = true;
        }
        wake_.notify_one();
        thread_.join();
    }
    Beside(const Beside&) = delete;
    Beside& operator=(const Beside&) = delete;
    bool Busy() const { return busy_; }
    void Give(std::shared_ptr<Call> call)
    {
        busy_ = true;
        {
            std::lock_guard lock(lock_);
            call_ = std::move(call);
        }
        wake_.notify_one();
    }

private:
    void Run()
    {
        SetThreadDescription(GetCurrentThread(), L"WuYou patient calls");
        for (std::unique_lock lock(lock_);;) {
            wake_.wait(lock, [this] { return call_ || over_; });
            if (over_)
                return;
            const std::shared_ptr<Call> call = std::exchange(call_, nullptr);
            lock.unlock();
            call->call();
            busy_ = false;
            SetEvent(call->done);
            lock.lock();
        }
    }

    std::mutex lock_;
    std::condition_variable wake_;
    std::shared_ptr<Call> call_;
    std::atomic<bool> busy_{false};
    bool over_ = false;
    std::thread thread_; // last: it runs from here on
};

Beside& Other()
{
    static Beside beside;
    return beside;
}

struct Held {
    WINEVENTPROC to;
    HWINEVENTHOOK hook;
    DWORD event;
    HWND window;
    LONG object, child;
    DWORD thread, time;
};
std::deque<Held> g_held; // of the thread that draws
std::atomic<DWORD> g_heldBy{0};

void CALLBACK LetHeld(HWND, UINT, UINT_PTR timer, DWORD)
{
    KillTimer(nullptr, timer);
    std::deque<Held> held = std::exchange(g_held, {});
    g_heldBy = 0;
    for (const Held& e : held)
        e.to(e.hook, e.event, e.window, e.object, e.child, e.thread, e.time);
}

} // namespace

void PatientFrames(HWND window, UINT message) { g_frames = {window, message, window ? GetCurrentThreadId() : 0}; }

bool PatientCall(const wchar_t* what, std::function<void()> call)
{
    const Took took(what);
    if (g_frames.thread != GetCurrentThreadId() || g_under != 0) { // (a frame that makes such a call itself: here)
        call();
        return true;
    }
    if (Other().Busy()) {
        Log(L"waited: %s not asked for, the one before it still has no answer", what);
        return false;
    }
    const auto it = std::make_shared<Call>(std::move(call));
    if (!it->done) {
        it->call();
        return true;
    }
    g_under = GetCurrentThreadId();
    Other().Give(it);
    int frames = 0;
    const double from = ClockMs();
    double last = from, longest = 0;
    const auto ran = [&] { // up to a frame, or to the end
        const double now = ClockMs();
        longest = std::max(longest, now - last);
        last = now;
    };
    bool came = false;
    while (ClockMs() - from < kMostMs) {
        const DWORD r = MsgWaitForMultipleObjects(1, &it->done, FALSE, kLookMs, QS_POSTMESSAGE | QS_SENDMESSAGE);
        if (r == WAIT_OBJECT_0 || (r == WAIT_FAILED && WaitForSingleObject(it->done, DWORD(kMostMs)) == WAIT_OBJECT_0)) {
            came = true;
            break;
        }
        // What other programs send is answered by any look at the queue, as in a SendMessage of this thread's own; of what
        // was posted only the frames are taken, all else keeps its turn.
        const HWND window = g_frames.window;
        MSG m;
        if (!window)
            PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
        else if (PeekMessageW(&m, window, g_frames.message, g_frames.message, PM_REMOVE)) {
            ran();
            ++frames;
            DispatchMessageW(&m);
        }
    }
    ran();
    g_under = 0;
    if (!came)
        Log(L"waited: %s given up after %.0f ms", what, ClockMs() - from);
    if (longest >= kStillMs)
        Log(L"waited: %d frames meanwhile, none for %.0f ms", frames, longest);
    return came;
}

bool PatientCallUnderWay() { return g_under == GetCurrentThreadId(); }

bool HoldWinEvent(WINEVENTPROC self, HWINEVENTHOOK hook, DWORD event, HWND window, LONG object, LONG child, DWORD thread, DWORD time)
{
    const DWORD here = GetCurrentThreadId();
    if (g_under != here && g_heldBy != here)
        return false; // (those that waited come first, or they would be out of order)
    // A window on its way says so many times a second: once is enough.
    if (event == EVENT_OBJECT_LOCATIONCHANGE && (g_held.size() >= kHeldMost || std::ranges::any_of(g_held, [&](const Held& e) {
                                                     return e.event == event && e.to == self && e.hook == hook && e.window == window && e.object == object &&
                                                            e.child == child;
                                                 })))
        return true;
    if (g_held.empty()) {
        if (!SetTimer(nullptr, 0, USER_TIMER_MINIMUM, LetHeld))
            return false;
        g_heldBy = here;
    }
    g_held.push_back({self, hook, event, window, object, child, thread, time});
    return true;
}

Took::~Took()
{
    if (const double ms = ClockMs() - from_; ms >= kTookMs)
        Log(L"waited: %s took %.0f ms", what_, ms);
}

SentHere::~SentHere()
{
    if (from_ > 0)
        if (const double ms = ClockMs() - from_; ms >= kStillMs)
            Log(L"core: held for %.0f ms by message 0x%04X, sent by another program", ms, message_);
}

} // namespace wuyou
