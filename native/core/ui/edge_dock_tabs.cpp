#include "ui/edge_dock_tabs.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace wuyou {

namespace {

constexpr float kIconSize = 30, kGrow = 0.22f, kPress = 0.08f; // DIP; how much larger under the pointer, smaller pressed
constexpr float kRest = 0.55f;                             // how much of the others is seen

} // namespace

EdgeDockTabs::EdgeDockTabs(HINSTANCE instance) : surface_(instance, L"WuYou Edge Dock Apps", false)
{
    surface_.paint = [this](Canvas& c) { Paint(c); };
    surface_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); };
}

void EdgeDockTabs::Show(const std::vector<Tab>& tabs, HWND current, const RECT& out, const RECT& free, bool right, bool follow)
{
    RECT place = EdgeDockTabsAt(out, free, int(tabs.size()), right, PopupScale(free));
    if (IsRectEmpty(&place)) {
        Hide();
        return;
    }
    const bool same = tabs == tabs_;
    if (shown_ && same && !follow) {
        // The pointer is on them: they stay under it as a narrower one comes, but make way for a wider one.
        RECT hit{};
        if (POINT p{}; GetCursorPos(&p) && PtInRect(&place_, p) && !IntersectRect(&hit, &place_, &out))
            place = place_;
        else
            place = EdgeDockTabsStep(place_, place, out);
    }
    if (shown_ && same && current == current_ && EqualRect(&place, &place_))
        return;
    if (!same) {
        tabs_ = tabs;
        looks_.assign(tabs_.size(), {});
        hot_ = pressed_ = -1;
    }
    const bool other = std::exchange(current_, current) != current;
    const bool moved = !EqualRect(&place, &place_);
    place_ = place;
    surface_.SetRadius(Corner(kEdgeDockTabs));
    if (!std::exchange(shown_, true)) // out of the window it belongs to
        surface_.Show(place, false, POINT{right ? place.right : place.left, (place.top + place.bottom) / 2});
    else if (moved)
        surface_.Move(place);
    else if (other)
        surface_.RaiseTopmost();
    surface_.Invalidate();
}

void EdgeDockTabs::Hide()
{
    if (!std::exchange(shown_, false))
        return;
    hot_ = pressed_ = -1;
    surface_.Hide();
}

HWND EdgeDockTabs::At(POINT screen) const
{
    const int i = Over(screen) ? EdgeDockTabAt(screen.y - place_.top, int(tabs_.size()), place_.bottom - place_.top, surface_.Scale()) : -1;
    return i < 0 ? nullptr : tabs_[size_t(i)].window;
}

bool EdgeDockTabs::Message(UINT m, WPARAM w, LPARAM l, LRESULT& result)
{
    const int at = EdgeDockTabAt(GET_Y_LPARAM(l), int(tabs_.size()), place_.bottom - place_.top, surface_.Scale());
    const auto hot = [&](int i) {
        if (std::exchange(hot_, i) != i)
            surface_.Invalidate();
    };
    switch (m) {
    case WM_MOUSEMOVE:
        if (!tracking_) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, surface_.Hwnd(), 0};
            tracking_ = TrackMouseEvent(&tme) != FALSE;
        }
        hot(shown_ ? at : -1);
        return true;
    case WM_MOUSELEAVE:
        tracking_ = false;
        pressed_ = -1;
        hot(-1);
        return true;
    case WM_LBUTTONDOWN:
        pressed_ = shown_ ? at : -1;
        surface_.Invalidate();
        return true;
    case WM_LBUTTONUP:
        if (const int was = std::exchange(pressed_, -1); was >= 0 && was == at && shown_ && pick) {
            surface_.Invalidate();
            const HWND window = tabs_[size_t(was)].window;
            pick(window);
        }
        return true;
    case WM_MOUSEWHEEL:
        wheel_ += GET_WHEEL_DELTA_WPARAM(w);
        result = 0;
        if (std::abs(wheel_) >= WHEEL_DELTA && shown_ && pick && !tabs_.empty()) {
            const int current = int(std::ranges::find(tabs_, current_, &Tab::window) - tabs_.begin());
            const int next = EdgeDockNext(current, int(tabs_.size()), wheel_ < 0);
            wheel_ = 0;
            const HWND window = tabs_[size_t(next)].window;
            pick(window);
        }
        return true;
    default: return false;
    }
}

void EdgeDockTabs::Paint(Canvas& c)
{
    const float width = float(place_.right - place_.left) / c.scale;
    const float each = EdgeDockTabStep(int(tabs_.size()), place_.bottom - place_.top, c.scale), icons = kIconSize * each / kEdgeDockTab;
    const int px = int(std::lround(icons * (1 + kGrow) * c.scale));
    bool moving = false;
    for (size_t i = 0; i < tabs_.size(); ++i) {
        Look& look = looks_[i];
        const float hot = look.hot.Step(int(i) == hot_, c.now), on = look.on.Step(tabs_[i].window == current_, c.now);
        moving |= look.hot.moving || look.on.moving;
        const IconImage image = icon ? icon(tabs_[i].key, px) : IconImage{};
        if (image.Empty())
            continue;
        const float size = icons * (1 + kGrow * hot + 0.08f * on - (int(i) == pressed_ ? kPress : 0.f));
        const float x = width / 2, y = kEdgeDockTabsPad + each * (float(i) + 0.5f);
        c.Image(L"dock|" + tabs_[i].key + L"|" + std::to_wstring(px), image, D2D1::RectF(x - size / 2, y - size / 2, x + size / 2, y + size / 2),
                kRest + (1 - kRest) * std::max(hot, on));
    }
    if (moving)
        c.Continue();
}

} // namespace wuyou
