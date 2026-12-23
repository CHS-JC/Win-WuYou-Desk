#include "ui/edge_dock_hint.h"

#include "localization.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace wuyou {

namespace {

constexpr float kPeek = 34;   // DIP of the place that look out of the edge at first
constexpr float kRound = 12;
constexpr LONG kRoom = 4;     // px around it, for its outline
constexpr motion::Spring kGlide{0.32f, 0.86f};

} // namespace

EdgeDockHint::EdgeDockHint(HINSTANCE instance) : surface_(instance, L"WuYou Edge Dock", false, 0, false, true)
{
    surface_.SetGlassless(true);
    surface_.paint = [this](Canvas& c) { Paint(c); };
}

void EdgeDockHint::Show(const RECT& place, const RECT& screen, bool right, bool in)
{
    if (shown_ && in == in_ && right == right_ && EqualRect(&place, &place_))
        return;
    const bool anew = !shown_ || right != right_ || !EqualRect(&place, &place_);
    if (anew && !shown_ && !surface_.Visible())
        out_ = speed_ = 0, seen_ = {}, last_ = 0;
    place_ = place;
    right_ = right;
    in_ = in;
    shown_ = true;
    if (anew) {
        area_ = RECT{right ? place.left - kRoom : screen.left, place.top - kRoom, right ? screen.right : place.right + kRoom, place.bottom + kRoom};
        if (surface_.Visible())
            surface_.Move(area_);
        else
            surface_.Show(area_, false, POINT{area_.left, area_.top}, false);
    }
    surface_.Invalidate();
}

void EdgeDockHint::Hide()
{
    if (!std::exchange(shown_, false))
        return;
    in_ = false;
    surface_.Invalidate(); // back into the edge, then gone
}

void EdgeDockHint::Paint(Canvas& c)
{
    const float seen = seen_.Step(shown_, c.now);
    const float dt = last_ > 0 ? float(std::clamp((c.now - last_) / 1000.0, 0.0, 0.05)) : 0.f;
    last_ = c.now;
    const float width = float(place_.right - place_.left) / c.scale, height = float(place_.bottom - place_.top) / c.scale;
    const float gap = float(right_ ? area_.right - place_.right : place_.left - area_.left) / c.scale;
    const float whole = width + gap, target = in_ ? 1.f : shown_ ? std::min(1.f, kPeek / whole) : 0.f;
    kGlide.Step(out_, speed_, target, dt);
    if (motion::Spring::AtRest(out_, speed_, target))
        out_ = target, speed_ = 0;
    const bool moving = seen_.moving || out_ != target;
    if (!shown_ && !moving) {
        surface_.Hide(false);
        return;
    }
    const float full = float(area_.right - area_.left) / c.scale, top = float(place_.top - area_.top) / c.scale;
    const float left = right_ ? full - whole * out_ : whole * out_ - width;
    const D2D1_RECT_F r = D2D1::RectF(left, top, left + width, top + height);
    const float open = std::clamp((out_ - 0.35f) / 0.55f, 0.f, 1.f), a = std::min(1.f, seen);
    const D2D1_COLOR_F& accent = c.theme.accent;
    c.Fill(r, kRound, D2D1::ColorF(0.06f, 0.06f, 0.08f, (0.30f + 0.16f * open) * a));
    c.Fill(r, kRound, D2D1::ColorF(accent.r, accent.g, accent.b, (0.16f + 0.10f * open) * a));
    c.Stroke(r, kRound, D2D1::ColorF(accent.r, accent.g, accent.b, 0.92f * a), 2.5f);
    c.halo = false;
    const float middle = (r.top + r.bottom) / 2;
    if (const float arrow = a * (1 - open); arrow > 0.01f) { // towards the edge: further
        const float x = right_ ? r.left + kPeek / 2 : r.right - kPeek / 2;
        c.Glyph(right_ ? L"\uE76C" : L"\uE76B", D2D1::RectF(x - 12, middle - 12, x + 12, middle + 12), 14, D2D1::ColorF(1, 1, 1, 0.95f * arrow));
    }
    if (open > 0.01f) {
        const D2D1_RECT_F text = D2D1::RectF(r.left + 24, middle - 8, r.right - 24, middle + 20);
        c.Glyph(right_ ? L"\uE90D" : L"\uE90C", D2D1::RectF(r.left, middle - 56, r.right, middle - 16), 28, D2D1::ColorF(1, 1, 1, 0.95f * open * a));
        c.Text(Tr(L"Let go to dock it here"), text, 17, D2D1::ColorF(1, 1, 1, open * a), DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
        c.Text(Tr(L"It slides out of the way and comes back when you point at this edge. Hold Ctrl to let it lie as it is."),
               D2D1::RectF(text.left, middle + 26, text.right, middle + 110), 12.5f, D2D1::ColorF(1, 1, 1, 0.86f * open * a), DWRITE_FONT_WEIGHT_NORMAL, 1,
               true);
    }
    if (moving)
        c.Continue();
}

} // namespace wuyou
