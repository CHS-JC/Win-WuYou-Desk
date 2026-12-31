// The end of the program, watched: it goes through some thirty parts, many with a thread or another program to wait for, and
// one that never came left WuYou.exe behind, unseen, with the next start waiting for it. Which part takes long is in the log;
// one that takes longer than it ever should ends the program. The guard then sees to Windows, as after a crash.
#pragma once

#include "clock.h"

#include <condition_variable>
#include <mutex>
#include <thread>

namespace wuyou {

class ClosingWatch {
public:
    ClosingWatch();
    ~ClosingWatch();
    ClosingWatch(const ClosingWatch&) = delete;
    ClosingWatch& operator=(const ClosingWatch&) = delete;
    // What comes now (its name for the log), and how long it may take.
    void Step(const wchar_t* what, double mostMs = 12000);

private:
    void Run();

    std::mutex lock_;
    std::condition_variable wake_;
    const wchar_t* what_ = L"the start of it";
    double since_ = ClockMs(), most_ = 12000;
    bool said_ = false, over_ = false;
    std::thread thread_;
};

} // namespace wuyou
