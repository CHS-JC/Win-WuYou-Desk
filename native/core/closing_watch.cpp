#include "closing_watch.h"

#include "log.h"

#include <windows.h>

#include <chrono>

namespace wuyou {

namespace {

constexpr double kLongMs = 1000;
constexpr std::chrono::milliseconds kLookMs{250};

} // namespace

ClosingWatch::ClosingWatch() : thread_([this] { Run(); }) {}

ClosingWatch::~ClosingWatch()
{
    {
        const std::lock_guard g(lock_);
        over_ = true;
    }
    wake_.notify_one();
    thread_.join();
}

void ClosingWatch::Step(const wchar_t* what, double mostMs)
{
    const std::lock_guard g(lock_);
    if (said_)
        Log(L"core: closing: %s took %.0f ms", what_, ClockMs() - since_);
    what_ = what;
    since_ = ClockMs();
    most_ = mostMs;
    said_ = false;
}

void ClosingWatch::Run()
{
    for (std::unique_lock g(lock_); !wake_.wait_for(g, kLookMs, [this] { return over_; });) {
        const double ms = ClockMs() - since_;
        if (ms >= kLongMs && !said_) {
            said_ = true;
            Log(L"core: closing: waiting for %s", what_);
        }
        if (ms >= most_) {
            Log(L"core: exited (%s did not end in %.0f ms)", what_, ms);
            FlushLog(500);
            TerminateProcess(GetCurrentProcess(), 0);
        }
    }
}

} // namespace wuyou
