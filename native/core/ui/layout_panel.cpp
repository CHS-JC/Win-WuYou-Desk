#include "ui/layout_panel.h"

#include "motion.h"
#include "ui/ime_bubble_model.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace wuyou {

namespace {

// DIP and ms.
constexpr float kWidth = 320, kRow = 48, kPad = 8, kRadius = 20, kTag = 56;
constexpr size_t kMost = 8; // rows; of more, those round the current one
constexpr UINT kHoldMs = 1100, kHeldMs = 150;
constexpr motion::Spring kGlide{0.34f, 0.8f}; // the highlight to another row; two switches a second are nothing unusual
constexpr float kFaint = 0.62f;               // the names of the others

// Windows' "Animation effects" turned off.
bool Still()
{
    BOOL animate = TRUE;
    return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0) && !animate;
}

D2D1_COLOR_F Faded(D2D1_COLOR_F color, float share)
{
    color.a *= share;
    return color;
}

} // namespace

LayoutPanel::LayoutPanel(HINSTANCE instance) : panel_(instance, L"WuYou Keyboard Layouts", false, 12, false, true)
{
    panel_.SetRadius(kRadius);
    panel_.paint = [this](Canvas& c) { Paint(c); };
    panel_.message = [this](UINT m, WPARAM w, LPARAM, LRESULT&) {
        if (m != WM_TIMER || w != kCloseTimer)
            return false;
        if ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) {
            SetTimer(panel_.Hwnd(), kCloseTimer, kHeldMs, nullptr); // still choosing
        } else {
            KillTimer(panel_.Hwnd(), kCloseTimer);
            panel_.Hide();
        }
        return true;
    };
}

bool LayoutPanel::Show(DWORD layout, HMONITOR monitor, RECT area)
{
    KeyboardLayoutChoice choice{InstalledKeyboardLayouts()};
    choice.current = CurrentKeyboardLayout(choice.all, layout);
    return Show(std::move(choice), monitor, area);
}

bool LayoutPanel::Show(KeyboardLayoutChoice choice, HMONITOR monitor, RECT area)
{
    std::vector<KeyboardLayoutName>& all = choice.all;
    MONITORINFO mi{sizeof(mi)};
    if (all.size() < 2 || choice.current >= all.size() || !GetMonitorInfoW(monitor, &mi))
        return false;
    current_ = choice.current;
    const size_t count = all.size(), before = std::exchange(first_, 0);
    if (count > kMost) {
        first_ = std::min(current_ > kMost / 2 ? current_ - kMost / 2 : 0, count - kMost);
        all = {all.begin() + ptrdiff_t(first_), all.begin() + ptrdiff_t(first_ + kMost)};
        current_ -= first_;
    }
    layouts_ = std::move(all);
    const float scale = PopupScale(mi.rcWork);
    const LONG w = std::lround(kWidth * scale), h = std::lround((kRow * float(layouts_.size()) + 2 * kPad) * scale);
    const LONG middle = (area.left + area.right) / 2, bottom = area.bottom - std::lround(ImeBubbleModel::kBottom * scale);
    const RECT rect{middle - w / 2, bottom - h, middle - w / 2 + w, bottom};
    const RECT now = panel_.Rect();
    const bool up = panel_.Visible() && EqualRect(&now, &rect);
    if (up) {
        at_ += float(before) - float(first_); // the rows have moved on under it
    } else {
        at_ = choice.before < count ? float(choice.before) - float(first_) : float(current_);
        speed_ = 0, lastMs_ = 0;
    }
    at_ = std::clamp(at_, 0.f, float(layouts_.size() - 1));
    if (Still())
        at_ = float(current_), speed_ = 0;
    if (up)
        panel_.Invalidate();
    else
        panel_.Show(rect, false, POINT{middle, mi.rcMonitor.bottom}, true);
    if (const HWND window = panel_.Hwnd(); !window || !SetTimer(window, kCloseTimer, kHoldMs, nullptr))
        panel_.Hide(false); // it could never go
    return true;
}

void LayoutPanel::Paint(Canvas& c)
{
    const Theme theme = c.panel ? Theme::Panel() : c.theme;
    const float height = kRow * float(layouts_.size()) + 2 * kPad;
    if (c.panel) { // the glass is on its way
        c.Fill(D2D1::RectF(0, 0, kWidth, height), kRadius, theme.panel);
        c.Stroke(D2D1::RectF(0, 0, kWidth, height), kRadius, theme.border);
    }
    const double passed = lastMs_ > 0 ? std::clamp(c.now - lastMs_, 0.0, 50.0) : 0;
    const auto target = float(current_);
    kGlide.Step(at_, speed_, target, float(passed / 1000));
    if (motion::Spring::AtRest(at_, speed_, target)) {
        at_ = target, speed_ = 0, lastMs_ = 0;
    } else {
        lastMs_ = c.now;
        c.Continue();
    }
    const float mark = kPad + kRow * at_;
    c.Fill(D2D1::RectF(kPad, mark, kWidth - kPad, mark + kRow), kRadius - kPad, theme.press);
    for (size_t i = 0; i < layouts_.size(); ++i) {
        const KeyboardLayoutName& name = layouts_[i];
        const float top = kPad + kRow * float(i);
        // As much as the highlight lies on it. The weight stays: it would jump.
        const float share = kFaint + (1 - kFaint) * std::max(0.f, 1 - std::fabs(at_ - float(i)));
        const D2D1_COLOR_F text = Faded(theme.text, share);
        c.Text(name.tag, D2D1::RectF(kPad, top, kPad + kTag, top + kRow), 16, text, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
        const float left = kPad + kTag + 4, right = kWidth - 2 * kPad, middle = name.keyboard.empty() ? top + kRow : top + kRow / 2 + 3;
        c.Text(name.language, D2D1::RectF(left, name.keyboard.empty() ? top : top + 5, right, middle), 14, text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
        if (!name.keyboard.empty())
            c.Text(name.keyboard, D2D1::RectF(left, top + kRow / 2 + 1, right, top + kRow - 5), 11.5f, theme.subtext);
    }
}

} // namespace wuyou
