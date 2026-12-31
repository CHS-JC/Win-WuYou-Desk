#include "shell/stage_veil.h"

namespace wuyou::stage_veil {

namespace {

constexpr wchar_t kMark[] = L"WuYou.StageVeil";
// Its style is layered by us and it did not answer as that was to be taken back: ours still, not the app's.
constexpr wchar_t kLeft[] = L"WuYou.StageVeil.Style";
constexpr UINT kAnswerMs = 60, kAskMs = 25;

HANDLE Mark(INT_PTR value) { return reinterpret_cast<HANDLE>(value); }
constexpr INT_PTR kStyled = 1, kOwnStyle = 2; // kMark: layered by us; by the app itself, wholly opaque

// A change of style asks the app and waits: not one that hangs.
bool Answers(HWND window, UINT ms = kAnswerMs)
{
    DWORD_PTR result = 0;
    return !IsHungAppWindow(window) && SendMessageTimeoutW(window, WM_NULL, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, ms, &result) != 0;
}

// A layered window that is opaque as a whole, so that its opacity can be taken and given back.
bool Opaque(HWND window)
{
    COLORREF key = 0;
    BYTE alpha = 0;
    DWORD flags = 0;
    return GetLayeredWindowAttributes(window, &key, &alpha, &flags) && flags == LWA_ALPHA && alpha == 255;
}

} // namespace

bool Is(HWND window) { return GetPropW(window, kMark) != nullptr; }

void Alpha(HWND window, BYTE alpha) { SetLayeredWindowAttributes(window, 0, alpha, LWA_ALPHA); }

Said Try(HWND window)
{
    if (!IsWindow(window))
        return Said::Never;
    if (Is(window)) {
        Alpha(window, 0);
        return Said::On;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    const LONG_PTR ex = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if (pid == GetCurrentProcessId() || IsHungAppWindow(window))
        return Said::Never;
    if (ex & WS_EX_LAYERED) {
        if (!Opaque(window) || !SetPropW(window, kMark, Mark(GetPropW(window, kLeft) ? kStyled : kOwnStyle)))
            return Said::Never;
        if (SetLayeredWindowAttributes(window, 0, 0, LWA_ALPHA))
            return Said::On;
        RemovePropW(window, kMark);
        return Said::Never;
    }
    if (!Answers(window, kAskMs))
        return Said::Busy;
    if (!SetPropW(window, kMark, Mark(kStyled)))
        return Said::Never;
    SetWindowLongPtrW(window, GWL_EXSTYLE, ex | WS_EX_LAYERED);
    if ((GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_LAYERED) && SetLayeredWindowAttributes(window, 0, 0, LWA_ALPHA))
        return Said::On;
    Off(window);
    return Said::Never;
}

void Off(HWND window)
{
    if (!IsWindow(window) || !Is(window))
        return;
    Alpha(window, 255); // seen from here on, whatever the app does
    if (const LONG_PTR ex = GetWindowLongPtrW(window, GWL_EXSTYLE); (ex & WS_EX_LAYERED) && GetPropW(window, kMark) == Mark(kStyled)) {
        if (Answers(window)) {
            SetWindowLongPtrW(window, GWL_EXSTYLE, ex & ~LONG_PTR(WS_EX_LAYERED));
            RemovePropW(window, kLeft);
        } else {
            SetPropW(window, kLeft, Mark(kStyled)); // taken back the next time
        }
    }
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
