#include "bar_air.h"

#include "clock.h"
#include "log.h"
#include "shell/own_app_bars.h"
#include "shell/screen_air.h"

#include <shellapi.h>

#include <utility>

namespace wuyou {

namespace {

constexpr wchar_t kClass[] = L"WuYou.Air";
constexpr UINT_PTR kLaterTimer = 1;
constexpr BarEdge kEdges[] = {BarEdge::Bottom, BarEdge::Top, BarEdge::Left, BarEdge::Right};

UINT Notice()
{
    static const UINT kNotice = RegisterWindowMessageW(L"WuYou.Air.AppBar");
    return kNotice;
}

} // namespace

RECT BarAirInsets(const BarAirWant& want)
{
    if (want.air <= 0)
        return RECT{};
    return RECT{want.left ? want.air : 0, want.air, want.right ? want.air : 0, want.air};
}

RECT BarStripInsets(const BarAirWant& want)
{
    if (!want.monitor || want.bar <= 0)
        return RECT{};
    RECT in = BarAirInsets(want);
    switch (want.edge) {
    case BarEdge::Bottom: in.bottom = want.bar; break;
    case BarEdge::Top: in.top = want.bar; break;
    case BarEdge::Left: in.left = want.bar; break;
    default: in.right = want.bar; break;
    }
    return in;
}

RECT BarWorkAhead(const RECT& work, const BarAirWant& had, const BarAirWant& want)
{
    const RECT whole = had.monitor ? screen_air::Outer(work, BarStripInsets(had), had.screen) : work;
    return screen_air::Inner(whole, BarStripInsets(want));
}

RECT BarAirBounds(const BarAirWant& want, BarEdge side)
{
    if (want.air <= 0 || side == want.edge || (side == BarEdge::Left && !want.left) || (side == BarEdge::Right && !want.right))
        return RECT{};
    RECT r = want.screen;
    if (side == BarEdge::Left || side == BarEdge::Right) {
        r.top += want.edge == BarEdge::Top ? want.bar : want.air;
        r.bottom -= want.edge == BarEdge::Bottom ? want.bar : want.air;
    }
    switch (side) {
    case BarEdge::Bottom: r.top = r.bottom - want.air; break;
    case BarEdge::Top: r.bottom = r.top + want.air; break;
    case BarEdge::Left: r.right = r.left + want.air; break;
    default: r.left = r.right - want.air; break;
    }
    return r.left < r.right && r.top < r.bottom ? r : RECT{};
}

BarAir::~BarAir() { Drop(); }

void BarAir::Give(Side& side)
{
    if (!side.window)
        return;
    side.strip.Release(side.window, 0, 0, true);
    DestroyWindow(side.window); // the shell drops the strip of a window that is gone, should it have missed the word
    side.window = nullptr;
}

void BarAir::Take(BarEdge edge, bool again)
{
    Side& side = sides_[size_t(edge)];
    const RECT strip = BarAirBounds(want_, edge);
    if (IsRectEmpty(&strip)) {
        Give(side);
        return;
    }
    if (!side.window) {
        const HINSTANCE instance = GetModuleHandleW(nullptr);
        static const ATOM kAtom = [&] {
            WNDCLASSEXW wc{sizeof(wc)};
            wc.lpfnWndProc = Proc;
            wc.hInstance = instance;
            wc.lpszClassName = kClass;
            return RegisterClassExW(&wc);
        }();
        if (kAtom)
            side.window =
                CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClass, L"", WS_POPUP | WS_DISABLED, 0, 0, 0, 0, nullptr, nullptr, instance, this);
        if (!side.window)
            return;
    }
    side.strip.Reserve(side.window, Notice(), 0, want_.monitor, edge, strip, want_.air, again);
}

void BarAir::Keep(const BarAirWant& want)
{
    if (want.air <= 0 || !want.monitor) {
        Drop();
        return;
    }
    if (want == want_ && !renew_ && !NeedsRefresh())
        return;
    if (want_.monitor && want_.monitor != want.monitor)
        screen_air::Set(want_.monitor, RECT{});
    const bool again = std::exchange(renew_, false);
    if (!(want == want_))
        Log(L"bar: %d px free round the windows", want.air);
    want_ = want;
    screen_air::Set(want.monitor, BarAirInsets(want));
    for (const BarEdge edge : {BarEdge::Top, BarEdge::Bottom, BarEdge::Left, BarEdge::Right})
        Take(edge, again);
}

void BarAir::Drop()
{
    if (want_.air <= 0)
        return;
    screen_air::Set(want_.monitor, RECT{});
    for (Side& side : sides_)
        Give(side);
    want_ = {};
    renew_ = false;
    Log(L"bar: windows go up to the screen's edges");
}

void BarAir::Renew() { renew_ = true; }

bool BarAir::NeedsRefresh() const
{
    for (const BarEdge edge : kEdges) {
        const Side& side = sides_[size_t(edge)];
        const RECT strip = BarAirBounds(want_, edge);
        if (!IsRectEmpty(&strip) && (!side.window || side.strip.NeedsRefresh()))
            return true;
    }
    return false;
}

LRESULT CALLBACK BarAir::Proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_NCCREATE)
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
    auto* self = reinterpret_cast<BarAir*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    const bool later = m == WM_TIMER && w == kLaterTimer;
    if (self && (later || (m == Notice() && m))) {
        if (later)
            KillTimer(h, kLaterTimer);
        if (later || w == ABN_POSCHANGED) // another bar came to that edge, or went
            for (const BarEdge edge : kEdges)
                if (Side& side = self->sides_[size_t(edge)]; side.window == h) {
                    if (!later && !side.calm.Now(ClockMs())) {
                        SetTimer(h, kLaterTimer, AppBarCalm::kLaterMs, nullptr);
                        continue;
                    }
                    side.strip.InvalidatePos();
                    self->Take(edge, false);
                }
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

} // namespace wuyou
