#include "shell/patient_call.h"

#include "log.h"

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

namespace wuyou {

namespace {

constexpr double kTookMs = 12;
constexpr double kStillMs = 40;
constexpr DWORD kLookMs = 8; // no word of a frame for so long: looked at all the same

struct Frames {
    HWND window = nullptr;
    UINT message = 0;
    DWORD thread = 0;
};
Frames g_frames; // of the thread that draws, and only asked there
bool g_under = false; // so is this

// One thread for all of them, in turn. It is made with the first call and ends with the program, which is in none by then.
class Beside {
public:
    Beside()
    {
        done_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (done_)
            thread_ = std::thread([this] { Run(); });
    }
    ~Beside()
    {
        {
            std::lock_guard lock(lock_);
            over_ = true;
        }
        wake_.notify_one();
        if (thread_.joinable())
            thread_.join();
        if (done_)
            CloseHandle(done_);
    }
    Beside(const Beside&) = delete;
    Beside& operator=(const Beside&) = delete;
    bool Ready() const { return done_ != nullptr; }
    HANDLE Give(const std::function<void()>& call)
    {
        {
            std::lock_guard lock(lock_);
            call_ = &call;
        }
        wake_.notify_one();
        return done_;
    }

private:
    void Run()
    {
        SetThreadDescription(GetCurrentThread(), L"WuYou patient calls");
        for (std::unique_lock lock(lock_);;) {
            wake_.wait(lock, [this] { return call_ != nullptr || over_; });
            if (over_)
                return;
            const std::function<void()>* call = std::exchange(call_, nullptr);
            lock.unlock();
            (*call)();
            SetEvent(done_);
            lock.lock();
        }
    }

    std::mutex lock_;
    std::condition_variable wake_;
    const std::function<void()>* call_ = nullptr;
    HANDLE done_ = nullptr;
    bool over_ = false;
    std::thread thread_;
};

Beside& Other()
{
    static Beside beside;
    return beside;
}

} // namespace

void PatientFrames(HWND window, UINT message) { g_frames = {window, message, window ? GetCurrentThreadId() : 0}; }

void PatientCall(const wchar_t* what, const std::function<void()>& call)
{
    const Took took(what);
    if (g_frames.thread != GetCurrentThreadId() || g_under || !Other().Ready()) { // (a frame that makes such a call itself: here)
        call();
        return;
    }
    g_under = true;
    const HANDLE done = Other().Give(call);
    int frames = 0;
    double last = ClockMs(), longest = 0;
    const auto ran = [&] { // up to a frame, or to the end
        const double now = ClockMs();
        longest = std::max(longest, now - last);
        last = now;
    };
    for (;;) {
        const DWORD r = MsgWaitForMultipleObjects(1, &done, FALSE, kLookMs, QS_POSTMESSAGE | QS_SENDMESSAGE);
        if (r == WAIT_OBJECT_0)
            break;
        if (r == WAIT_FAILED) {
            WaitForSingleObject(done, INFINITE);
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
    g_under = false;
    if (longest >= kStillMs)
        Log(L"waited: %d frames meanwhile, none for %.0f ms", frames, longest);
}

bool PatientCallUnderWay() { return g_frames.thread == GetCurrentThreadId() && g_under; }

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
