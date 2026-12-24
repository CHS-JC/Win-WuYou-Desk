#include "shell/stage_order.h"

#include "log.h"
#include "shell/displays.h"
#include "shell/shell_stand_in.h"

#include <cwchar>
#include <ranges>

namespace wuyou::stage_order {

namespace {

constexpr UINT kOrderOnly = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS;

} // namespace

bool SinkDesktop()
{
    const HWND desktop = OwnDesktop();
    if (!desktop || !IsWindowVisible(desktop))
        return false;
    for (HWND h = GetWindow(desktop, GW_HWNDNEXT); h; h = GetWindow(h, GW_HWNDNEXT)) {
        if (!IsWindowVisible(h) || IsIconic(h))
            continue;
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == GetCurrentProcessId())
            continue; // the widgets see to their own place
        wchar_t cls[16] = {};
        const bool desktopClass = GetClassNameW(h, cls, 16) && (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW"));
        RECT r{};
        if (!Missed(true, false, IsCloakedWindow(h), desktopClass, !GetWindowRect(h, &r) || IsRectEmpty(&r)))
            continue;
        static HWND last = nullptr;
        if (last != h)
            Log(L"stage: %p lay behind the desktop", h);
        last = h;
        SetWindowPos(desktop, HWND_BOTTOM, 0, 0, 0, 0, kOrderOnly);
        return true;
    }
    return false;
}

void Behind(HWND front, const std::vector<HWND>& others)
{
    if (!IsWindow(front) || (GetWindowLongPtrW(front, GWL_EXSTYLE) & WS_EX_TOPMOST))
        front = HWND_TOP;
    // Each right behind the front one, the last of them first: they go when their apps get to it, in any order.
    for (HWND h : others | std::views::reverse)
        if (h != front && IsWindow(h) && !(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST))
            SetWindowPos(h, front, 0, 0, 0, 0, kOrderOnly);
}

} // namespace wuyou::stage_order
