// Asked after Explorer has been closed for the first time, and again after each Windows update, which may change what a
// desktop without it needs: does everything work? Without an answer within half a minute Explorer comes back, so that a
// screen on which nothing can be clicked any more puts itself right.
#pragma once

#include <windows.h>

#include <atomic>
#include <functional>
#include <thread>

namespace wuyou {

inline constexpr UINT kExplorerAnswerMs = 30000;

bool ExplorerQuestionAnswered(); // with yes, on this version of Windows

class ExplorerQuestion {
public:
    ExplorerQuestion() = default;
    ~ExplorerQuestion() { Close(); }
    ExplorerQuestion(const ExplorerQuestion&) = delete;
    ExplorerQuestion& operator=(const ExplorerQuestion&) = delete;

    // `answered(keep)` runs on the question's own thread; not after Close.
    void Ask(std::function<void(bool keep)> answered);
    void Close(); // withdrawn: no answer

private:
    std::thread thread_;
    std::atomic<HWND> dialog_{nullptr};
    std::atomic<bool> closed_{false};
    friend struct ExplorerQuestionDialog;
};

} // namespace wuyou
