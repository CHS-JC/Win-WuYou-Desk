// The IME bubble's window: its place at the caret, its close timer, and the glyph's crossfade. The pop
// and the close are the shared popup motion (Surface::Show / Hide, run by the compositor); placement
// and timing are the model's (ime_bubble_model.h).

#include "ui/ime_bubble.h"

#include "clock.h"

#include <algorithm>
#include <cmath>

namespace atrium {

ImeBubble::ImeBubble(HINSTANCE instance) : bubble_(instance, L"Atrium IME Bubble", false, 12, false, true)
{
    bubble_.SetRadius(ImeBubbleModel::kDiameter / 2); // a circle: the glass's radius is half its side
    bubble_.paint = [this](Canvas& c) { Paint(c); };
    bubble_.message = [this](UINT m, WPARAM w, LPARAM, LRESULT&) {
        if (m == WM_TIMER && w == kCloseTimer) {
            const double now = ClockMs();
            if (model_.Shown() && now + 5 < model_.CloseAt())
                ArmCloseTimer(now); // a newer switch kept it up after the timer was armed
            else
                Close(true);
            return true;
        }
        return false;
    };
}

void ImeBubble::Show(const ImeStatus& status, std::optional<RECT> caret, RECT work, int screenBottom)
{
    using Box = ImeBubbleModel::Box;
    std::optional<Box> at;
    if (caret)
        at = Box{float(caret->left), float(caret->top), float(caret->right), float(caret->bottom)};
    const float scale = PopupScale(work);
    const auto place = ImeBubbleModel::Place(at, Box{float(work.left), float(work.top), float(work.right), float(work.bottom)}, float(screenBottom), scale);
    const LONG side = std::lround(ImeBubbleModel::kDiameter * scale);
    const LONG left = std::lround(place.rect.left), top = std::lround(place.rect.top);
    const RECT rect{left, top, left + side, top + side};
    const POINT anchor{std::lround(place.anchorX), std::lround(place.anchorY)};
    std::wstring glyph = ImeGlyph(status); // the OS answers for this language, once per announce
    const double now = ClockMs();
    if (!bubble_.Visible() || !model_.Shown() || !EqualRect(&rect, &rect_)) {
        // The first switch, or one typed somewhere else: pop out of this caret.
        model_.Close();
        model_.Show(now);
        previous_.clear();
        glyph_ = std::move(glyph);
        rect_ = rect;
        bubble_.Show(rect, false, anchor, true);
    } else {
        // Up at this caret already: the glyph crossfades in place, the bubble stays a while longer.
        previous_ = std::move(glyph_);
        glyph_ = std::move(glyph);
        model_.Show(now);
        bubble_.Invalidate();
    }
    ArmCloseTimer(now);
}

void ImeBubble::Cancel() { Close(false); }

void ImeBubble::ArmCloseTimer(double now)
{
    const HWND hwnd = bubble_.Hwnd();
    if (!hwnd)
        return; // no window to draw in: nothing to close either
    if (!SetTimer(hwnd, kCloseTimer, UINT(std::max(10.0, model_.CloseAt() - now)), nullptr))
        Close(false); // the close could never be delivered: take the bubble down now
}

void ImeBubble::Close(bool animate)
{
    if (const HWND hwnd = bubble_.Hwnd())
        KillTimer(hwnd, kCloseTimer);
    model_.Close();
    previous_.clear();
    rect_ = RECT{};
    bubble_.Hide(animate); // back into the caret it came from, as every popup closes into its entry
}

void ImeBubble::PaintGlyph(Canvas& c, const std::wstring& glyph, const Theme& theme, float opacity)
{
    if (glyph.empty() || opacity <= 0.01f)
        return;
    const float d = ImeBubbleModel::kDiameter, size = ImeBubbleModel::kGlyph;
    // A lowercase latin letter rides the baseline and a line box centred on the bubble leaves it a
    // little low: lift it so 'a' sits in the middle. Capitals and the scripts' marks fill theirs.
    const bool lowLatin = glyph.size() == 1 && glyph[0] >= L'a' && glyph[0] <= L'z';
    const float lift = lowLatin ? 1.5f : 0.f;
    c.BeginGroup(opacity, 1, d / 2, d / 2);
    c.Text(glyph, D2D1::RectF(0, d / 2 - size * 0.7f - lift, d, d / 2 + size * 0.7f - lift), size, theme.text, DWRITE_FONT_WEIGHT_DEMI_BOLD, 1);
    c.EndGroup();
}

void ImeBubble::Paint(Canvas& c)
{
    const float d = ImeBubbleModel::kDiameter;
    const auto theme = c.panel ? Theme::Panel() : c.theme;
    if (c.panel) { // the glass is on its way: a plain disc stands in
        c.Circle(d / 2, d / 2, d / 2, theme.panel);
        c.Stroke(D2D1::RectF(0, 0, d, d), d / 2, theme.border);
    }
    const float mix = model_.Mix(c.now);
    if (!previous_.empty())
        PaintGlyph(c, previous_, theme, 1 - mix);
    PaintGlyph(c, glyph_, theme, mix);
    if (model_.Swapping(c.now))
        c.Continue();
}

} // namespace atrium
