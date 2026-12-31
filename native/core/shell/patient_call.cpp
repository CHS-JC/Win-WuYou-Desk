#include "shell/patient_call.h"

#include "log.h"

#include <algorithm>
#include <array>
#include <atomic>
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

struct Held {
    double from = 0, ms = 0;
    UINT message = 0;
};
constexpr double kNotedMs = 0.5;
std::array<Held, 64> g_held; // the last ones, of the main thread
size_t g_heldAt = 0;
std::atomic<double> g_calledAt{0};
std::atomic<bool> g_calledTicked{true};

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

void NoteHeld(UINT message, double ms)
{
    if (ms < kNotedMs)
        return;
    g_held[g_heldAt++ % g_held.size()] = {ClockMs() - ms, ms, message};
}

void NoteCalled(double at, bool ticked)
{
    g_calledTicked.store(ticked, std::memory_order_relaxed);
    g_calledAt.store(at, std::memory_order_relaxed);
}

std::wstring HeldSince(double from)
{
    const double now = ClockMs(), called = g_calledAt.load(std::memory_order_relaxed);
    double sum = 0;
    int count = 0;
    Held most;
    for (const Held& h : g_held)
        if (h.ms > 0 && h.from + h.ms > from) {
            sum += h.ms;
            ++count;
            if (h.ms > most.ms)
                most = h;
        }
    wchar_t text[200] = {};
    swprintf(text, std::size(text), L"%d messages held it for %.0f ms, 0x%04X for %.0f of them; called for %.0f ms before, %ls", count, sum, most.message,
             most.ms, called > 0 ? now - called : -1.0, g_calledTicked.load(std::memory_order_relaxed) ? L"at a tick" : L"without a tick");
    return text;
}

SentHere::~SentHere()
{
    if (from_ > 0) {
        const double ms = ClockMs() - from_;
        if (g_frames.thread == GetCurrentThreadId())
            NoteHeld(message_, ms);
        if (ms >= kStillMs)
            Log(L"core: held for %.0f ms by message 0x%04X, sent by another program", ms, message_);
    }
}

} // namespace wuyou
