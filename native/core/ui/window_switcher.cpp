#include "ui/window_switcher.h"

#include "clock.h"
#include "localization.h"
#include "log.h"
#include "shell/shell_taskbar.h"
#include "shell/task_model.h"
#include "ui/window_preview.h"

#include <windowsx.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <string>
#include <unordered_map>

namespace atrium {

namespace {

// DIP. The glass, the cards in it (title row over the picture), the pictures' height range.
constexpr float kRadius = 26, kPad = 14, kCardPad = 10, kTitleH = 26, kGap = 6, kCardR = kRadius - kPad, kIcon = 18;
constexpr float kThumbMaxH = 150, kThumbMinH = 72, kMinAspect = 0.62f, kMaxAspect = 1.9f;
constexpr UINT_PTR kShowTimer = 0x5D01, kAltTimer = 0x5D02, kPeekTimer = 0x5D03, kRefreshTimer = 0x5D04, kFlightTimer = 0x5D05;
// The glass waits a moment (a quick Alt+Tab needs none); Alt is looked at now and then in case its release
// went by unseen; a choice rests a while before its window is peeked at.
constexpr UINT kShowMs = 120, kAltMs = 50, kPeekMs = 650, kRefreshMs = 250, kFlightMaxMs = 1500;
// The pictures come one after another; the flight to the window's place, then its picture goes once the
// window is in front under it (a moment for that to be on the screen); a quick switch's fade.
constexpr double kAppearMs = 170, kStaggerMs = 14, kFlyMs = 320, kSettleMs = 50, kFadeMs = 130, kFadeOverMs = 200;
constexpr motion::Spring kGlide{0.32f, 0.86f};  // cards closing up as one goes
constexpr motion::Spring kChoice{0.26f, 0.84f}; // the plate from card to card

D2D1_COLOR_F Alpha(D2D1_COLOR_F c, float a) { return D2D1::ColorF(c.r, c.g, c.b, c.a * a); }

D2D1_COLOR_F Mix(D2D1_COLOR_F a, D2D1_COLOR_F b, float t)
{
    return D2D1::ColorF(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t);
}

D2D1_RECT_F Between(const D2D1_RECT_F& a, const D2D1_RECT_F& b, float t)
{
    return D2D1::RectF(a.left + (b.left - a.left) * t, a.top + (b.top - a.top) * t, a.right + (b.right - a.right) * t, a.bottom + (b.bottom - a.bottom) * t);
}

D2D1_RECT_F ToF(const RECT& r) { return D2D1::RectF(float(r.left), float(r.top), float(r.right), float(r.bottom)); }

std::wstring TitleOf(HWND h)
{
    // Never GetWindowText: it sends a message to the window's thread, which may be hung.
    wchar_t buf[256] = {};
    const int n = InternalGetWindowText(h, buf, 256);
    return std::wstring(buf, size_t(std::max(n, 0)));
}

bool Cloaked(HWND h)
{
    BOOL cloaked = FALSE;
    return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != FALSE;
}

bool FrameOf(HWND h, RECT& r)
{
    return (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))) || GetWindowRect(h, &r)) && r.right > r.left && r.bottom > r.top;
}

RECT MonitorRect(const RECT& r)
{
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcMonitor;
}

} // namespace

WindowSwitcher::WindowSwitcher(HINSTANCE instance, std::function<std::vector<SwitchWindow>()> windows, std::function<IconImage(const std::wstring&, int)> icon)
    : glass_(instance, L"Atrium Switcher", false),
      layer_(instance, L"Atrium Switch", false, 0, false, true),
      peek_(instance),
      windows_(std::move(windows)),
      icon_(std::move(icon))
{
    glass_.SetRadius(kRadius);
    glass_.paint = [this](Canvas& c) { Paint(c); };
    glass_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); };
    glass_.onDismiss = [this] { Cancel(); };
    glass_.onReady = [this] {
        // The glass has popped out: the pictures come into it.
        readyAt_ = ClockMs();
        glass_.Invalidate();
    };
    layer_.SetGlassless(true);
    layer_.paint = [this](Canvas& c) { PaintFlight(c); };
    layer_.message = [this](UINT m, WPARAM w, LPARAM, LRESULT&) {
        if (m != WM_TIMER || w != kFlightTimer)
            return false;
        EndFlight(); // its frames stopped coming: the window comes to the front all the same
        return true;
    };
}

WindowSwitcher::~WindowSwitcher()
{
    active_ = false;
    flight_.raise = nullptr;
    EndFlight();
    CloseGlass();
    peek_.Hide();
}

void WindowSwitcher::Command(SwitchCommand command)
{
    switch (command) {
    case SwitchCommand::Begin: Begin(false); break;
    case SwitchCommand::BeginBack: Begin(true); break;
    case SwitchCommand::Next:
    case SwitchCommand::Right: Step(1); break;
    case SwitchCommand::Previous:
    case SwitchCommand::Left: Step(-1); break;
    case SwitchCommand::Up: Across(-1); break;
    case SwitchCommand::Down: Across(1); break;
    case SwitchCommand::Commit: Commit(); break;
    case SwitchCommand::Cancel: Cancel(); break;
    case SwitchCommand::Close: CloseChosen(); break;
    case SwitchCommand::None: break;
    }
}

void WindowSwitcher::Foreground(HWND window)
{
    HWND root = window ? GetAncestor(window, GA_ROOTOWNER) : nullptr;
    DWORD pid = 0;
    if (!root || !GetWindowThreadProcessId(root, &pid) || pid == GetCurrentProcessId())
        return;
    std::erase(recent_, root);
    recent_.insert(recent_.begin(), root);
    if (recent_.size() > 64)
        recent_.resize(64);
}

void WindowSwitcher::SetPeek(bool on)
{
    peekOn_ = on;
    if (!on) {
        KillTimer(glass_.Hwnd(), kPeekTimer);
        peek_.Hide();
    }
}

void WindowSwitcher::Stop()
{
    if (active_)
        Cancel();
    EndFlight();
}

// The windows in Windows' Alt+Tab order: the one in front, then those most recently in front, then the rest as
// they lie (top first). Each one the bar shows, on this virtual desktop.
std::vector<WindowSwitcher::Card> WindowSwitcher::Collect()
{
    std::unordered_map<HWND, SwitchWindow> keys;
    for (SwitchWindow& w : windows_ ? windows_() : std::vector<SwitchWindow>{})
        if (w.window && IsWindow(w.window) && IsWindowVisible(w.window) && !Cloaked(w.window))
            keys.emplace(w.window, std::move(w));
    std::vector<HWND> order;
    auto add = [&](HWND h) {
        if (keys.contains(h) && std::ranges::find(order, h) == order.end())
            order.push_back(h);
    };
    add(front_);
    std::erase_if(recent_, [](HWND h) { return !IsWindow(h); });
    for (HWND h : recent_)
        add(h);
    std::vector<HWND> stack;
    EnumWindows(
        [](HWND h, LPARAM l) -> BOOL {
            reinterpret_cast<std::vector<HWND>*>(l)->push_back(h);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&stack));
    for (HWND h : stack)
        add(h);
    std::vector<Card> cards;
    for (HWND h : order) {
        Card c;
        c.window = h;
        c.key = keys[h].key;
        c.title = TitleOf(h);
        if (c.title.empty())
            c.title = keys[h].name.empty() ? Tr(L"Windows") : keys[h].name;
        c.iconic = IsIconic(h) != FALSE;
        cards.push_back(std::move(c));
    }
    return cards;
}

void WindowSwitcher::Begin(bool back)
{
    if (active_) {
        Step(back ? -1 : 1);
        return;
    }
    EndFlight(); // the last switch's picture: done now
    CloseGlass();
    const HWND fg = GetForegroundWindow();
    front_ = fg ? GetAncestor(fg, GA_ROOTOWNER) : nullptr;
    cards_ = Collect();
    if (cards_.empty())
        return;
    active_ = true;
    const bool frontFirst = cards_.front().window == front_;
    chosen_ = back ? cards_.size() - 1 : (frontFirst && cards_.size() > 1 ? 1 : 0);
    mouseSeen_ = mouseMoved_ = false;
    SetTimer(glass_.Hwnd(), kShowTimer, kShowMs, nullptr);
    SetTimer(glass_.Hwnd(), kAltTimer, kAltMs, nullptr);
}

void WindowSwitcher::Step(int by)
{
    if (!active_) {
        Begin(by < 0); // Alt still held after a click or Esc: Tab begins again
        return;
    }
    const size_t n = cards_.size();
    if (n == 0)
        return;
    Choose((chosen_ + n + size_t(by < 0 ? n - 1 : 1)) % n);
    ShowGlass(); // a second Tab: no wait
}

void WindowSwitcher::Across(int rows)
{
    if (!active_ || cards_.empty())
        return;
    ShowGlass();
    std::vector<D2D1_RECT_F> rects;
    for (const Card& c : cards_)
        rects.push_back(c.rect);
    Choose(CardAcross(rects, chosen_, rows));
}

void WindowSwitcher::Choose(size_t index)
{
    if (index >= cards_.size() || index == chosen_)
        return;
    chosen_ = index;
    if (!shown_)
        return;
    glass_.Invalidate();
    KillTimer(glass_.Hwnd(), kPeekTimer);
    if (peekOn_)
        SetTimer(glass_.Hwnd(), kPeekTimer, peek_.Window() ? 0 : kPeekMs, nullptr); // peeking: the next one at once
}

void WindowSwitcher::Layout()
{
    MONITORINFO mi{sizeof(mi)};
    POINT pt{};
    GetCursorPos(&pt);
    const HMONITOR monitor =
        front_ && IsWindow(front_) && !IsIconic(front_) ? MonitorFromWindow(front_, MONITOR_DEFAULTTONEAREST) : MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    GetMonitorInfoW(monitor, &mi);
    const RECT& work = mi.rcWork;
    const float scale = PopupScale(work);
    const float maxW = float(work.right - work.left) / scale * 0.88f - 2 * kPad, maxH = float(work.bottom - work.top) / scale * 0.8f - 2 * kPad;
    std::vector<D2D1_RECT_F> rects;
    D2D1_SIZE_F size{};
    for (float thumbH = kThumbMaxH;; thumbH -= 6) {
        std::vector<D2D1_SIZE_F> sizes;
        for (const Card& c : cards_) {
            const float aspect = float(std::max<LONG>(1, c.source.right - c.source.left)) / float(std::max<LONG>(1, c.source.bottom - c.source.top));
            const float w = std::clamp(thumbH * aspect, thumbH * kMinAspect, thumbH * kMaxAspect);
            sizes.push_back(D2D1::SizeF(w + 2 * kCardPad, kCardPad + kTitleH + thumbH + kCardPad));
        }
        rects = FlowCards(sizes, maxW, kGap, size);
        if (size.height <= maxH || thumbH - 6 < kThumbMinH)
            break;
    }
    for (size_t i = 0; i < cards_.size(); ++i)
        cards_[i].rect = D2D1::RectF(rects[i].left + kPad, rects[i].top + kPad, rects[i].right + kPad, rects[i].bottom + kPad);
    size_ = D2D1::SizeF(std::max(size.width + 2 * kPad, 160.f), size.height + 2 * kPad);
    const LONG w = LONG(std::lround(size_.width * scale)), h = LONG(std::lround(size_.height * scale));
    const LONG x = (work.left + work.right - w) / 2, y = (work.top + work.bottom - h) / 2;
    glassRect_ = RECT{x, y, x + w, y + h};
}

void WindowSwitcher::ShowGlass()
{
    if (shown_ || !active_ || cards_.empty())
        return;
    KillTimer(glass_.Hwnd(), kShowTimer);
    // Each window live, as Windows' own switcher shows it: a thumbnail registered on the glass.
    for (Card& c : cards_) {
        c.source = RECT{0, 0, 16, 10};
        if (FAILED(DwmRegisterThumbnail(glass_.Hwnd(), c.window, &c.thumb))) {
            c.thumb = nullptr;
            continue;
        }
        SIZE source{};
        if (!ValidThumbnailSource(DwmQueryThumbnailSourceSize(c.thumb, &source), source)) {
            DwmUnregisterThumbnail(c.thumb);
            c.thumb = nullptr;
            continue;
        }
        c.source = ThumbnailSourceRect(c.window, source);
    }
    Layout();
    for (Card& c : cards_) {
        c.x = c.rect.left, c.y = c.rect.top, c.vx = c.vy = 0;
        c.chosen = {};
    }
    shown_ = true;
    readyAt_ = 0;
    plate_ = {};
    lastPaint_ = 0;
    const RECT r = glassRect_;
    glass_.Show(r, false, POINT{(r.left + r.right) / 2, (r.top + r.bottom) / 2});
    SetTimer(glass_.Hwnd(), kRefreshTimer, kRefreshMs, nullptr);
    if (peekOn_)
        SetTimer(glass_.Hwnd(), kPeekTimer, kPeekMs, nullptr);
    Log(L"switcher: %zu window(s)", cards_.size());
}

void WindowSwitcher::CloseGlass()
{
    for (UINT_PTR id : {kShowTimer, kPeekTimer, kRefreshTimer})
        KillTimer(glass_.Hwnd(), id);
    for (Card& c : cards_)
        if (c.thumb) {
            DwmUnregisterThumbnail(c.thumb);
            c.thumb = nullptr;
        }
    cards_.clear();
    if (glass_.Visible())
        glass_.Hide(true);
    shown_ = false;
    readyAt_ = 0;
}

void WindowSwitcher::Refresh()
{
    if (!shown_)
        return;
    const HWND chosen = chosen_ < cards_.size() ? cards_[chosen_].window : nullptr;
    const size_t before = cards_.size();
    std::erase_if(cards_, [](Card& c) {
        if (IsWindow(c.window) && IsWindowVisible(c.window))
            return false;
        if (c.thumb)
            DwmUnregisterThumbnail(c.thumb);
        return true;
    });
    if (cards_.size() == before)
        return;
    if (cards_.empty()) {
        Cancel();
        return;
    }
    const auto at = std::ranges::find_if(cards_, [&](const Card& c) { return c.window == chosen; });
    chosen_ = at != cards_.end() ? size_t(at - cards_.begin()) : std::min(chosen_, cards_.size() - 1);
    // The rest close up: each glides from where it is (the glass's new place counted) to its new place.
    const RECT was = glassRect_;
    Layout();
    const float s = glass_.Scale();
    for (Card& c : cards_)
        c.x += float(was.left - glassRect_.left) / s, c.y += float(was.top - glassRect_.top) / s;
    plate_.x += float(was.left - glassRect_.left) / s, plate_.y += float(was.top - glassRect_.top) / s;
    glass_.Move(glassRect_);
    glass_.Invalidate();
}

void WindowSwitcher::Paint(Canvas& c)
{
    const Theme& t = c.theme;
    const float dt = lastPaint_ > 0 ? float(std::clamp(c.now - lastPaint_, 0.0, 50.0) / 1000.0) : 0.f;
    lastPaint_ = c.now;
    if (c.panel)
        c.Fill(D2D1::RectF(0, 0, size_.width, size_.height), kRadius, t.panel);
    bool moving = false;
    for (Card& card : cards_) {
        kGlide.Step(card.x, card.vx, card.rect.left, dt);
        kGlide.Step(card.y, card.vy, card.rect.top, dt);
        if (motion::Spring::AtRest(card.x, card.vx, card.rect.left, 0.05f) && motion::Spring::AtRest(card.y, card.vy, card.rect.top, 0.05f))
            card.x = card.rect.left, card.y = card.rect.top, card.vx = card.vy = 0;
        else
            moving = true;
    }
    // The choice: a plate under the chosen card, gliding to the next as the choice moves.
    if (chosen_ < cards_.size()) {
        const Card& k = cards_[chosen_];
        const float w = k.rect.right - k.rect.left, h = k.rect.bottom - k.rect.top;
        if (!plate_.set)
            plate_ = Plate{k.x, k.y, 0, 0, w, h, true};
        kChoice.Step(plate_.x, plate_.vx, k.x, dt);
        kChoice.Step(plate_.y, plate_.vy, k.y, dt);
        plate_.w = motion::Approach(plate_.w, w, double(dt) * 1000, 26);
        plate_.h = motion::Approach(plate_.h, h, double(dt) * 1000, 26);
        if (!motion::Spring::AtRest(plate_.x, plate_.vx, k.x, 0.05f) || !motion::Spring::AtRest(plate_.y, plate_.vy, k.y, 0.05f) ||
            std::fabs(plate_.w - w) > 0.1f || std::fabs(plate_.h - h) > 0.1f)
            moving = true;
        const D2D1_RECT_F plate = D2D1::RectF(plate_.x, plate_.y, plate_.x + plate_.w, plate_.y + plate_.h);
        c.Fill(plate, kCardR, t.press);
        c.Stroke(D2D1::RectF(plate.left + 0.5f, plate.top + 0.5f, plate.right - 0.5f, plate.bottom - 0.5f), kCardR - 0.5f, Alpha(t.text, 0.14f), 1);
    }
    const int iconPx = int(std::lround(kIcon * c.scale));
    for (size_t i = 0; i < cards_.size(); ++i) {
        Card& card = cards_[i];
        const float chosen = card.chosen.Step(i == chosen_, c.now);
        if (card.chosen.moving)
            moving = true;
        const float w = card.rect.right - card.rect.left, h = card.rect.bottom - card.rect.top;
        const D2D1_RECT_F r = D2D1::RectF(card.x, card.y, card.x + w, card.y + h);
        // The title row: the app's icon, the window's title (brighter when chosen).
        const float top = r.top + kCardPad, mid = top + kTitleH / 2 - 1;
        float left = r.left + kCardPad + 1;
        if (card.icon.Empty() && icon_)
            card.icon = icon_(card.key, iconPx);
        const std::wstring iconKey = L"switch|" + card.key + L"|" + std::to_wstring(iconPx);
        if (!card.icon.Empty()) {
            c.Image(iconKey, card.icon, D2D1::RectF(left, mid - kIcon / 2, left + kIcon, mid + kIcon / 2));
            left += kIcon + 7;
        }
        c.Text(card.title, D2D1::RectF(left, top - 1, r.right - kCardPad, top + kTitleH - 1), 12.5f, Mix(t.subtext, t.text, chosen), DWRITE_FONT_WEIGHT_MEDIUM);
        if (!card.thumb) {
            // No picture from DWM: the app's icon, large, on a card.
            const D2D1_RECT_F image = D2D1::RectF(r.left + kCardPad, top + kTitleH, r.right - kCardPad, r.bottom - kCardPad);
            c.Fill(image, kCardR - 4, t.card);
            const float ic = std::min(56.f, (image.bottom - image.top) * 0.5f), mx = (image.left + image.right) / 2, my = (image.top + image.bottom) / 2;
            if (!card.icon.Empty())
                c.Image(iconKey, card.icon, D2D1::RectF(mx - ic / 2, my - ic / 2, mx + ic / 2, my + ic / 2), 0.9f);
        }
    }
    if (UpdateThumbs(c.now) || moving)
        c.Continue();
}

bool WindowSwitcher::UpdateThumbs(double now)
{
    const float s = glass_.Scale();
    bool coming = false;
    for (size_t i = 0; i < cards_.size(); ++i) {
        Card& card = cards_[i];
        if (!card.thumb)
            continue;
        // One after another once the glass is out, each a little larger than it came; the chosen one lifted.
        const float a = readyAt_ > 0 ? motion::EaseOut(float((now - readyAt_ - double(i) * kStaggerMs) / kAppearMs)) : 0.f;
        if (readyAt_ > 0 && a < 1)
            coming = true;
        const float k = (0.94f + 0.06f * a) * (1 + 0.025f * card.chosen.value);
        const float w = card.rect.right - card.rect.left, h = card.rect.bottom - card.rect.top;
        const float bw = w - 2 * kCardPad, bh = h - 2 * kCardPad - kTitleH;
        const float sw = float(std::max<LONG>(1, card.source.right - card.source.left)), sh = float(std::max<LONG>(1, card.source.bottom - card.source.top));
        const float fit = std::min(bw / sw, bh / sh), dw = sw * fit * k, dh = sh * fit * k;
        const float cx = card.x + kCardPad + bw / 2, cy = card.y + kCardPad + kTitleH + bh / 2;
        POINT tl = glass_.ContentToScreen(POINT{LONG(std::lround((cx - dw / 2) * s)), LONG(std::lround((cy - dh / 2) * s))});
        card.shown = RECT{tl.x, tl.y, tl.x + LONG(std::lround(dw * s)), tl.y + LONG(std::lround(dh * s))};
        ScreenToClient(glass_.Hwnd(), &tl);
        DWM_THUMBNAIL_PROPERTIES p{};
        p.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
        p.rcDestination = RECT{tl.x, tl.y, tl.x + (card.shown.right - card.shown.left), tl.y + (card.shown.bottom - card.shown.top)};
        p.rcSource = card.source;
        p.fVisible = a > 0.01f;
        // A minimized window shows as it was, a little faded: it is away, and comes back as it went.
        p.opacity = BYTE(std::lround(255 * a * (card.iconic ? 0.72f : 1.f)));
        p.fSourceClientAreaOnly = FALSE;
        DwmUpdateThumbnailProperties(card.thumb, &p);
    }
    return coming;
}

int WindowSwitcher::CardAt(POINT content) const
{
    const float s = glass_.Scale(), x = float(content.x) / s, y = float(content.y) / s;
    for (size_t i = 0; i < cards_.size(); ++i) {
        const D2D1_RECT_F& r = cards_[i].rect;
        if (x >= r.left && x < r.right && y >= r.top && y < r.bottom)
            return int(i);
    }
    return -1;
}

bool WindowSwitcher::Message(UINT m, WPARAM w, LPARAM l, LRESULT& result)
{
    (void)result;
    const POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    switch (m) {
    case WM_TIMER:
        switch (w) {
        case kShowTimer:
            KillTimer(glass_.Hwnd(), kShowTimer);
            ShowGlass();
            return true;
        case kAltTimer:
            if (active_ && (GetAsyncKeyState(VK_MENU) & 0x8000) == 0) {
                Log(L"switcher: Alt went up unseen");
                Commit();
            }
            if (!active_)
                KillTimer(glass_.Hwnd(), kAltTimer);
            return true;
        case kPeekTimer:
            KillTimer(glass_.Hwnd(), kPeekTimer);
            if (active_ && shown_ && peekOn_ && chosen_ < cards_.size())
                peek_.Show(cards_[chosen_].window);
            return true;
        case kRefreshTimer: Refresh(); return true;
        default: return false;
        }
    case WM_MOUSEMOVE: {
        // The glass came up under a pointer at rest: it chooses only once it moves.
        if (!mouseSeen_) {
            mouseSeen_ = true;
            firstMouse_ = pt;
            return true;
        }
        if (!mouseMoved_ && std::abs(pt.x - firstMouse_.x) + std::abs(pt.y - firstMouse_.y) < 4)
            return true;
        mouseMoved_ = true;
        if (const int i = CardAt(pt); i >= 0 && active_)
            Choose(size_t(i));
        return true;
    }
    case WM_LBUTTONDOWN: return true;
    case WM_LBUTTONUP:
        if (const int i = CardAt(pt); i >= 0 && active_) {
            Choose(size_t(i));
            Commit();
        }
        return true;
    default: return false;
    }
}

void WindowSwitcher::Commit()
{
    if (!active_)
        return;
    active_ = false;
    KillTimer(glass_.Hwnd(), kAltTimer);
    const HWND target = chosen_ < cards_.size() ? cards_[chosen_].window : nullptr;
    if (!target || !IsWindow(target) || (target == front_ && !IsIconic(target))) {
        peek_.Hide();
        CloseGlass();
        return;
    }
    Log(L"switcher: to %p%s", target, shown_ ? L"" : L" (quick)");
    if (shown_) {
        FlyFromCard(chosen_);
        return;
    }
    // Only an app's window fades over (not the desktop, nor one of Atrium's own).
    const bool listed = std::ranges::any_of(cards_, [this](const Card& c) { return c.window == front_; });
    CloseGlass();
    FadeOver(listed ? front_ : nullptr, target);
}

void WindowSwitcher::Cancel()
{
    if (!active_ && !shown_)
        return;
    active_ = false;
    KillTimer(glass_.Hwnd(), kAltTimer);
    peek_.Hide();
    CloseGlass();
}

void WindowSwitcher::CloseChosen()
{
    if (!active_ || chosen_ >= cards_.size())
        return;
    ShowGlass();
    // As the window's close button: the app may ask first; its card goes once the window has (Refresh).
    if (TaskModel::CloseWindow(cards_[chosen_].window))
        Log(L"switcher: asked %p to close", cards_[chosen_].window);
}

// The chosen window's picture leaves its card for the window's place: as it lands, the window comes to the
// front under it and the picture goes. Minimized (or waiting in Stage Manager's strip), it comes back as the
// Dock or the strip brings it back.
void WindowSwitcher::FlyFromCard(size_t index)
{
    const Card& card = cards_[index];
    const HWND target = card.window;
    const bool peeking = peek_.Window() == target;
    const bool hasThumb = card.thumb != nullptr;
    const RECT shown = card.shown;
    RECT frame{};
    if (card.iconic || IsIconic(target) || !hasThumb || !FrameOf(target, frame)) {
        peek_.Hide();
        CloseGlass();
        Raise(target);
        return;
    }
    Flight f;
    f.picture = f.raise = target;
    f.grow = true;
    f.to = ToF(frame);
    f.from = peeking ? f.to : ToF(shown); // peeked at: its picture is already in its place
    RECT layer = MonitorRect(frame), other = MonitorRect(shown);
    UnionRect(&layer, &layer, &other);
    --layer.bottom; // not the whole screen: Windows would take it for a full-screen app (stage_layout.cpp)
    const bool flying = StartFlight(f, layer);
    CloseGlass(); // the card's own picture goes as the flight's takes its place
    if (!flying) {
        peek_.Hide();
        Raise(target);
        return;
    }
    hidePeek_ = peek_.Window() != nullptr;
}

// A quick Alt+Tab: the window comes to the front at once, and the one that was in front fades over it instead
// of vanishing in one frame.
void WindowSwitcher::FadeOver(HWND front, HWND target)
{
    RECT frame{};
    if (!front || front == target || !IsWindow(front) || !IsWindowVisible(front) || IsIconic(front) || IsIconic(target) || !FrameOf(front, frame)) {
        Raise(target);
        return;
    }
    Flight f;
    f.picture = front;
    f.raise = target;
    f.from = f.to = ToF(frame);
    RECT layer = MonitorRect(frame);
    --layer.bottom;
    if (!StartFlight(f, layer))
        Raise(target);
}

bool WindowSwitcher::StartFlight(Flight f, RECT layer)
{
    layerRect_ = layer;
    if (!layer_.Visible())
        layer_.Show(layer, false, POINT{layer.left, layer.top}, false);
    else
        layer_.Move(layer);
    if (FAILED(DwmRegisterThumbnail(layer_.Hwnd(), f.picture, &f.thumb))) {
        f.thumb = nullptr;
        layer_.Hide(false);
        return false;
    }
    SIZE source{};
    if (!ValidThumbnailSource(DwmQueryThumbnailSourceSize(f.thumb, &source), source)) {
        DwmUnregisterThumbnail(f.thumb);
        layer_.Hide(false);
        return false;
    }
    f.source = ThumbnailSourceRect(f.picture, source);
    f.start = ClockMs();
    flight_ = f;
    SetTimer(layer_.Hwnd(), kFlightTimer, kFlightMaxMs, nullptr);
    layer_.Invalidate();
    return true;
}

void WindowSwitcher::PaintFlight(Canvas& c)
{
    Flight& f = flight_;
    if (!f.thumb)
        return;
    ++f.frames;
    const double t = c.now - f.start;
    D2D1_RECT_F r = f.to;
    float opacity = 1, lift = 0;
    if (f.grow) {
        const float e = motion::EaseOut(float(t / kFlyMs));
        r = Between(f.from, f.to, e);
        lift = e;
        if (t >= kFlyMs && !f.raised) {
            Raise(f.raise);
            f.raised = true;
            f.raisedAt = c.now;
        }
    } else if (!f.raised && f.frames >= 2) {
        // The picture is on the screen (a frame shown): the window comes to the front under it.
        Raise(f.raise);
        f.raised = true;
        f.raisedAt = c.now;
    }
    if (hidePeek_ && f.frames >= 2) {
        peek_.Hide(); // the picture covers the window's place now
        hidePeek_ = false;
    }
    if (f.raised) {
        // A moment for the window to be in front under its picture, then the picture goes.
        const double since = c.now - f.raisedAt - (f.grow ? kSettleMs : 0.0), fade = f.grow ? kFadeMs : kFadeOverMs;
        if (since >= fade) {
            EndFlight();
            return;
        }
        opacity = since <= 0 ? 1.f : 1 - motion::EaseOut(float(since / fade));
    }
    // A soft shadow under the flying picture, as under a window (the window's own takes over as it comes).
    if (f.grow && lift * opacity > 0.01f) {
        const float s = c.scale;
        const D2D1_RECT_F d = D2D1::RectF((r.left - float(layerRect_.left)) / s, (r.top - float(layerRect_.top)) / s, (r.right - float(layerRect_.left)) / s,
                                          (r.bottom - float(layerRect_.top)) / s);
        c.BeginBlur();
        c.Fill(D2D1::RectF(d.left + 6, d.top + 12, d.right - 6, d.bottom + 8), 10, D2D1::ColorF(0, 0, 0, 0.28f * lift * opacity));
        c.EndBlur(16);
    }
    POINT tl{LONG(std::lround(r.left)), LONG(std::lround(r.top))};
    ScreenToClient(layer_.Hwnd(), &tl);
    DWM_THUMBNAIL_PROPERTIES p{};
    p.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
    p.rcDestination = RECT{tl.x, tl.y, tl.x + LONG(std::lround(r.right - r.left)), tl.y + LONG(std::lround(r.bottom - r.top))};
    p.rcSource = f.source;
    p.fVisible = TRUE;
    p.opacity = BYTE(std::lround(255 * std::clamp(opacity, 0.f, 1.f)));
    p.fSourceClientAreaOnly = FALSE;
    DwmUpdateThumbnailProperties(f.thumb, &p);
    c.Continue();
}

void WindowSwitcher::EndFlight()
{
    KillTimer(layer_.Hwnd(), kFlightTimer);
    if (flight_.thumb)
        DwmUnregisterThumbnail(flight_.thumb);
    const HWND raise = flight_.raised ? nullptr : flight_.raise;
    flight_ = {};
    if (hidePeek_) {
        peek_.Hide();
        hidePeek_ = false;
    }
    if (layer_.Visible())
        layer_.Hide(false);
    if (raise)
        Raise(raise); // never a switch lost
}

void WindowSwitcher::Raise(HWND window)
{
    if (!IsWindow(window))
        return;
    // The user's own switch: the foreground is ours to give (as for the Windows key's Win + digit).
    ForegroundAttach attach(GetForegroundWindow());
    AllowSetForegroundWindow(ASFW_ANY);
    TaskModel::ActivateWindow(window);
}

} // namespace atrium
