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
constexpr UINT_PTR kShowTimer = 0x5D01, kAltTimer = 0x5D02, kPeekTimer = 0x5D03, kRefreshTimer = 0x5D04, kFlightTimer = 0x5D05, kQuietTimer = 0x5D06;
// The glass waits a moment (a quick Alt+Tab needs none); Alt is looked at now and then in case its release
// went by unseen; a choice rests a while before its window is peeked at.
constexpr UINT kShowMs = 120, kAltMs = 50, kPeekMs = 650, kRefreshMs = 250, kFlightMaxMs = 2000;
constexpr int kThumbTries = 4;
// The pictures come one after another; the flight to the window's place, then its picture goes once the
// window is in front under it (a moment for that to be on the screen); a quick switch's fade.
constexpr double kReadyLateMs = 150, kAppearMs = 170, kStaggerMs = 14, kFlyMs = 340, kSettleMs = 50, kFadeMs = 130, kFadeOverMs = 200;
// A minimized window comes up under its picture: the picture stays kUpSettleMs after it is seen up (a frame of
// it drawn), at most kUpWaitMs after landing. A quick switch to one grows it into its place from kComeFrom.
constexpr double kUpSettleMs = 90, kUpWaitMs = 600, kComeMs = 260;
// A flight cut short before its window came up: that window's own animation stays off this much longer.
constexpr UINT kQuietLateMs = 800;
constexpr float kComeFrom = 0.9f;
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

// Where the window is, or comes back to when it is restored (minimized): its frame, screen px. Its placement
// is of the whole window, the invisible resize borders on its sides and bottom included, in its work area's
// coordinates (stage_windows.cpp, PlaceDown); maximized again, it fills its work area.
bool PlaceOf(HWND h, RECT& place)
{
    if (!IsIconic(h))
        return FrameOf(h, place);
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!GetWindowPlacement(h, &wp))
        return false;
    RECT r = wp.rcNormalPosition;
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi))
        return false;
    if (wp.flags & WPF_RESTORETOMAXIMIZED) {
        place = mi.rcWork;
        return true;
    }
    if (!(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
        OffsetRect(&r, mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top);
    if (GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME) {
        const UINT dpi = GetDpiForWindow(h);
        const int b = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
        if (r.right - r.left > 2 * b && r.bottom - r.top > b)
            r = RECT{r.left + b, r.top, r.right - b, r.bottom - b};
    }
    place = r;
    return r.right > r.left && r.bottom > r.top;
}

// The part of a window's DWM picture that is the window as it looks. Minimized, the picture is the one from
// before (the window's whole rect), which ThumbnailSourceRect cannot measure: its invisible resize borders, at
// its sides and bottom (maximized, all round), are known from its style and DPI.
RECT SourceOf(HWND h, SIZE source)
{
    const RECT whole{0, 0, source.cx, source.cy};
    if (!IsIconic(h))
        return ThumbnailSourceRect(h, source);
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!(GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME) || !GetWindowPlacement(h, &wp))
        return whole;
    const UINT dpi = GetDpiForWindow(h);
    const int b = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
    const bool maximized = (wp.flags & WPF_RESTORETOMAXIMIZED) != 0;
    LONG w = wp.rcNormalPosition.right - wp.rcNormalPosition.left;
    if (maximized) {
        MONITORINFO mi{sizeof(mi)};
        if (!GetMonitorInfoW(MonitorFromRect(&wp.rcNormalPosition, MONITOR_DEFAULTTONEAREST), &mi))
            return whole;
        w = mi.rcWork.right - mi.rcWork.left + 2 * b;
    }
    if (w <= 2 * b)
        return whole;
    const LONG t = LONG(std::lround(double(b) * double(source.cx) / double(w)));
    const RECT r{t, maximized ? t : 0, source.cx - t, source.cy - t};
    return r.right > r.left && r.bottom > r.top ? r : whole;
}

std::wstring StillKey(const WindowPicture& p) { return L"switch|still|" + std::to_wstring(reinterpret_cast<uintptr_t>(&p)); }

// A kept picture (window_snapshot.h) drawn with its window part filling `r`: the image has kPicturePad px around it.
void DrawStill(Canvas& c, const WindowPicture& p, D2D1_RECT_F r, float opacity)
{
    if (p.image.Empty() || p.width <= 0 || p.height <= 0)
        return;
    const float kx = (r.right - r.left) / float(p.width), ky = (r.bottom - r.top) / float(p.height);
    const float px = float(kPicturePad) * kx, py = float(kPicturePad) * ky;
    c.Image(StillKey(p), p.image, D2D1::RectF(r.left - px, r.top - py, r.right + px, r.bottom + py), opacity);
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
        if (m != WM_TIMER || (w != kFlightTimer && w != kQuietTimer))
            return false;
        if (w == kQuietTimer)
            ReleaseQuietLate();
        else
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
    ReleaseQuietLate();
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
        if (PlaceOf(h, c.place))
            c.aspect = float(c.place.right - c.place.left) / float(c.place.bottom - c.place.top);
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
            const float w = std::clamp(thumbH * c.aspect, thumbH * kMinAspect, thumbH * kMaxAspect);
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
    Layout(); // each card as its window is shaped (PlaceOf), before any picture
    for (Card& c : cards_) {
        c.x = c.rect.left, c.y = c.rect.top, c.vx = c.vy = 0;
        c.chosen = {};
    }
    shown_ = true;
    readyAt_ = 0;
    shownAt_ = ClockMs();
    plate_ = {};
    lastPaint_ = 0;
    const RECT r = glassRect_;
    glass_.Show(r, false, POINT{(r.left + r.right) / 2, (r.top + r.bottom) / 2});
    AttachPictures(); // on the glass now on the screen
    SetTimer(glass_.Hwnd(), kRefreshTimer, kRefreshMs, nullptr);
    if (peekOn_)
        SetTimer(glass_.Hwnd(), kPeekTimer, kPeekMs, nullptr);
    Log(L"switcher: %zu window(s)", cards_.size());
}

// Each window live, as Windows' own switcher shows it: a DWM thumbnail registered on the glass once it is on
// the screen (asked for again as the glass refreshes, a few times, if DWM said no). With none, the picture the
// genie or Stage Manager last kept of the window (as it looked in front), else its app's icon.
void WindowSwitcher::AttachPictures()
{
    for (Card& c : cards_) {
        if (c.thumb || c.tries >= kThumbTries)
            continue;
        ++c.tries;
        HRESULT hr = DwmRegisterThumbnail(glass_.Hwnd(), c.window, &c.thumb);
        SIZE source{};
        if (SUCCEEDED(hr)) {
            hr = DwmQueryThumbnailSourceSize(c.thumb, &source);
            if (!ValidThumbnailSource(hr, source)) {
                DwmUnregisterThumbnail(c.thumb);
                if (SUCCEEDED(hr))
                    hr = E_FAIL;
            }
        }
        if (FAILED(hr)) {
            c.thumb = nullptr;
            if (noThumbLogged_.insert(c.window).second)
                Log(L"switcher: no live picture of %p (0x%08X, try %d, glass %s)", c.window, unsigned(hr), c.tries, glass_.Visible() ? L"shown" : L"hidden");
            if (!c.stillAsked && pictures_) {
                c.stillAsked = true;
                c.still = pictures_(c.window);
            }
            continue;
        }
        c.source = SourceOf(c.window, source);
    }
    glass_.Invalidate();
}

void WindowSwitcher::CloseGlass()
{
    for (UINT_PTR id : {kShowTimer, kPeekTimer, kRefreshTimer})
        KillTimer(glass_.Hwnd(), id);
    for (Card& c : cards_) {
        if (c.thumb) {
            DwmUnregisterThumbnail(c.thumb);
            c.thumb = nullptr;
        }
        if (c.still)
            glass_.ForgetImage(StillKey(*c.still));
        if (!c.bigIcon.Empty())
            glass_.ForgetImage(L"switch|big|" + c.key + L"|" + std::to_wstring(c.bigIconPx));
    }
    cards_.clear();
    if (glass_.Visible())
        glass_.Hide(true);
    shown_ = false;
    readyAt_ = shownAt_ = 0;
}

void WindowSwitcher::Refresh()
{
    if (!shown_)
        return;
    AttachPictures();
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
        if (card.thumb)
            continue; // DWM draws it (UpdateThumbs)
        const float a = Appear(i, c.now), dim = card.iconic ? 0.72f : 1.f;
        if (card.still && card.still->ok) {
            // No live picture: the one kept of it, as it last looked, coming and lifted as a live one.
            DrawStill(c, *card.still, PictureRect(card, (0.94f + 0.06f * a) * (1 + 0.025f * chosen)), a * dim);
            continue;
        }
        // None at all: its app's icon, sharp (asked for at the size it is drawn), on a plain panel of the window's shape.
        const D2D1_RECT_F image = PictureRect(card, 1);
        c.Fill(image, 8, Alpha(t.card, a));
        const float ic = std::min(64.f, std::min(image.right - image.left, image.bottom - image.top) * 0.45f);
        const float mx = (image.left + image.right) / 2, my = (image.top + image.bottom) / 2;
        if (const int px = int(std::lround(ic * c.scale)); px != card.bigIconPx && icon_) {
            if (!card.bigIcon.Empty())
                glass_.ForgetImage(L"switch|big|" + card.key + L"|" + std::to_wstring(card.bigIconPx));
            card.bigIcon = icon_(card.key, px);
            card.bigIconPx = px;
        }
        if (!card.bigIcon.Empty())
            c.Image(L"switch|big|" + card.key + L"|" + std::to_wstring(card.bigIconPx), card.bigIcon,
                    D2D1::RectF(mx - ic / 2, my - ic / 2, mx + ic / 2, my + ic / 2), a * dim);
    }
    if (UpdateThumbs(c.now) || moving)
        c.Continue();
}

float WindowSwitcher::Appear(size_t index, double now) const
{
    // Once the glass is out (onReady); should that not come, a moment after it was shown.
    const double start = readyAt_ > 0 ? readyAt_ : (shownAt_ > 0 ? shownAt_ + kReadyLateMs : 0);
    if (start <= 0)
        return 0.f;
    return motion::EaseOut(float(std::clamp((now - start - double(index) * kStaggerMs) / kAppearMs, 0.0, 1.0)));
}

D2D1_RECT_F WindowSwitcher::PictureRect(const Card& card, float k) const
{
    const float w = card.rect.right - card.rect.left, h = card.rect.bottom - card.rect.top;
    const float bw = w - 2 * kCardPad, bh = h - 2 * kCardPad - kTitleH;
    float aspect = card.aspect;
    if (card.thumb)
        aspect = float(std::max<LONG>(1, card.source.right - card.source.left)) / float(std::max<LONG>(1, card.source.bottom - card.source.top));
    else if (card.still && card.still->ok && card.still->height > 0)
        aspect = float(card.still->width) / float(card.still->height);
    const float dh = std::min(bh, bw / std::max(aspect, 0.01f)) * k, dw = dh * aspect;
    const float cx = card.x + kCardPad + bw / 2, cy = card.y + kCardPad + kTitleH + bh / 2;
    return D2D1::RectF(cx - dw / 2, cy - dh / 2, cx + dw / 2, cy + dh / 2);
}

bool WindowSwitcher::UpdateThumbs(double now)
{
    const float s = glass_.Scale();
    bool coming = false;
    for (size_t i = 0; i < cards_.size(); ++i) {
        Card& card = cards_[i];
        // One after another once the glass is out, each a little larger than it came; the chosen one lifted.
        const float a = Appear(i, now);
        if (a < 1)
            coming = true;
        const D2D1_RECT_F d = PictureRect(card, (0.94f + 0.06f * a) * (1 + 0.025f * card.chosen.value));
        POINT tl = glass_.ContentToScreen(POINT{LONG(std::lround(d.left * s)), LONG(std::lround(d.top * s))});
        card.shown = RECT{tl.x, tl.y, tl.x + LONG(std::lround((d.right - d.left) * s)), tl.y + LONG(std::lround((d.bottom - d.top) * s))};
        if (!card.thumb)
            continue;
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

// The chosen window's picture leaves its card for the window's place, growing to its size: as it lands, the
// window comes to the front under it and the picture goes. A minimized one too: it comes up under the picture
// (its own animation off), never out of the Dock.
void WindowSwitcher::FlyFromCard(size_t index)
{
    const Card& card = cards_[index];
    const HWND target = card.window;
    const bool peeking = peek_.Window() == target;
    const bool iconic = IsIconic(target) != FALSE;
    RECT to{};
    if (IsRectEmpty(&card.shown) || !PlaceOf(target, to)) {
        peek_.Hide();
        CloseGlass();
        Raise(target);
        return;
    }
    Flight f;
    f.picture = f.raise = target;
    f.grow = true;
    f.restore = iconic;
    f.still = card.thumb ? nullptr : card.still;
    f.to = ToF(to);
    f.from = peeking && !iconic ? f.to : ToF(card.shown); // peeked at: its picture is already in its place
    RECT layer = MonitorRect(to), other = MonitorRect(card.shown);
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
// of vanishing in one frame. To a minimized window: it grows into its place (ComeUp).
void WindowSwitcher::FadeOver(HWND front, HWND target)
{
    if (IsIconic(target)) {
        ComeUp(target);
        return;
    }
    RECT frame{};
    if (!front || front == target || !IsWindow(front) || !IsWindowVisible(front) || IsIconic(front) || !FrameOf(front, frame)) {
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

void WindowSwitcher::ComeUp(HWND target)
{
    RECT to{};
    if (!PlaceOf(target, to)) {
        Raise(target);
        return;
    }
    Flight f;
    f.picture = f.raise = target;
    f.grow = f.fadeIn = f.restore = true;
    f.still = pictures_ ? pictures_(target) : nullptr;
    f.to = ToF(to);
    const float cx = (f.to.left + f.to.right) / 2, cy = (f.to.top + f.to.bottom) / 2, hw = (f.to.right - f.to.left) / 2 * kComeFrom,
                hh = (f.to.bottom - f.to.top) / 2 * kComeFrom;
    f.from = D2D1::RectF(cx - hw, cy - hh, cx + hw, cy + hh);
    RECT layer = MonitorRect(to);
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
    // The window live (DWM; minimized, as it last looked), else the picture kept of it.
    SIZE source{};
    HRESULT hr = DwmRegisterThumbnail(layer_.Hwnd(), f.picture, &f.thumb);
    if (SUCCEEDED(hr)) {
        hr = DwmQueryThumbnailSourceSize(f.thumb, &source);
        if (!ValidThumbnailSource(hr, source)) {
            DwmUnregisterThumbnail(f.thumb);
            if (SUCCEEDED(hr))
                hr = E_FAIL;
        }
    }
    if (FAILED(hr)) {
        f.thumb = nullptr;
        if ((!f.still || !f.still->ok) && pictures_)
            f.still = pictures_(f.picture);
        if (!f.still || !f.still->ok) {
            Log(L"switcher: no picture of %p to fly (0x%08X)", f.picture, unsigned(hr));
            layer_.Hide(false);
            return false;
        }
    } else {
        f.still = nullptr;
        f.source = SourceOf(f.picture, source);
    }
    f.start = ClockMs();
    flight_ = std::move(f);
    SetTimer(layer_.Hwnd(), kFlightTimer, kFlightMaxMs, nullptr);
    layer_.Invalidate();
    return true;
}

void WindowSwitcher::PaintFlight(Canvas& c)
{
    Flight& f = flight_;
    if (!f.thumb && !f.still)
        return;
    ++f.frames;
    const double t = c.now - f.start, flyMs = f.fadeIn ? kComeMs : kFlyMs;
    D2D1_RECT_F r = f.to;
    float opacity = 1, lift = 0;
    if (f.grow) {
        const float e = motion::EaseOut(float(t / flyMs));
        r = Between(f.from, f.to, e);
        lift = e;
        if (f.fadeIn)
            opacity = motion::EaseOut(float(std::clamp(t / (flyMs * 0.6), 0.0, 1.0)));
        // One coming up from minimized lands a little early (the picture all but at its size): its app has a
        // moment more to draw it before the picture goes.
        if (t >= flyMs * (f.restore ? 0.86 : 1.0) && !f.raised)
            Land(f);
    } else if (!f.raised && f.frames >= 2) {
        // The picture is on the screen (a frame shown): the window comes to the front under it.
        Land(f);
    }
    if (hidePeek_ && f.frames >= 2) {
        peek_.Hide(); // the picture covers the window's place now
        hidePeek_ = false;
    }
    if (f.raised) {
        // A moment for the window to be in front under its picture, then the picture goes. One coming up from
        // minimized: once a frame of it has been drawn (an app may take a moment), at most kUpWaitMs.
        double settle = f.grow ? kSettleMs : 0.0;
        if (f.restore) {
            if (f.upAt < 0 && IsWindow(f.raise) && !IsIconic(f.raise) && IsWindowVisible(f.raise))
                f.upAt = c.now;
            settle = f.upAt >= 0 ? f.upAt - f.raisedAt + kUpSettleMs : kUpWaitMs;
        }
        const double since = c.now - f.raisedAt - settle, fade = f.grow ? kFadeMs : kFadeOverMs;
        if (since >= fade) {
            EndFlight();
            return;
        }
        opacity = since <= 0 ? 1.f : 1 - motion::EaseOut(float(since / fade));
    }
    // A soft shadow under the flying picture, as under a window (the window's own takes over as it comes).
    const float s = c.scale;
    const D2D1_RECT_F d = D2D1::RectF((r.left - float(layerRect_.left)) / s, (r.top - float(layerRect_.top)) / s, (r.right - float(layerRect_.left)) / s,
                                      (r.bottom - float(layerRect_.top)) / s);
    if (f.grow && lift * opacity > 0.01f) {
        c.BeginBlur();
        c.Fill(D2D1::RectF(d.left + 6, d.top + 12, d.right - 6, d.bottom + 8), 10, D2D1::ColorF(0, 0, 0, 0.28f * lift * opacity));
        c.EndBlur(16);
    }
    if (f.still) {
        DrawStill(c, *f.still, d, std::clamp(opacity, 0.f, 1.f));
        c.Continue();
        return;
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

// Over the window's place: it comes to the front under its picture. Minimized, it comes up there at once, its
// own animation off (quiet_) so that it neither zooms out of the bar nor pours out of the Dock (the genie's way
// of bringing one back, which TaskModel::ActivateWindow would take).
void WindowSwitcher::Land(Flight& f)
{
    f.raised = true;
    f.raisedAt = ClockMs();
    if (f.restore && IsWindow(f.raise) && IsIconic(f.raise)) {
        if (quiet_ && !f.quiet) {
            quiet_(f.raise, true);
            f.quiet = true;
        }
        ForegroundAttach attach(GetForegroundWindow());
        AllowSetForegroundWindow(ASFW_ANY);
        TaskModel::ActivateWindowDirect(f.raise);
        return;
    }
    Raise(f.raise);
}

void WindowSwitcher::EndFlight()
{
    KillTimer(layer_.Hwnd(), kFlightTimer);
    if (flight_.thumb)
        DwmUnregisterThumbnail(flight_.thumb);
    if (flight_.still)
        layer_.ForgetImage(StillKey(*flight_.still));
    if (!flight_.raised && flight_.raise && (flight_.thumb || flight_.still))
        Land(flight_); // never a switch lost
    const HWND quiet = flight_.quiet ? flight_.raise : nullptr;
    flight_ = {};
    if (hidePeek_) {
        peek_.Hide();
        hidePeek_ = false;
    }
    if (layer_.Visible())
        layer_.Hide(false);
    if (!quiet || !quiet_)
        return;
    if (IsWindow(quiet) && IsIconic(quiet)) {
        // Cut short (a new Alt+Tab, the flight's timer) before it came up: its own animation stays off until
        // it has, or it would zoom out of the bar.
        ReleaseQuietLate();
        quietLate_ = quiet;
        SetTimer(layer_.Hwnd(), kQuietTimer, kQuietLateMs, nullptr);
        return;
    }
    quiet_(quiet, false); // its own animations back, now that it is up
}

void WindowSwitcher::ReleaseQuietLate()
{
    KillTimer(layer_.Hwnd(), kQuietTimer);
    if (quietLate_ && quiet_)
        quiet_(quietLate_, false);
    quietLate_ = nullptr;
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
