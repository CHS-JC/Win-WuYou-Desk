#include "ui/window_overview.h"

#include "clock.h"
#include "localization.h"
#include "log.h"
#include "shell/shell_taskbar.h"
#include "shell/task_model.h"
#include "ui/overview_layout.h"
#include "ui/window_place.h"
#include "ui/window_preview.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace atrium {

namespace {

// DIP. Room round the windows (the Task View button above them), between them (each one's title under it).
constexpr float kMarginX = 56, kMarginTop = 64, kMarginBottom = 36, kGapX = 40, kGapY = 58, kMaxScale = 0.72f;
constexpr float kTitleGap = 10, kTitleH = 22, kTitleIcon = 18, kCloseD = 16, kRing = 4, kButtonH = 30;
// The windows spread and come back on one spring, critically damped: nothing passes its place (each one ends
// exactly over its window). The desktop darkens by kDim as they spread; the one under the pointer lifts by kLift.
constexpr motion::Spring kSpread{0.46f, 1.f};
// Held by the fingers (the touchpad), the first frames seen catch up with them rather than jump to where they are.
// They move on every refresh, not only when the pad reports: where the fingers will be as the frame is seen, from
// where they were last and how fast they went, at most kAheadMs on.
constexpr motion::Spring kCatch{0.1f, 1.f};
constexpr double kAheadMs = 16;
constexpr float kDim = 0.42f, kLift = 0.03f;
// The ring round the chosen one comes once its window is still (in kRingInMs; on the way back it goes in
// kRingOutMs, the others at once): DWM shows the pictures a frame ahead of what is drawn under them, and a ring
// round a moving one showed a frame behind it, a band along the side it moves away from.
constexpr float kRingInMs = 140, kRingOutMs = 60;
// Nearly there, the rest of the way at once (Paint): within kSnapPx, slower than kSnapPxPerSecond.
constexpr float kSnapPx = 2.5f, kSnapPxPerSecond = 90;
// They come up in front once nearly back (kLandAt of the way); the layer goes kSettleMs after they are, a window
// coming up from minimized once it is seen up (kUpSettleMs, at most kUpWaitMs). A closed window's picture fades
// in kGoneMs, the rest glide together in kGlideMs. An app that asks before closing (a save dialog) is shown after
// kAskMs.
constexpr float kLandAt = 0.14f;
constexpr double kSettleMs = 60, kUpSettleMs = 180, kUpWaitMs = 600, kGoneMs = 180, kGlideMs = 320, kAskMs = 700;
constexpr UINT_PTR kRefreshTimer = 0x5E01, kFinishTimer = 0x5E02, kQuietTimer = 0x5E03;
constexpr UINT kRefreshMs = 250, kFinishMs = 2000, kQuietLateMs = 800;
// Done: the layer goes from the message loop, never inside its own frame (hiding it there would take the
// device from under the frame being drawn).
constexpr UINT kEndMessage = WM_APP + 0x31;
// Nearly back: the chosen window comes up from the message loop too (an app slow to answer held the frame).
constexpr UINT kRaiseMessage = WM_APP + 0x33;

D2D1_RECT_F Between(const D2D1_RECT_F& a, const D2D1_RECT_F& b, float t)
{
    return D2D1::RectF(a.left + (b.left - a.left) * t, a.top + (b.top - a.top) * t, a.right + (b.right - a.right) * t, a.bottom + (b.bottom - a.bottom) * t);
}

D2D1_RECT_F Scaled(const D2D1_RECT_F& r, float k)
{
    const float cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, hw = (r.right - r.left) / 2 * k, hh = (r.bottom - r.top) / 2 * k;
    return D2D1::RectF(cx - hw, cy - hh, cx + hw, cy + hh);
}

bool Inside(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }

bool Covers(const D2D1_RECT_F& over, const D2D1_RECT_F& r)
{
    return over.left <= r.left + 0.5f && over.top <= r.top + 0.5f && over.right >= r.right - 0.5f && over.bottom >= r.bottom - 0.5f;
}

std::wstring TitleOf(HWND h)
{
    wchar_t buf[256] = {};
    const int n = InternalGetWindowText(h, buf, 256); // never GetWindowText: the window's thread may hang
    return std::wstring(buf, size_t(std::max(n, 0)));
}

bool Cloaked(HWND h)
{
    BOOL cloaked = FALSE;
    return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != FALSE;
}

} // namespace

WindowOverview::WindowOverview(HINSTANCE instance, std::function<std::vector<SwitchWindow>()> windows, std::function<IconImage(const std::wstring&, int)> icon)
    : layer_(instance, L"Atrium Overview", true, 0, false, false),
      windows_(std::move(windows)),
      icon_(std::move(icon))
{
    layer_.SetGlassless(true);
    layer_.SetUnderGlass(true); // the bars' glass shows it, as it shows the windows
    layer_.paint = [this](Canvas& c) { Paint(c); };
    layer_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); };
    layer_.onDismiss = [this] {
        if (phase_ == Phase::Open)
            Back(front_, true);
    };
    layer_.onPresented = [this] {
        // Seen only once a frame with the pictures is on the screen: it then looks just as the screen did.
        if (phase_ != Phase::Hidden && !revealed_ && readyFrame_) {
            layer_.SetRegion(D2D1::RectF(0, 0, 0, 0));
            revealed_ = true;
        }
    };
}

WindowOverview::~WindowOverview() { Stop(); }

bool WindowOverview::Open() const { return phase_ == Phase::Open; }

void WindowOverview::Toggle()
{
    if (phase_ == Phase::Open)
        Back(front_, true);
    else if (phase_ == Phase::Hidden)
        Show();
    // On its way out: Win+Tab again once it has gone.
}

bool WindowOverview::Grab()
{
    if (phase_ == Phase::Closing)
        return false;
    if (phase_ == Phase::Hidden) {
        Show();
        if (phase_ != Phase::Open)
            return false;
        selected_ = -1; // none ringed until the keys or the pointer choose (Win+Tab's first is for the keys)
    }
    grabbed_ = true;
    caught_ = false;
    grabP_ = p_;
    grabV_ = v_ = 0;
    grabAt_ = ClockMs();
    layer_.Invalidate(); // its frames come on every refresh from now on, while the fingers are down
    return true;
}

void WindowOverview::Drag(float spread, float velocity)
{
    if (!grabbed_ || phase_ != Phase::Open)
        return;
    grabP_ = std::clamp(spread, 0.f, 1.f);
    grabV_ = velocity;
    grabAt_ = ClockMs();
}

void WindowOverview::Release(bool open, float velocity)
{
    if (!grabbed_)
        return;
    grabbed_ = false;
    v_ = std::clamp(velocity, -12.f, 12.f); // the spring goes on at the fingers' speed
    if (phase_ != Phase::Open)
        return;
    if (open)
        layer_.Invalidate();
    else
        Back(front_, true);
}

void WindowOverview::Stop()
{
    grabbed_ = false;
    if (phase_ == Phase::Hidden) {
        ReleaseQuietLate();
        return;
    }
    if (!landed_ && phase_ == Phase::Closing)
        Land();
    else if (raising_)
        Raise();
    toTaskView_ = false;
    Finish();
    ReleaseQuietLate();
}

void WindowOverview::Show()
{
    POINT pt{};
    GetCursorPos(&pt);
    const HMONITOR monitor = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(monitor, &mi))
        return;
    // The whole screen, to its last row: a pixel short, that row showed the screen under the layer, a line along
    // its edge. Windows takes it for a full-screen app the while (it holds its notifications back): it is up for
    // moments only, not as Stage Manager's layer is (stage_layout.cpp); WuYou's bars do not count their own.
    screen_ = mi.rcMonitor;
    const HWND fg = GetForegroundWindow();
    front_ = fg ? GetAncestor(fg, GA_ROOTOWNER) : nullptr;
    tiles_.clear();
    // Each screen's own windows (those on another stay as they are there), as Windows' Task View has them.
    for (const SwitchWindow& w : windows_ ? windows_() : std::vector<SwitchWindow>{}) {
        RECT place{};
        if (!w.window || !IsWindow(w.window) || !IsWindowVisible(w.window) || Cloaked(w.window) || !PlaceOf(w.window, place))
            continue;
        if (MonitorFromRect(&place, MONITOR_DEFAULTTONEAREST) != monitor)
            continue;
        Tile t;
        t.window = w.window;
        t.key = w.key;
        t.title = TitleOf(w.window);
        if (t.title.empty())
            t.title = w.name;
        t.iconic = IsIconic(w.window) != FALSE;
        t.flies = !t.iconic;
        t.place = place;
        tiles_.push_back(std::move(t));
    }
    phase_ = Phase::Open;
    p_ = v_ = 0;
    lastMs_ = 0;
    landed_ = revealed_ = readyFrame_ = registered_ = toTaskView_ = pressed_ = ending_ = raising_ = false;
    hover_ = -1;
    selected_ = tiles_.empty() ? -1 : 0;
    chosen_ = nullptr;
    raise_ = true;
    asked_.clear();
    // Unseen until it shows the screen as it is (onPresented); then the windows spread.
    layer_.SetRegionNone();
    {
        ForegroundAttach attach(fg); // the keys come to it: Esc, the arrows, Enter
        layer_.Show(screen_, true, POINT{screen_.left, screen_.top}, false, false);
    }
    constexpr UINT kZOnly = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
    SetWindowPos(layer_.Hwnd(), underBars ? underBars() : HWND_TOPMOST, 0, 0, 0, 0, kZOnly);
    Register(); // first: where each picture lies over its window exactly is where it spreads from
    Spread();
    SetTimer(layer_.Hwnd(), kRefreshTimer, kRefreshMs, nullptr);
    Log(L"overview: %zu window(s), %s", tiles_.size(), desktop_.empty() ? L"no picture of the desktop" : L"over the desktop");
    layer_.Invalidate();
}

// The windows' places, DIP of the layer: where each one is, and where it goes among the others.
void WindowOverview::Spread()
{
    const float s = layer_.Scale();
    auto dip = [&](const RECT& r) {
        return D2D1::RectF(float(r.left - screen_.left) / s, float(r.top - screen_.top) / s, float(r.right - screen_.left) / s,
                           float(r.bottom - screen_.top) / s);
    };
    RECT free = area ? area(MonitorFromRect(&screen_, MONITOR_DEFAULTTONEAREST)) : screen_;
    if (IsRectEmpty(&free))
        free = screen_;
    const D2D1_RECT_F a = dip(free);
    const D2D1_RECT_F room = D2D1::RectF(a.left + kMarginX, a.top + kMarginTop, a.right - kMarginX, a.bottom - kMarginBottom - kTitleH - kTitleGap);
    taskViewButton_ = D2D1::RectF((a.left + a.right) / 2 - 80, a.top + 16, (a.left + a.right) / 2 + 80, a.top + 16 + kButtonH);
    std::vector<D2D1_SIZE_F> sizes;
    std::vector<size_t> shown;
    for (size_t i = 0; i < tiles_.size(); ++i) {
        Tile& t = tiles_[i];
        t.home = dip(t.place);
        if (t.gone)
            continue;
        sizes.push_back(D2D1::SizeF(t.home.right - t.home.left, t.home.bottom - t.home.top));
        shown.push_back(i);
    }
    const std::vector<D2D1_RECT_F> slots = SpreadWindows(sizes, room, kGapX, kGapY, kMaxScale);
    const double now = ClockMs();
    for (size_t k = 0; k < shown.size(); ++k) {
        Tile& t = tiles_[shown[k]];
        const bool first = t.slot.right <= t.slot.left;
        t.slotFrom = first ? slots[k] : Slot(t, now);
        t.slot = slots[k];
        t.slotAt = first ? 0 : now;
    }
}

// Behind every window, the desktop: Explorer's desktop windows (the wallpaper, the icons), bottom first, as they
// lie. Then the windows, bottom first too (DWM draws the pictures in the order they were asked for), so that
// where they lie over one another as they come back, the one in front is in front.
void WindowOverview::Register()
{
    std::vector<HWND> stack;
    EnumWindows(
        [](HWND h, LPARAM l) -> BOOL {
            reinterpret_cast<std::vector<HWND>*>(l)->push_back(h);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&stack));
    for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
        const HWND h = *it;
        wchar_t cls[16] = {};
        if (!GetClassNameW(h, cls, int(std::size(cls))) || (wcscmp(cls, L"Progman") != 0 && wcscmp(cls, L"WorkerW") != 0))
            continue;
        RECT r{}, on{};
        if (!IsWindowVisible(h) || Cloaked(h) || !GetWindowRect(h, &r) || !IntersectRect(&on, &r, &screen_))
            continue;
        Backdrop b;
        if (FAILED(DwmRegisterThumbnail(layer_.Hwnd(), h, &b.thumb)))
            continue;
        b.source = RECT{on.left - r.left, on.top - r.top, on.right - r.left, on.bottom - r.top};
        b.dest = RECT{on.left - screen_.left, on.top - screen_.top, on.right - screen_.left, on.bottom - screen_.top};
        desktop_.push_back(b);
    }
    std::unordered_map<HWND, size_t> depth; // 0: the top
    for (size_t i = 0; i < stack.size(); ++i)
        depth.emplace(stack[i], i);
    std::vector<size_t> order(tiles_.size());
    for (size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::ranges::stable_sort(order, [&](size_t a, size_t b) {
        const auto da = depth.find(tiles_[a].window), db = depth.find(tiles_[b].window);
        return (da == depth.end() ? 0 : da->second) > (db == depth.end() ? 0 : db->second);
    });
    int z = 0;
    for (size_t i : order) {
        Tile& t = tiles_[i];
        t.z = z++;
        t.opaque = (GetWindowLongPtrW(t.window, GWL_EXSTYLE) & WS_EX_LAYERED) == 0;
        SIZE source{};
        HRESULT hr = DwmRegisterThumbnail(layer_.Hwnd(), t.window, &t.thumb);
        if (SUCCEEDED(hr)) {
            hr = DwmQueryThumbnailSourceSize(t.thumb, &source);
            if (!ValidThumbnailSource(hr, source)) {
                DwmUnregisterThumbnail(t.thumb);
                if (SUCCEEDED(hr))
                    hr = E_FAIL;
            }
        }
        if (FAILED(hr)) {
            t.thumb = nullptr;
            t.still = pictures_ ? pictures_(t.window) : nullptr;
            Log(L"overview: no live picture of %p (0x%08X)%s", t.window, unsigned(hr), t.still ? L", the one kept" : L"");
            continue;
        }
        RECT shows{};
        t.source = SourceOf(t.window, source, &shows);
        if (!t.iconic && !IsRectEmpty(&shows))
            t.place = shows; // back there, the picture is the window to the px as the layer goes
    }
    registered_ = true;
}

void WindowOverview::Unregister()
{
    for (Tile& t : tiles_) {
        if (t.thumb)
            DwmUnregisterThumbnail(t.thumb);
        t.thumb = nullptr;
        if (t.still)
            layer_.ForgetImage(StillKey(*t.still));
        if (!t.icon.Empty())
            layer_.ForgetImage(L"overview|" + t.key + L"|" + std::to_wstring(t.iconPx));
        if (!t.bigIcon.Empty())
            layer_.ForgetImage(L"overview|" + t.key + L"|" + std::to_wstring(t.bigIconPx));
    }
    for (const Backdrop& b : desktop_)
        DwmUnregisterThumbnail(b.thumb);
    desktop_.clear();
}

// All go back to their places. `chosen` comes up in front as they land; with `raise` false nothing does (another
// window took the front: the Dock, a notification).
void WindowOverview::Back(HWND chosen, bool raise)
{
    if (phase_ != Phase::Open)
        return;
    grabbed_ = false; // a click as the fingers held it: it goes all the same
    phase_ = Phase::Closing;
    chosen_ = chosen;
    raise_ = raise;
    landed_ = false;
    upAt_ = -1;
    hover_ = -1;
    KillTimer(layer_.Hwnd(), kRefreshTimer);
    SetTimer(layer_.Hwnd(), kFinishTimer, kFinishMs, nullptr);
    int top = 0;
    for (const Tile& t : tiles_)
        top = std::max(top, t.z);
    for (Tile& t : tiles_) {
        if (t.window != chosen || t.gone)
            continue;
        t.flies = true; // minimized too: it grows back to its place
        // In front of the others as they come back: its picture asked for again, over theirs.
        HTHUMBNAIL again = nullptr;
        if (t.thumb && SUCCEEDED(DwmRegisterThumbnail(layer_.Hwnd(), t.window, &again))) {
            PushThumb(again, t, t.shown, t.opacity);
            DwmUnregisterThumbnail(t.thumb);
            t.thumb = again;
            t.z = top + 1;
        }
    }
    layer_.Invalidate();
}

// Nearly back: the chosen window comes up in front under its picture (minimized, at once, its own animation off),
// or the one that was in front takes the keys again.
void WindowOverview::Land()
{
    landed_ = true;
    Raise();
}

void WindowOverview::Raise()
{
    raising_ = false;
    landedAt_ = ClockMs();
    if (!raise_ || !chosen_ || !IsWindow(chosen_))
        return;
    ForegroundAttach attach(GetForegroundWindow());
    AllowSetForegroundWindow(ASFW_ANY);
    if (IsIconic(chosen_) && quiet_) {
        quiet_(chosen_, true);
        quietOn_ = true;
    }
    TaskModel::ActivateWindowDirect(chosen_);
}

void WindowOverview::Finish()
{
    KillTimer(layer_.Hwnd(), kRefreshTimer);
    KillTimer(layer_.Hwnd(), kFinishTimer);
    ending_ = raising_ = false;
    phase_ = Phase::Hidden;
    // The layer first, its pictures after: the other way round, the screen went black for a few frames between
    // (the layer's own black under them) as Windows took a moment to hide it.
    if (layer_.Visible())
        layer_.Hide(false);
    Unregister();
    tiles_.clear();
    if (quietOn_ && chosen_ && quiet_) {
        quietOn_ = false;
        if (IsWindow(chosen_) && IsIconic(chosen_)) {
            // Not up yet: its own animation stays off until it is, or it would zoom out of the bar.
            ReleaseQuietLate();
            quietLate_ = chosen_;
            SetTimer(layer_.Hwnd(), kQuietTimer, kQuietLateMs, nullptr);
        } else {
            quiet_(chosen_, false);
        }
    }
    quietOn_ = false;
    if (toTaskView_) {
        toTaskView_ = false;
        if (taskView)
            taskView();
    }
}

void WindowOverview::ReleaseQuietLate()
{
    KillTimer(layer_.Hwnd(), kQuietTimer);
    if (quietLate_ && quiet_)
        quiet_(quietLate_, false);
    quietLate_ = nullptr;
}

D2D1_RECT_F WindowOverview::Slot(const Tile& t, double now) const
{
    if (t.slotAt <= 0)
        return t.slot;
    return Between(t.slotFrom, t.slot, motion::EaseOut(float((now - t.slotAt) / (kGlideMs * pace_))));
}

void WindowOverview::PushThumb(HTHUMBNAIL thumb, const Tile& t, D2D1_RECT_F r, float opacity) const
{
    const float s = layer_.Scale();
    DWM_THUMBNAIL_PROPERTIES p{};
    p.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
    p.rcDestination = RECT{LONG(std::lround(r.left * s)), LONG(std::lround(r.top * s)), LONG(std::lround(r.right * s)), LONG(std::lround(r.bottom * s))};
    p.rcSource = t.source;
    p.opacity = BYTE(std::lround(255 * std::clamp(opacity, 0.f, 1.f)));
    p.fVisible = p.opacity > 0 && p.rcDestination.right > p.rcDestination.left && p.rcDestination.bottom > p.rcDestination.top;
    p.fSourceClientAreaOnly = FALSE;
    DwmUpdateThumbnailProperties(thumb, &p);
}

void WindowOverview::Paint(Canvas& c)
{
    // Nothing before the pictures are asked for (Show's own first frame, unseen): the first frame seen has them.
    if (phase_ == Phase::Hidden || !registered_)
        return;
    const double now = c.now;
    // The windows stay at their places until the layer is seen (it then looks just as the screen did): they
    // spread from the first frame on the screen, not from one drawn unseen (they had gone part of the way).
    const float dt = revealed_ && lastMs_ > 0 ? float(std::clamp(now - lastMs_, 0.0, FrameStepCap()) / 1000.0) : 0.f;
    lastMs_ = now;
    const float target = phase_ == Phase::Open && revealed_ ? 1.f : 0.f;
    // Held: where the fingers are as this frame is seen.
    const float want = std::clamp(grabP_ + grabV_ * float(std::clamp(now - grabAt_, 0.0, kAheadMs) / 1000.0), 0.f, 1.f);
    if (grabbed_ && !caught_ && revealed_) {
        kCatch.Step(p_, v_, want, dt);
        caught_ = std::fabs(p_ - want) < 0.004f;
    }
    if (grabbed_ && caught_)
        p_ = want, v_ = 0; // where the fingers have it
    else if (!grabbed_)
        motion::Spring{kSpread.response * pace_, kSpread.damping}.Step(p_, v_, target, dt); // overviewSpeed
    // Held, a frame on every refresh: the fingers may move.
    bool moving = grabbed_ || !motion::Spring::AtRest(p_, v_, target);
    // The last px of the way at once: a picture all but at its size is drawn scaled, its text soft, for as long
    // as the spring takes over them, and the window (to the px) came after a blur. Once the one that goes
    // furthest is within kSnapPx of its end, the spring slow by then, all are there.
    if (moving && !grabbed_ && revealed_) {
        float span = 0; // DIP
        for (const Tile& t : tiles_) {
            if (!t.flies)
                continue;
            const D2D1_RECT_F slot = Slot(t, now);
            span = std::max({span, std::fabs(t.home.left - slot.left), std::fabs(t.home.top - slot.top), std::fabs(t.home.right - slot.right),
                             std::fabs(t.home.bottom - slot.bottom)});
        }
        span *= c.scale;
        if (std::fabs(p_ - target) * span < kSnapPx && std::fabs(v_) * span < kSnapPxPerSecond)
            moving = false;
    }
    if (!moving && !grabbed_) {
        p_ = target;
        v_ = 0;
    }
    const float e = std::clamp(p_, 0.f, 1.f), s = c.scale;
    const float w = float(screen_.right - screen_.left) / s, h = float(screen_.bottom - screen_.top) / s;
    c.halo = false;
    // The layer starts as the screen itself: black under the desktop's picture, which thins as the windows spread.
    // With no picture of the desktop, the black itself comes (the windows under it show through for a moment).
    if (desktop_.empty())
        c.Fill(D2D1::RectF(0, 0, w, h), 0, D2D1::ColorF(0, 0, 0, 0.86f * e));
    else
        c.D2D()->Clear(D2D1::ColorF(0, 0, 0, 1)); // the whole layer at once, not blended in

    // Where each one is now, and how much of it shows.
    bool busy = moving;
    for (size_t i = 0; i < tiles_.size(); ++i) {
        Tile& t = tiles_[i];
        const float lift = t.hover.Step(phase_ == Phase::Open && int(i) == selected_ && !t.gone, now);
        t.close.Step(phase_ == Phase::Open && int(i) == hover_ && hoverClose_, now);
        busy = busy || t.hover.moving || t.close.moving || (t.slotAt > 0 && now - t.slotAt < kGlideMs * pace_);
        const D2D1_RECT_F slot = Scaled(Slot(t, now), 1 + kLift * lift);
        float opacity = 1;
        D2D1_RECT_F r;
        if (t.flies) {
            r = Between(t.home, slot, e);
        } else {
            // Minimized: it has no place on the screen to come from. It fades in among the others, and out.
            r = Scaled(slot, 0.9f + 0.1f * e);
            opacity = e;
        }
        if (t.gone) {
            const float f = float(std::clamp((now - t.goneAt) / (kGoneMs * pace_), 0.0, 1.0));
            r = Scaled(r, 1 - 0.1f * f);
            opacity *= 1 - f;
            busy = busy || f < 1;
        }
        t.shown = r;
        t.opacity = opacity;
        const bool travels = moving || t.gone || (t.slotAt > 0 && now - t.slotAt < kGlideMs * pace_);
        if (!travels)
            t.rest = std::min(1.f, t.rest + dt * 1000 / kRingInMs);
        else
            t.rest = phase_ == Phase::Closing && !grabbed_ ? std::max(0.f, t.rest - dt * 1000 / kRingOutMs) : 0.f;
        busy = busy || (t.hover.value > 0.01f && (travels ? t.rest > 0 : t.rest < 1)); // its ring coming or going
    }
    // A window wholly behind another's picture (maximized ones over one another, as they start and as they end)
    // has its own picture put away, its shadow and title not drawn, until it comes out: DWM drew every one of
    // them, the whole screen over, on every frame. The desktop too, behind one over all of it.
    const auto hides = [&](const Tile& o, const Tile* t, const D2D1_RECT_F& r) {
        return &o != t && o.thumb && o.opaque && !o.gone && !o.covered && o.opacity >= 0.999f && (!t || !t->thumb || o.z > t->z) && Covers(o.shown, r);
    };
    std::vector<size_t> front(tiles_.size());
    for (size_t i = 0; i < front.size(); ++i)
        front[i] = i;
    std::ranges::sort(front, [&](size_t a, size_t b) { return tiles_[a].z > tiles_[b].z; });
    for (size_t i : front) {
        Tile& t = tiles_[i];
        t.covered = false;
        t.covered = std::ranges::any_of(tiles_, [&](const Tile& o) { return hides(o, &t, t.shown); });
    }
    for (const Backdrop& b : desktop_) {
        const D2D1_RECT_F dest = D2D1::RectF(float(b.dest.left) / s, float(b.dest.top) / s, float(b.dest.right) / s, float(b.dest.bottom) / s);
        const bool hidden = std::ranges::any_of(tiles_, [&](const Tile& o) { return hides(o, nullptr, dest); });
        DWM_THUMBNAIL_PROPERTIES p{};
        p.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
        p.rcDestination = b.dest;
        p.rcSource = b.source;
        p.fVisible = hidden ? FALSE : TRUE;
        p.opacity = BYTE(std::lround(255 * (1 - kDim * e)));
        p.fSourceClientAreaOnly = FALSE;
        DwmUpdateThumbnailProperties(b.thumb, &p);
    }

    // Under the pictures (DWM draws them over all of this): their shadows, the ring round the chosen one, a
    // picture kept for one DWM has none of, and each one's icon and title under it.
    for (const Tile& t : tiles_)
        if (!t.covered)
            DrawShadow(c, D2D1::RectF(t.shown.left + 6, t.shown.top + 10, t.shown.right - 6, t.shown.bottom + 8), 0.34f * e * t.opacity);
    const D2D1_COLOR_F ring = c.theme.accent;
    for (size_t i = 0; i < tiles_.size(); ++i) {
        Tile& t = tiles_[i];
        const float lift = t.hover.value * t.opacity * e * motion::EaseOut(t.rest);
        if (lift > 0.01f) {
            const D2D1_RECT_F o = D2D1::RectF(t.shown.left - kRing, t.shown.top - kRing, t.shown.right + kRing, t.shown.bottom + kRing);
            c.Fill(o, 10 + kRing, D2D1::ColorF(ring.r, ring.g, ring.b, 0.95f * lift));
        }
        if (t.covered)
            continue;
        if (!t.thumb) {
            if (t.still && t.still->ok) {
                DrawStill(c, *t.still, t.shown, t.opacity);
            } else {
                c.Fill(t.shown, 8, D2D1::ColorF(0.18f, 0.18f, 0.2f, 0.92f * t.opacity));
                DrawIcon(c, t,
                         D2D1::RectF((t.shown.left + t.shown.right) / 2 - 24, (t.shown.top + t.shown.bottom) / 2 - 24, (t.shown.left + t.shown.right) / 2 + 24,
                                     (t.shown.top + t.shown.bottom) / 2 + 24),
                         t.opacity, true);
            }
        }
        // The title row: its app's icon, its title (the ×, to close it, as the pointer is on it).
        // Unseen, all but clear: its icon and text made ready, not on the first frames the windows move.
        const float a = revealed_ ? t.opacity * e * e : 0.002f;
        if (revealed_ && a < 0.01f)
            continue;
        const float maxW = std::max(140.f, t.shown.right - t.shown.left);
        const float closeW = (int(i) == hover_ && phase_ == Phase::Open) ? kCloseD + 8 : 0;
        if (t.titleW < 0)
            t.titleW = c.TextWidth(t.title, 13, DWRITE_FONT_WEIGHT_MEDIUM); // once: a layout made on every frame for each
        const float textW = std::min(t.titleW, maxW - kTitleIcon - 8 - closeW);
        const float rowW = kTitleIcon + 8 + std::max(textW, 0.f) + closeW, cx = (t.shown.left + t.shown.right) / 2;
        const float top = t.shown.bottom + kTitleGap, x0 = cx - rowW / 2;
        DrawIcon(c, t, D2D1::RectF(x0, top + (kTitleH - kTitleIcon) / 2, x0 + kTitleIcon, top + (kTitleH + kTitleIcon) / 2), a);
        if (textW > 0)
            c.Text(t.title, D2D1::RectF(x0 + kTitleIcon + 8, top, x0 + kTitleIcon + 8 + textW, top + kTitleH), 13,
                   D2D1::ColorF(1, 1, 1, a * (0.78f + 0.22f * t.hover.value)), DWRITE_FONT_WEIGHT_MEDIUM);
        t.closeRect = {};
        if (closeW > 0) {
            const float bx = x0 + rowW - kCloseD, by = top + (kTitleH - kCloseD) / 2;
            t.closeRect = D2D1::RectF(bx - 4, by - 4, bx + kCloseD + 4, by + kCloseD + 4);
            const float hot = t.close.value;
            c.Circle(bx + kCloseD / 2, by + kCloseD / 2, kCloseD / 2, D2D1::ColorF(1, 1, 1, a * (0.22f + 0.5f * hot)));
            const float m = 5, k = 1 - hot; // the × darkens on its lit disc
            const D2D1_COLOR_F ink = D2D1::ColorF(k, k, k, a);
            c.Line(bx + m, by + m, bx + kCloseD - m, by + kCloseD - m, ink, 1.6f);
            c.Line(bx + kCloseD - m, by + m, bx + m, by + kCloseD - m, ink, 1.6f);
        }
    }

    // Windows' own Task View (its virtual desktops), above the windows.
    const float tv = taskViewHover_.Step(hoverTaskView_ && phase_ == Phase::Open, now);
    busy = busy || taskViewHover_.moving;
    if (e > 0.01f) {
        const D2D1_RECT_F b = taskViewButton_;
        c.Fill(b, kButtonH / 2, D2D1::ColorF(1, 1, 1, e * (0.14f + 0.12f * tv)));
        c.Text(Tr(L"Virtual desktops"), b, 13, D2D1::ColorF(1, 1, 1, e * 0.92f), DWRITE_FONT_WEIGHT_MEDIUM, 1);
    }
    if (tiles_.empty() && e > 0.01f)
        c.Text(Tr(L"No open windows"), D2D1::RectF(0, h / 2 - 14, w, h / 2 + 14), 17, D2D1::ColorF(1, 1, 1, 0.7f * e), DWRITE_FONT_WEIGHT_MEDIUM, 1);

    // The pictures themselves.
    for (const Tile& t : tiles_)
        if (t.thumb)
            PushThumb(t.thumb, t, t.shown, t.covered ? 0.f : t.opacity);
    readyFrame_ = true;

    if (phase_ == Phase::Closing) {
        busy = true;
        if (!landed_ && e <= kLandAt) {
            landed_ = raising_ = true;
            if (!PostMessageW(layer_.Hwnd(), kRaiseMessage, 0, 0))
                Raise();
        }
        if (landed_ && !raising_ && !moving) {
            // Back, and the chosen one seen in front (one coming up from minimized: seen up, its app may take a
            // moment): a moment for that to be on the screen under the pictures, then the layer goes; at most
            // kUpWaitMs after landing.
            double wait = kSettleMs;
            if (raise_ && chosen_ && IsWindow(chosen_)) {
                if (upAt_ < 0 && (quietOn_ ? !IsIconic(chosen_) && IsWindowVisible(chosen_) : InFront(chosen_)))
                    upAt_ = now;
                wait = upAt_ >= 0 ? std::max(0.0, upAt_ - landedAt_) + (quietOn_ ? kUpSettleMs : kSettleMs) : kUpWaitMs;
            }
            if (now - landedAt_ >= wait) {
                if (!ending_) {
                    ending_ = true;
                    if (!PostMessageW(layer_.Hwnd(), kEndMessage, 0, 0))
                        SetTimer(layer_.Hwnd(), kFinishTimer, USER_TIMER_MINIMUM, nullptr);
                }
                return;
            }
        }
    }
    if (busy || !revealed_)
        c.Continue();
}

// Each size its own (the title row's, the one standing in for a picture): drawn in turn from one, both were
// fetched and made again on every frame.
void WindowOverview::DrawIcon(Canvas& c, Tile& t, D2D1_RECT_F r, float opacity, bool big)
{
    IconImage& icon = big ? t.bigIcon : t.icon;
    int& at = big ? t.bigIconPx : t.iconPx;
    const int px = int(std::lround((r.right - r.left) * c.scale));
    if (px != at && icon_) {
        if (!icon.Empty())
            layer_.ForgetImage(L"overview|" + t.key + L"|" + std::to_wstring(at));
        icon = icon_(t.key, std::max(px, int(std::lround(kTitleIcon * c.scale))));
        at = px;
    }
    if (!icon.Empty())
        c.Image(L"overview|" + t.key + L"|" + std::to_wstring(at), icon, r, opacity);
}

int WindowOverview::TileAt(float x, float y) const
{
    // The one in front where they overlap (lifted): the last drawn.
    for (size_t i = tiles_.size(); i-- > 0;) {
        const Tile& t = tiles_[i];
        if (t.gone)
            continue;
        const D2D1_RECT_F titled = D2D1::RectF(t.shown.left, t.shown.top, t.shown.right, t.shown.bottom + kTitleGap + kTitleH);
        if (Inside(titled, x, y))
            return int(i);
    }
    return -1;
}

void WindowOverview::Select(int index)
{
    if (index == selected_)
        return;
    selected_ = index;
    layer_.Invalidate();
}

void WindowOverview::Choose(int index)
{
    if (index < 0 || size_t(index) >= tiles_.size() || tiles_[size_t(index)].gone)
        return;
    Log(L"overview: to %p", tiles_[size_t(index)].window);
    Back(tiles_[size_t(index)].window, true);
}

// As its close button: the app may ask first (a save dialog), which then shows (the overview goes, it in front).
void WindowOverview::CloseWindow(int index)
{
    if (index < 0 || size_t(index) >= tiles_.size() || tiles_[size_t(index)].gone)
        return;
    const HWND h = tiles_[size_t(index)].window;
    if (TaskModel::CloseWindow(h)) {
        asked_[h] = ClockMs();
        Log(L"overview: asked %p to close", h);
    }
}

// Windows closed meanwhile fade out and the rest glide together; one whose app asked first comes to the front.
void WindowOverview::Refresh()
{
    if (phase_ != Phase::Open)
        return;
    const double now = ClockMs();
    bool changed = false;
    for (Tile& t : tiles_) {
        if (t.gone || (IsWindow(t.window) && IsWindowVisible(t.window)))
            continue;
        t.gone = true;
        t.goneAt = now;
        changed = true;
    }
    // Those faded out go for good (their pictures with them).
    for (auto it = tiles_.begin(); it != tiles_.end();) {
        if (!it->gone || now - it->goneAt < kGoneMs * pace_) {
            ++it;
            continue;
        }
        if (it->thumb)
            DwmUnregisterThumbnail(it->thumb);
        if (it->still)
            layer_.ForgetImage(StillKey(*it->still));
        const int index = int(it - tiles_.begin());
        if (selected_ > index || selected_ >= int(tiles_.size()) - 1)
            --selected_;
        it = tiles_.erase(it);
        hover_ = -1;
    }
    if (changed) {
        Spread();
        layer_.Invalidate();
    }
    for (const auto& [h, at] : asked_)
        if (now - at >= kAskMs && IsWindow(h) && IsWindowVisible(h)) {
            Log(L"overview: %p asks before closing: shown", h);
            asked_.clear();
            Back(h, true);
            return;
        }
}

bool WindowOverview::Message(UINT m, WPARAM w, LPARAM l, LRESULT& result)
{
    (void)result;
    const float s = layer_.Scale(), x = float(GET_X_LPARAM(l)) / s, y = float(GET_Y_LPARAM(l)) / s;
    switch (m) {
    case kEndMessage:
        if (ending_ && phase_ == Phase::Closing) // not a later opening's
            Finish();
        return true;
    case kRaiseMessage:
        if (raising_ && phase_ == Phase::Closing)
            Raise();
        return true;
    case WM_TIMER:
        if (w == kRefreshTimer) {
            Refresh();
            return true;
        }
        if (w == kFinishTimer) {
            // Its frames stopped coming: the windows are where they were all the same.
            if (!landed_)
                Land();
            else if (raising_)
                Raise();
            Finish();
            return true;
        }
        if (w == kQuietTimer) {
            ReleaseQuietLate();
            return true;
        }
        return false;
    case WM_ACTIVATE:
        // Another window took the front (the Dock, a notification, Start): all go back, that one stays in front.
        if (LOWORD(w) == WA_INACTIVE && phase_ == Phase::Open)
            Back(nullptr, false);
        return false;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        if (phase_ != Phase::Open)
            return true;
        const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
        std::vector<D2D1_RECT_F> places;
        for (const Tile& t : tiles_)
            places.push_back(t.gone ? D2D1::RectF(-1e6f, -1e6f, -1e6f, -1e6f) : t.slot);
        const size_t from = selected_ < 0 ? 0 : size_t(selected_);
        switch (w) {
        case VK_ESCAPE: Back(front_, true); return true;
        case VK_RETURN:
        case VK_SPACE:
            if (selected_ >= 0)
                Choose(selected_);
            else
                Back(front_, true);
            return true;
        case VK_LEFT: Select(int(SpreadToward(places, from, -1, 0))); return true;
        case VK_RIGHT: Select(int(SpreadToward(places, from, 1, 0))); return true;
        case VK_UP: Select(int(SpreadToward(places, from, 0, -1))); return true;
        case VK_DOWN: Select(int(SpreadToward(places, from, 0, 1))); return true;
        case VK_TAB:
            if (!tiles_.empty()) {
                const int n = int(tiles_.size());
                int i = selected_;
                for (int k = 0; k < n; ++k) {
                    i = ((shift ? i - 1 : i + 1) % n + n) % n;
                    if (!tiles_[size_t(i)].gone)
                        break;
                }
                Select(i);
            }
            return true;
        case VK_DELETE: CloseWindow(selected_); return true;
        default: return true; // nothing reaches an app from here
        }
    }
    case WM_CHAR:
    case WM_SYSCHAR:
    case WM_KEYUP:
    case WM_SYSKEYUP: return true;
    case WM_MOUSEMOVE: {
        if (phase_ != Phase::Open)
            return true;
        const int at = TileAt(x, y);
        const bool onClose = at >= 0 && Inside(tiles_[size_t(at)].closeRect, x, y);
        const bool onButton = Inside(taskViewButton_, x, y);
        if (at != hover_ || onClose != hoverClose_ || onButton != hoverTaskView_) {
            hover_ = at;
            hoverClose_ = onClose;
            hoverTaskView_ = onButton;
            if (at >= 0)
                selected_ = at;
            layer_.Invalidate();
        }
        return true;
    }
    case WM_LBUTTONDOWN: pressed_ = true; return true;
    case WM_LBUTTONUP: {
        if (!pressed_ || phase_ != Phase::Open)
            return true;
        pressed_ = false;
        const int at = TileAt(x, y);
        if (at >= 0 && Inside(tiles_[size_t(at)].closeRect, x, y)) {
            CloseWindow(at);
        } else if (at >= 0) {
            Choose(at);
        } else if (Inside(taskViewButton_, x, y)) {
            toTaskView_ = true;
            Back(front_, true);
        } else {
            Back(front_, true); // the desktop: all back, nothing changed
        }
        return true;
    }
    case WM_MBUTTONUP:
        if (phase_ == Phase::Open)
            CloseWindow(TileAt(x, y));
        return true;
    default: return false;
    }
}

} // namespace atrium
