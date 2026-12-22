// WuYouTasks.exe, the task manager beside WuYou.exe (rust/taskmanager): it opens where WuYou opened Windows' Task
// Manager, and with Ctrl+Shift+Esc (taskManager). Windows' own stays installed and is what opens when the setting is
// off, the program is not there, or the window in front runs as administrator (Windows keeps its keys from WuYou).
#pragma once

#include <windows.h>

#include <string>

namespace wuyou {

void UseTasksProgram(bool on);
// Its path while it is in use and there, else empty.
std::wstring TasksProgram();
// The task manager in use, a window of it in front.
void OpenTaskManager();

struct TaskKeyState {
    bool held = false; // Esc's press was kept from Windows: so are its repeats and its release
};
struct TaskKeyAction {
    bool swallow = false, open = false;
};

// One key, as the low-level hook sees it. `chord`: Ctrl and Shift are down, Alt and the Windows key are not.
inline TaskKeyAction StepTaskKey(TaskKeyState& s, DWORD vk, bool down, bool injected, bool chord)
{
    if (vk != VK_ESCAPE || injected)
        return {};
    if (!down) {
        const bool held = s.held;
        s.held = false;
        return {.swallow = held};
    }
    if (s.held)
        return {.swallow = true};
    if (!chord)
        return {};
    s.held = true;
    return {.swallow = true, .open = true};
}

// While it lives Ctrl+Shift+Esc posts `msg` to `notify` instead of opening Windows' Task Manager.
class TaskKey {
public:
    TaskKey(HWND notify, UINT msg);
    ~TaskKey();
    TaskKey(const TaskKey&) = delete;
    TaskKey& operator=(const TaskKey&) = delete;

private:
    static bool OnKey(void* context, DWORD vk, DWORD scan, bool extended, bool down, bool injected, ULONG_PTR extraInfo);
    HWND notify_;
    UINT msg_;
    TaskKeyState state_;
    int keyToken_ = 0; // the shared hook's registration
};

} // namespace wuyou
