#include "shell/patient_call.h"

#include "log.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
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
std::atomic<DWORD> g_under{0}; // the thread whose call is under way: its frames may end in the midst of it

struct Held {
    double from = 0, ms = 0;
    UINT message = 0;
};
constexpr double kNotedMs = 0.5;
std::array<Held, 64> g_held; // the last ones, of the main thread
size_t g_heldAt = 0;
std::atomic<double> g_calledAt{0}, g_wantedAt{0}, g_clockMs{0};
std::atomic<bool> g_calledTicked{true};

// What one thread is asked to do, and whether it has. Both have a hold of it: whoever asked may go on without it.
struct Errand {
    Errand(const wchar_t* w, std::function<void()> c) : what(w), call(std::move(c)), done(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~Errand()
    {
        if (done)
            CloseHandle(done);
    }
    Errand(const Errand&) = delete;
    Errand& operator=(const Errand&) = delete;

    const wchar_t* what;
    std::function<void()> call;
    HANDLE done;
    const double from = ClockMs();
    std::atomic<bool> left{false};
};

// One thread for all that ask the same one, in turn. It is made with the first call and ends with the program.
class Beside {
public:
    Beside() : thread_([this] { Run(); }) {}
    ~Beside()
    {
        {
            std::unique_lock lock(lock_);
            over_ = true;
            wake_.notify_all();
            // All that WuYou changed is given back by now. The thread cannot be told to leave a call that does not return.
            if (!wake_.wait_for(lock, std::chrono::milliseconds(300), [this] { return !busy_; }))
                TerminateProcess(GetCurrentProcess(), 0);
        }
        thread_.join();
    }
    Beside(const Beside&) = delete;
    Beside& operator=(const Beside&) = delete;
    bool Give(std::shared_ptr<Errand> errand) // false: the last one is not back yet
    {
        {
            const std::lock_guard lock(lock_);
            if (busy_)
                return false;
            busy_ = true;
            errand_ = std::move(errand);
        }
        wake_.notify_all();
        return true;
    }

private:
    void Run()
    {
        SetThreadDescription(GetCurrentThread(), L"WuYou patient calls");
        for (std::unique_lock lock(lock_);;) {
            wake_.wait(lock, [this] { return errand_ != nullptr || over_; });
            if (!errand_)
                return;
            const std::shared_ptr<Errand> errand = std::exchange(errand_, nullptr);
            lock.unlock();
            errand->call();
            if (errand->left.load())
                Log(L"waited: %s came after %.0f ms, WuYou had gone on", errand->what, ClockMs() - errand->from);
            lock.lock();
            busy_ = false;
            SetEvent(errand->done);
            wake_.notify_all();
        }
    }

    std::mutex lock_;
    std::condition_variable wake_;
    std::shared_ptr<Errand> errand_;
    bool busy_ = false, over_ = false;
    std::thread thread_;
};

Beside& Other(PatientTo to)
{
    if (to == PatientTo::Explorer) {
        static Beside explorer;
        return explorer;
    }
    static Beside windows;
    return windows;
}

} // namespace

void PatientFrames(HWND window, UINT message) { g_frames = {window, message, window ? GetCurrentThreadId() : 0}; }

bool PatientCall(const wchar_t* what, std::function<void()> call, PatientTo to)
{
    const Took took(what);
    const DWORD here = GetCurrentThreadId();
    if (g_under == here)
        return false;
    if (g_frames.thread != here) {
        call();
        return true;
    }
    const auto errand = std::make_shared<Errand>(what, std::move(call));
    if (!errand->done || !Other(to).Give(errand))
        return false;
    g_under = here;
    int frames = 0;
    double last = errand->from, longest = 0;
    const auto ran = [&] { // up to a frame, or to the end
        const double now = ClockMs();
        longest = std::max(longest, now - last);
        last = now;
    };
    const double until = errand->from + kPatientMostMs[size_t(to)];
    bool done = false;
    while (!done && ClockMs() < until) {
        // Asked for by itself each time: with messages waiting that are not taken here, the wait below says only that, again
        // and again. WuYou stood still at its start for that, 2 s with each question, and for good before there was an end.
        if (WaitForSingleObject(errand->done, 0) == WAIT_OBJECT_0) {
            done = true;
            break;
        }
        const HWND window = g_frames.window; // none: they ended meanwhile, and what is posted wakes nobody
        const DWORD r = MsgWaitForMultipleObjects(1, &errand->done, FALSE, kLookMs, window ? QS_POSTMESSAGE | QS_SENDMESSAGE : QS_SENDMESSAGE);
        if (r == WAIT_OBJECT_0) {
            done = true;
            break;
        }
        if (r == WAIT_FAILED) {
            done = WaitForSingleObject(errand->done, DWORD(std::max(0.0, until - ClockMs()))) == WAIT_OBJECT_0;
            break;
        }
        // What other programs send is answered by any look at the queue, as in a SendMessage of this thread's own; of what
        // was posted only the frames are taken, all else keeps its turn.
        MSG m;
        if (!window)
            PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
        else if (PeekMessageW(&m, window, g_frames.message, g_frames.message, PM_REMOVE)) {
            ran();
            ++frames;
            DispatchMessageW(&m);
            NoteHeld(m.message, ClockMs() - last);
        }
    }
    ran();
    g_under = 0;
    if (longest >= kStillMs && g_frames.window)
        Log(L"waited: %d frames meanwhile, none for %.0f ms", frames, longest);
    if (!done) {
        errand->left = true;
        Log(L"waited: %s did not come within %.0f ms, WuYou goes on without it", what, kPatientMostMs[size_t(to)]);
    }
    return done;
}

bool PatientCallUnderWay() { return g_under == GetCurrentThreadId(); }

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

void NoteCalled(double at, bool ticked, double wanted, double clock)
{
    g_wantedAt.store(wanted, std::memory_order_relaxed);
    g_clockMs.store(clock, std::memory_order_relaxed);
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
    wchar_t text[300] = {};
    swprintf(
        text, std::size(text),
        L"%d messages held it for %.0f ms, 0x%04X for %.0f of them; called for %.0f ms before%ls, %ls; wanted %.0f ms before that, %.0f of them for the clock",
        count, sum, most.message, most.ms, called > 0 ? now - called : -1.0, called < from ? L" (not since)" : L"",
        g_calledTicked.load(std::memory_order_relaxed) ? L"at a tick" : L"without a tick", called - g_wantedAt.load(std::memory_order_relaxed),
        g_clockMs.load(std::memory_order_relaxed));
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
