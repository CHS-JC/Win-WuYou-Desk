#include "ui/stage_fan.h"

#include "clock.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace wuyou {

namespace {

constexpr double kSpreadMs = 300, kSpreadStaggerMs = 26; // each a little after the one before
constexpr int kStaggerMost = 6;
constexpr float kShadowFall = 5, kFanShadow = 0.42f;
constexpr float kFanDim = 0.30f, kFanGrow = 0.035f, kFanPress = 0.03f;
constexpr float kFanIcon = 22, kFanDrag = 8; // DIP the pointer moves before it is a drag, as from a card

float Mix(float a, float b, float t) { return a + (b - a) * t; }

} // namespace

StageFan::StageFan(HINSTANCE instance) : surface_(instance, L"WuYou Work&Flow Windows", true)
{
    surface_.paint = [this](Canvas& c) { Paint(c); };
    surface_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT&) { return Message(m, w, l); };
    surface_.onDismiss = [this] { Close(); };
    surface_.onReady = [this] {
        openAt_ = ClockMs();
        surface_.Invalidate();
    };
}

void StageFan::Open(std::vector<Item> items, POINT from, const RECT& area, bool onRight)
{
    if (items.empty())
        return;
    const RECT at{from.x, from.y, from.x + 1, from.y + 1};
    const float s = PopupScale(at);
    const LONG gap = LONG(std::lround(kPopupGapDip * s));
    std::vector<D2D1_SIZE_F> sizes;
    for (const Item& item : items)
        sizes.push_back(item.picture ? D2D1::SizeF(float(item.picture->width), float(item.picture->height)) : D2D1::SizeF(16, 10));
    layout_ = LayStageFan(sizes, float(area.right - area.left - 2 * gap) / s, onRight);
    items_ = std::move(items);
    light_.assign(items_.size(), {});
    dim_.assign(items_.size(), {});
    onRight_ = onRight;
    hover_ = pressed_ = sel_ = -1;
    gone_ = nullptr;
    carried_ = false;
    openAt_ = 0;
    if (const HWND front = GetForegroundWindow(); front != surface_.Hwnd())
        before_ = front;
    const LONG w = LONG(std::lround(layout_.size.width * s)), h = LONG(std::lround(layout_.size.height * s));
    const LONG x = onRight ? std::max(area.left, area.right - gap - w) : std::max(area.left, std::min(area.left + gap, area.right - w));
    const LONG y = std::clamp(from.y - h / 2, area.top + gap, std::max(area.top + gap, area.bottom - gap - h));
    surface_.SetRadius(Corner());
    surface_.Show(RECT{x, y, x + w, y + h}, true, from);
    surface_.Invalidate();
}

void StageFan::Close()
{
    hover_ = pressed_ = sel_ = -1;
    if (!surface_.Visible() && !carried_)
        return;
    // Nothing chosen: the keyboard goes back to where it was. (Hidden, it is told at once that it is in front no more.)
    const HWND back = std::exchange(before_, nullptr);
    const bool active = (!gone_ || carried_) && GetForegroundWindow() == surface_.Hwnd();
    carried_ = false;
    surface_.Hide();
    if (GetCapture() == surface_.Hwnd())
        ReleaseCapture();
    if (active && IsWindow(back) && IsWindowVisible(back) && !IsIconic(back))
        SetForegroundWindow(back);
}

bool StageFan::Whole() const
{
    return std::ranges::all_of(items_, [](const Item& item) { return IsWindow(item.window) && IsWindowVisible(item.window); });
}

void StageFan::Paint(Canvas& c)
{
    const Theme& t = c.theme;
    if (c.panel)
        c.Fill(D2D1::RectF(0, 0, layout_.size.width, layout_.size.height), Corner(), t.panel);
    const int lit = hover_ >= 0 ? hover_ : sel_;
    // Out of a stack beside the card: the first lies in front, the others slide on from behind it.
    const auto spread = [&](size_t i) {
        const double on = openAt_ > 0 ? c.now - openAt_ - kSpreadStaggerMs * double(std::min(int(i), kStaggerMost)) : 0.0;
        return motion::EaseOut(float(std::clamp(on / kSpreadMs, 0.0, 1.0)));
    };
    for (size_t i = std::min(items_.size(), layout_.cards.size()); i-- > 0;) {
        const Item& item = items_[i];
        const StageFanCard& card = layout_.cards[i];
        const float light = light_[i].Step(int(i) == lit, c.now), dim = dim_[i].Step(lit >= 0 && int(i) != lit, c.now), out = spread(i);
        if (light_[i].moving || dim_[i].moving || (openAt_ > 0 && out < 1))
            c.Continue();
        if (item.window == gone_)
            continue;
        const D2D1_RECT_F &first = layout_.cards.front().rect, &r = card.rect;
        const float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
        const float dx = Mix((first.left + first.right) / 2 - cx, 0, out), dy = Mix((first.top + first.bottom) / 2 - cy, 0, out);
        const float k = Mix(0.86f, 1, out) * (1 + kFanGrow * light) * (int(i) == pressed_ ? 1 - kFanPress : 1.f);
        const float seen = std::min(1.f, 0.25f + 1.5f * out);
        c.BeginGroup(seen * (1 - kFanDim * dim), k, cx, cy, dx, dy);
        if (light > 0.004f)
            c.Fill(r, InnerCorner(kStageFanPad), D2D1::ColorF(t.hover.r, t.hover.g, t.hover.b, t.hover.a * light));
        const D2D1_RECT_F& p = card.picture;
        if (item.picture && item.picture->ok && item.picture->width > 0) {
            const float f = (p.right - p.left) / float(item.picture->width), sp = float(kShadowPad) * f, pp = float(kPicturePad) * f;
            if (!item.picture->shadow.Empty())
                c.Image(item.key + L"|s", item.picture->shadow, D2D1::RectF(p.left - sp, p.top - sp + kShadowFall, p.right + sp, p.bottom + sp + kShadowFall),
                        kFanShadow);
            c.Image(item.key, item.picture->image, D2D1::RectF(p.left - pp, p.top - pp, p.right + pp, p.bottom + pp));
        }
        if (!item.icon.Empty()) { // on the picture's lower edge, as on the card
            const float x = (p.left + p.right) / 2;
            c.AppIcon(item.iconKey, item.icon, D2D1::RectF(x - kFanIcon / 2, p.bottom - kFanIcon * 0.62f, x + kFanIcon / 2, p.bottom + kFanIcon * 0.38f));
        }
        const D2D1_RECT_F title = D2D1::RectF(card.title.left, card.title.top + 4, card.title.right, card.title.bottom);
        const float told = std::clamp((out - 0.84f) / 0.16f, 0.f, 1.f); // over one another they could not be read
        if (told > 0.01f)
            c.Text(item.title, title, 12, D2D1::ColorF(t.text.r, t.text.g, t.text.b, t.text.a * told), DWRITE_FONT_WEIGHT_MEDIUM, 1, true);
        c.EndGroup();
    }
}

int StageFan::CardAt(POINT pt) const
{
    const float s = surface_.Scale(), x = float(pt.x) / s, y = float(pt.y) / s;
    for (size_t i = 0; i < layout_.cards.size(); ++i) {
        const D2D1_RECT_F& r = layout_.cards[i].rect;
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom)
            return int(i);
    }
    return -1;
}

void StageFan::Choose(int index)
{
    if (index < 0 || size_t(index) >= items_.size() || gone_)
        return;
    const HWND window = items_[size_t(index)].window;
    const RECT picture = PictureAt(size_t(index));
    gone_ = window;
    surface_.Invalidate();
    if (onPick)
        onPick(window, picture, GetKeyState(VK_SHIFT) < 0);
    Close();
}

RECT StageFan::PictureAt(size_t index) const
{
    const D2D1_RECT_F& p = layout_.cards[index].picture;
    const float s = surface_.Scale();
    const POINT a = surface_.ContentToScreen(POINT{LONG(std::lround(p.left * s)), LONG(std::lround(p.top * s))});
    const POINT b = surface_.ContentToScreen(POINT{LONG(std::lround(p.right * s)), LONG(std::lround(p.bottom * s))});
    return RECT{a.x, a.y, b.x, b.y};
}

// Pressed on one and moved past a few DIP: it is taken out.
bool StageFan::Drag(WPARAM w, POINT pt)
{
    if (pressed_ < 0 || size_t(pressed_) >= items_.size() || !(w & MK_LBUTTON) || GetCapture() != surface_.Hwnd() || !onDrag || !onCarry ||
        std::hypot(float(pt.x - pressAt_.x), float(pt.y - pressAt_.y)) < kFanDrag * surface_.Scale())
        return false;
    const HWND window = items_[size_t(pressed_)].window;
    if (!onDrag(window, PictureAt(size_t(pressed_)))) {
        pressed_ = -1; // it stays where it is
        surface_.Invalidate();
        return false;
    }
    gone_ = window;
    carried_ = true;
    hover_ = pressed_ = sel_ = -1;
    surface_.Invalidate(); // without it, while the others go
    surface_.Vanish();     // with the mouse still its own
    return true;
}

void StageFan::Carry(UINT m, WPARAM w)
{
    if (!carried_ || !onCarry || !onCarry(m, w))
        Close();
}

bool StageFan::Message(UINT m, WPARAM w, LPARAM l)
{
    const POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    switch (m) {
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE) {
            before_ = nullptr; // another window was clicked: the keyboard is that one's
            carried_ ? Carry(m, w) : Close();
        }
        return false;
    case WM_CAPTURECHANGED:
        if (carried_)
            Carry(m, w);
        else if (std::exchange(pressed_, -1) >= 0)
            surface_.Invalidate();
        return true;
    case WM_MOUSEMOVE: {
        if (carried_) {
            Carry(m, w);
            return true;
        }
        if (Drag(w, pt))
            return true;
        if (!tracking_) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, surface_.Hwnd(), 0};
            tracking_ = TrackMouseEvent(&tme) != FALSE;
        }
        if (const int at = CardAt(pt); at != hover_) {
            hover_ = at;
            sel_ = -1; // the pointer takes over from the keys
            surface_.Invalidate();
        }
        return true;
    }
    case WM_MOUSELEAVE:
        tracking_ = false;
        hover_ = pressed_ = -1;
        surface_.Invalidate();
        return true;
    case WM_LBUTTONDOWN:
        pressed_ = CardAt(pt);
        pressAt_ = pt;
        if (pressed_ >= 0)
            SetCapture(surface_.Hwnd()); // dragged out of it, it is still told
        surface_.Invalidate();
        return true;
    case WM_LBUTTONUP: {
        if (carried_) {
            Carry(m, w);
            return true;
        }
        const int at = CardAt(pt), was = std::exchange(pressed_, -1);
        if (GetCapture() == surface_.Hwnd())
            ReleaseCapture();
        surface_.Invalidate();
        if (at >= 0 && at == was)
            Choose(at);
        return true;
    }
    case WM_KEYDOWN: return Key(w);
    default: return false;
    }
}

bool StageFan::Key(WPARAM key)
{
    if (carried_) {
        if (key == VK_ESCAPE)
            Carry(WM_KEYDOWN, key);
        return true;
    }
    const int n = int(items_.size()), on = onRight_ ? -1 : 1, from = sel_ >= 0 ? sel_ : hover_;
    switch (key) {
    case VK_ESCAPE: Close(); return true;
    case VK_RETURN:
    case VK_SPACE: Choose(from); return true;
    case VK_RIGHT: sel_ = StepStageFan(from, on, n); break;
    case VK_LEFT: sel_ = StepStageFan(from, -on, n); break;
    case VK_TAB: sel_ = from < 0 ? 0 : (from + (GetKeyState(VK_SHIFT) < 0 ? n - 1 : 1)) % std::max(n, 1); break;
    default: return false;
    }
    hover_ = -1;
    surface_.Invalidate();
    return true;
}

} // namespace wuyou
