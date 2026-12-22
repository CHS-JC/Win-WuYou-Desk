#include "shell/tasks_program.h"

#include "log.h"
#include "shell/keyboard_hook.h"
#include "shell/shell_launch.h"
#include "win32_path.h"

#include <shlwapi.h>

#include <atomic>

namespace wuyou {

namespace {

std::atomic<bool> g_on{false};

const std::wstring& ProgramPath()
{
    static const std::wstring kPath = [] {
        const std::wstring exe = ModulePath();
        const size_t slash = exe.find_last_of(L'\\');
        return slash == std::wstring::npos ? std::wstring{} : exe.substr(0, slash + 1) + L"WuYouTasks.exe";
    }();
    return kPath;
}

bool Down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

} // namespace

void UseTasksProgram(bool on) { g_on = on; }

std::wstring TasksProgram() { return g_on && PathFileExistsW(ProgramPath().c_str()) ? ProgramPath() : std::wstring{}; }

void OpenTaskManager()
{
    LaunchRequest req;
    req.target = TasksProgram();
    if (req.target.empty())
        req.target = L"taskmgr.exe";
    req.kind = LaunchTargetKind::Executable;
    AllowSetForegroundWindow(ASFW_ANY);
    ShellLaunchAsync(std::move(req));
}

TaskKey::TaskKey(HWND notify, UINT msg) : notify_(notify), msg_(msg), keyToken_(KeyboardHook::Instance().Add(&TaskKey::OnKey, this))
{
    Log(L"tasks: Ctrl+Shift+Esc opens WuYou's task manager");
}

TaskKey::~TaskKey() { KeyboardHook::Instance().Remove(keyToken_); }

bool TaskKey::OnKey(void* context, DWORD vk, DWORD, bool, bool down, bool injected, ULONG_PTR extraInfo)
{
    auto* self = static_cast<TaskKey*>(context);
    if (!self || vk != VK_ESCAPE || extraInfo == kWuYouSyntheticKey)
        return false;
    const bool chord = down && Down(VK_CONTROL) && Down(VK_SHIFT) && !Down(VK_MENU) && !Down(VK_LWIN) && !Down(VK_RWIN);
    const TaskKeyAction action = StepTaskKey(self->state_, vk, down, injected, chord);
    if (action.open)
        PostMessageW(self->notify_, self->msg_, 0, 0);
    return action.swallow;
}

} // namespace wuyou
