#include "ui/layout_panel.h"

#include <algorithm>
#include <cmath>

namespace wuyou {

namespace {

// DIP and ms.
constexpr float kWidth = 320, kRow = 48, kPad = 8, kRadius = 20, kTag = 56;
constexpr size_t kMost = 8; // rows; of more, those round the current one
constexpr UINT kHoldMs = 1100, kHeldMs = 150;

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

bool LayoutPanel::Show(DWORD layout, HMONITOR monitor)
{
    KeyboardLayoutChoice choice{InstalledKeyboardLayouts()};
    choice.current = CurrentKeyboardLayout(choice.all, layout);
    return Show(std::move(choice), monitor);
}

bool LayoutPanel::Show(KeyboardLayoutChoice choice, HMONITOR monitor)
{
    std::vector<KeyboardLayoutName>& all = choice.all;
    MONITORINFO mi{sizeof(mi)};
    if (all.size() < 2 || choice.current >= all.size() || !GetMonitorInfoW(monitor, &mi))
        return false;
    current_ = choice.current;
    if (all.size() > kMost) {
        const size_t first = std::min(current_ > kMost / 2 ? current_ - kMost / 2 : 0, all.size() - kMost);
        all = {all.begin() + ptrdiff_t(first), all.begin() + ptrdiff_t(first + kMost)};
        current_ -= first;
    }
    layouts_ = std::move(all);
    const float scale = PopupScale(mi.rcWork);
    const LONG w = std::lround(kWidth * scale), h = std::lround((kRow * float(layouts_.size()) + 2 * kPad) * scale);
    const POINT middle{(mi.rcMonitor.left + mi.rcMonitor.right) / 2, (mi.rcMonitor.top + mi.rcMonitor.bottom) / 2};
    const RECT rect{middle.x - w / 2, middle.y - h / 2, middle.x - w / 2 + w, middle.y - h / 2 + h};
    if (const RECT now = panel_.Rect(); panel_.Visible() && EqualRect(&now, &rect))
        panel_.Invalidate();
    else
        panel_.Show(rect, false, middle, true);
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
    for (size_t i = 0; i < layouts_.size(); ++i) {
        const KeyboardLayoutName& name = layouts_[i];
        const float top = kPad + kRow * float(i);
        const bool on = i == current_;
        if (on)
            c.Fill(D2D1::RectF(kPad, top, kWidth - kPad, top + kRow), kRadius - kPad, theme.press);
        const auto weight = on ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
        c.Text(name.tag, D2D1::RectF(kPad, top, kPad + kTag, top + kRow), 16, theme.text, DWRITE_FONT_WEIGHT_SEMI_BOLD, 1);
        const float left = kPad + kTag + 4, right = kWidth - 2 * kPad, middle = name.keyboard.empty() ? top + kRow : top + kRow / 2 + 3;
        c.Text(name.language, D2D1::RectF(left, name.keyboard.empty() ? top : top + 5, right, middle), 14, theme.text, weight);
        if (!name.keyboard.empty())
            c.Text(name.keyboard, D2D1::RectF(left, top + kRow / 2 + 1, right, top + kRow - 5), 11.5f, theme.subtext);
    }
}

} // namespace wuyou
