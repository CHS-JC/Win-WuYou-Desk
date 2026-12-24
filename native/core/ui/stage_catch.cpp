#include "ui/stage_catch.h"

#include <cstdlib>

namespace wuyou {

namespace {

constexpr wchar_t kClass[] = L"WuYouStageCatch";
constexpr LONG kStepPx = 24; // moved along in steps of so much: nobody aims that well at a window on its way

bool Near(const RECT& a, const RECT& b)
{
    return std::abs(a.left - b.left) < kStepPx && std::abs(a.top - b.top) < kStepPx && std::abs(a.right - b.right) < kStepPx &&
           std::abs(a.bottom - b.bottom) < kStepPx;
}

} // namespace

LRESULT CALLBACK StageCatch::Proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_MOUSEACTIVATE)
        return MA_NOACTIVATE; // the window it stands for keeps the keys
    if (m == WM_NCHITTEST)
        return HTCLIENT;
    if (m == WM_LBUTTONDBLCLK)
        if (const auto* self = reinterpret_cast<StageCatch*>(GetWindowLongPtrW(h, GWLP_USERDATA)); self && self->twice) {
            POINT at{};
            GetCursorPos(&at);
            self->twice(at);
        }
    return DefWindowProcW(h, m, w, l);
}

StageCatch::~StageCatch()
{
    if (hwnd_)
        DestroyWindow(hwnd_);
}

void StageCatch::Over(const RECT& at, HWND layer)
{
    if (IsRectEmpty(&at)) {
        if (hwnd_ && !IsRectEmpty(&at_))
            ShowWindow(hwnd_, SW_HIDE);
        at_ = RECT{};
        return;
    }
    if (!IsRectEmpty(&at_) && Near(at, at_))
        return;
    if (!hwnd_) {
        const HINSTANCE instance = GetModuleHandleW(nullptr);
        static const ATOM made = [instance] {
            WNDCLASSEXW wc{sizeof(wc)};
            wc.style = CS_DBLCLKS;
            wc.lpfnWndProc = StageCatch::Proc;
            wc.hInstance = instance;
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            wc.lpszClassName = kClass;
            return RegisterClassExW(&wc);
        }();
        if (!made)
            return;
        hwnd_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP, kClass, L"", WS_POPUP, 0, 0, 1, 1, nullptr,
                                nullptr, instance, nullptr);
        if (!hwnd_)
            return;
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    }
    SetWindowPos(hwnd_, layer ? layer : HWND_TOPMOST, at.left, at.top, at.right - at.left, at.bottom - at.top,
                 SWP_NOACTIVATE | SWP_NOOWNERZORDER | (IsRectEmpty(&at_) ? SWP_SHOWWINDOW : 0U));
    at_ = at;
}

} // namespace wuyou
