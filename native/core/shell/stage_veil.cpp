#include "shell/stage_veil.h"

namespace wuyou::stage_veil {

namespace {

constexpr wchar_t kMark[] = L"WuYou.StageVeil";
constexpr UINT kAnswerMs = 60;

// A change of style asks the app and waits: not one that hangs.
bool Answers(HWND window)
{
    DWORD_PTR result = 0;
    return !IsHungAppWindow(window) && SendMessageTimeoutW(window, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, kAnswerMs, &result) != 0;
}

} // namespace

bool Is(HWND window) { return GetPropW(window, kMark) != nullptr; }

void Alpha(HWND window, BYTE alpha) { SetLayeredWindowAttributes(window, 0, alpha, LWA_ALPHA); }

bool On(HWND window)
{
    if (!IsWindow(window))
        return false;
    if (Is(window)) {
        Alpha(window, 0);
        return true;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    const LONG_PTR ex = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if (pid == GetCurrentProcessId() || (ex & WS_EX_LAYERED) || !Answers(window) || !SetPropW(window, kMark, reinterpret_cast<HANDLE>(1)))
        return false;
    SetWindowLongPtrW(window, GWL_EXSTYLE, ex | WS_EX_LAYERED);
    if ((GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_LAYERED) && SetLayeredWindowAttributes(window, 0, 0, LWA_ALPHA))
        return true;
    Off(window);
    return false;
}

void Off(HWND window)
{
    if (!IsWindow(window) || !Is(window))
        return;
    Alpha(window, 255); // seen from here on, whatever the app does
    if (const LONG_PTR ex = GetWindowLongPtrW(window, GWL_EXSTYLE); (ex & WS_EX_LAYERED) && Answers(window))
        SetWindowLongPtrW(window, GWL_EXSTYLE, ex & ~LONG_PTR(WS_EX_LAYERED));
    RemovePropW(window, kMark);
}

void Sweep()
{
    EnumWindows(
        [](HWND window, LPARAM) -> BOOL {
            Off(window);
            return TRUE;
        },
        0);
}

} // namespace wuyou::stage_veil
