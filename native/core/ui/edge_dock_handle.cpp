#include "ui/edge_dock_handle.h"

#include "localization.h"
#include "ui/edge_dock_rules.h"
#include "ui/popup_theme.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace wuyou {

namespace {

constexpr float kText = 13, kMark = 32; // DIP

} // namespace

EdgeDockHandle::EdgeDockHandle(HINSTANCE instance) : surface_(instance, L"WuYou Edge Dock Handle", false, 0, false, true)
{
    surface_.SetGlassless(true);
    surface_.paint = [this](Canvas& c) { Paint(c); };
}

void EdgeDockHandle::Show(const RECT& frame, const RECT& free, bool right, float part, bool joins)
{
    const RECT place = EdgeDockHandleAt(frame, free, right, PopupScale(free));
    if (IsRectEmpty(&place)) {
        Hide();
        return;
    }
    if (shown_ && EqualRect(&place, &place_) && part == part_ && joins == joins_)
        return;
    const bool moved = !EqualRect(&place, &place_);
    if (!shown_ && !surface_.Visible())
        seen_ = free_ = {};
    place_ = place;
    right_ = right;
    before_ = place.right <= frame.left;
    part_ = part;
    joins_ = joins;
    if (!std::exchange(shown_, true) && !surface_.Visible())
        surface_.Show(place, false, POINT{right ? place.right : place.left, (place.top + place.bottom) / 2}, false);
    else if (moved)
        surface_.Move(place);
    surface_.Invalidate();
}

void EdgeDockHandle::Hide()
{
    if (std::exchange(shown_, false))
        surface_.Invalidate(); // it fades, then it is gone
}

void EdgeDockHandle::Paint(Canvas& c)
{
    const float seen = seen_.Step(shown_, c.now), on = free_.Step(shown_ && part_ >= 1, c.now);
    const bool moving = seen_.moving || free_.moving;
    if (!shown_ && !moving) {
        surface_.Hide(false);
        return;
    }
    const float w = float(place_.right - place_.left) / c.scale, h = float(place_.bottom - place_.top) / c.scale;
    const std::wstring text = part_ >= 1 ? (joins_ ? Tr(L"Let go: beside the others") : Tr(L"Let go to undock")) : Tr(L"Drag away to undock");
    // As wide as what it says, at the window's side of its place.
    const float width = std::min(w, kMark + c.TextWidth(text, kText, DWRITE_FONT_WEIGHT_SEMI_BOLD) + 18);
    const float left = before_ ? w - width : 0;
    const D2D1_RECT_F r = D2D1::RectF(left, 0, left + width, h);
    const float way = std::clamp(part_, 0.f, 1.f);
    c.Fill(r, h / 2, D2D1::ColorF(0.06f, 0.06f, 0.08f, 0.78f * seen));
    // It fills with light, from the window on, as the way is made.
    if (way > 0.02f) {
        const float to = std::max(h, width * way);
        const D2D1_RECT_F lit = before_ ? D2D1::RectF(r.right - to, 0, r.right, h) : D2D1::RectF(r.left, 0, r.left + to, h);
        c.Fill(lit, h / 2, D2D1::ColorF(1, 1, 1, (0.14f + 0.76f * on) * seen));
    }
    c.halo = false;
    const float dark = 1 - on;
    const D2D1_COLOR_F ink = D2D1::ColorF(dark, dark, dark, 0.95f * seen);
    // The arrow leans further out the further the window is.
    const float lean = 3 * way, x = right_ ? r.left + kMark / 2 + 2 - lean : r.right - kMark / 2 - 2 + lean;
    c.Glyph(right_ ? L"\uE72B" : L"\uE72A", D2D1::RectF(x - 10, h / 2 - 10, x + 10, h / 2 + 10), 13, ink);
    const D2D1_RECT_F at = right_ ? D2D1::RectF(r.left + kMark, 0, r.right - 8, h) : D2D1::RectF(r.left + 14, 0, r.right - kMark, h);
    c.Text(text, D2D1::RectF(at.left, h / 2 - 9, at.right, h / 2 + 9), kText, ink, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    if (moving)
        c.Continue();
}

} // namespace wuyou
