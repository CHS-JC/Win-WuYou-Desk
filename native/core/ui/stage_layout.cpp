// Work&Flow strip layout, reveal/glide animation, edge-watching, idle timer throttling, and placeholder pictures.
#include "ui/stage_manager.h"

#include "clock.h"
#include "log.h"
#include "screen_state.h"
#include "shell/displays.h"
#include "shell/patient_call.h"
#include "shell/screen_air.h"
#include "shell/shell_taskbar.h"
#include "shell/stage_order.h"
#include "shell/window_snap.h"

#include <dwmapi.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <ranges>

namespace wuyou {

namespace {

// DIP. Each set of windows stands in a box kBoxW x kBoxH, kEdge from the screen's edge, the boxes one
// above the other in the middle of what the bar leaves of the screen's height. The windows turn
// kTilt degrees about their upright axis, the side towards the screen's middle away from the eye
// (a viewer kDepth in front of the screen); a pointer over them turns them most of the way back.
// The eye is level with a point kKeystone of the way from a box to the strip's middle: the boxes
// above it lean down towards the middle of the screen, those below lean up, the more so the
// further they are.
constexpr float kSlotGap = kStageSlotGap, kVPad = 24, kStripW = kStageStripW;
constexpr float kSlot = kStageBoxH + kSlotGap;
constexpr float kBarRoom = 90; // the bar floats over the bottom of the work area
constexpr int kMaxEntries = 6;
constexpr ULONGLONG kDesktopMs = 250; // the desktop in front this long: it was clicked
// The pointer at the screen's edge for kEdgeMs brings the strip out; away from it for kPeekLeaveMs
// sends it back. Whether a window covers the strip's place is looked at every kCoverMs.
constexpr ULONGLONG kEdgeMs = 25, kPeekLeaveMs = 350, kCoverMs = 150;
constexpr float kNearEdge = 10; // DIP from the edge: resting there counts too
constexpr ULONGLONG kStaleMs = 400; // no button held for so long: nothing is dragged
constexpr double kRevealInMs = 380, kRevealOutMs = 210, kRevealStagger = 32;
constexpr motion::Spring kGlide{0.42f, 0.86f};
constexpr motion::Spring kFadeSpring{0.30f, 1.f};

bool AppsDark()
{
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr,
                 &light, &size);
    return light == 0;
}

float EaseOut3(float t) { return 1 - (1 - t) * (1 - t) * (1 - t); }

} // namespace

// The flight layer over the whole screen, under the bars: kept up between flights (its first frame is slow), and
// letting clicks through while nothing flies. With stageNotFullscreen a pixel short of the screen's
// bottom: a topmost window over the whole monitor reads to Windows as a full-screen app
// (SHQueryUserNotificationState busy), which holds notifications back, and the apps that go quiet
// then (Pulse's Ctrl Ctrl, #285), for as long as the layer is up.
void StageManager::Launch(bool shown)
{
    // A picture flies into the strip: that is out by then, unless it stays hidden.
    if (shown && !shown_ && !autoHide_ && enabled_ && !suspended_ && std::ranges::any_of(flights_, [](const Flight& f) { return f.toStrip && !f.cover; })) {
        coveredAt_ = 0;
        if (!Covered())
            Show();
    }
    const MONITORINFO mi = MonitorInfo();
    RECT layer = mi.rcMonitor;
    if (shown) {
        Pace(true);
        PatientFrames(flight_.Hwnd(), WM_SURFACE_FRAME);
    }
    if (notFullscreen_)
        --layer.bottom;
    KillTimer(flight_.Hwnd(), kFlightTimer);
    if (shown && flight_.Visible() && flightUnseen_ && primedShown_) {
        revealOnPresent_ = true; // another window's cover is on it: seen with the flights' first frame
    } else if (shown) {
        Reveal();
    } else {
        HRGN none = CreateRectRgn(0, 0, 0, 0);
        if (!SetWindowRgn(flight_.Hwnd(), none, FALSE) && none)
            DeleteObject(none);
        flightUnseen_ = true;
        revealOnPresent_ = false;
    }
    if (!flight_.Visible())
        flight_.Show(layer, false, POINT{mi.rcMonitor.left, mi.rcMonitor.top}, false, false);
    else
        flight_.Move(layer, true);
    // Under the bars, as the windows it flies lie under them (the bar's glass shows it), over the strip,
    // whose cards they fly into and out of.
    constexpr UINT kZOnly = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
    SetWindowPos(flight_.Hwnd(), underBars ? underBars() : HWND_TOPMOST, 0, 0, 0, 0, kZOnly);
    if (surface_.Visible() && !sunk_)
        SetWindowPos(surface_.Hwnd(), flight_.Hwnd(), 0, 0, 0, 0, kZOnly);
    if (fan_.Visible()) // what was taken out of it is over it
        SetWindowPos(fan_.Hwnd(), flight_.Hwnd(), 0, 0, 0, 0, kZOnly);
    flight_.Invalidate();
    SyncWatchTimer(GetTickCount64());
}

void StageManager::Warm(int entry)
{
    warm_.clear();
    if (entry < 0 || entry >= int(entries_.size()) || carrying_ || !flights_.empty() || !slides_.empty() || (flight_.Visible() && !flightUnseen_))
        return;
    warm_ = entries_[size_t(entry)].windows;
    if (warm_.empty())
        return;
    if (flight_.Visible())
        flight_.Invalidate();
    else
        Launch(false);
}

// How it was, in the size it has at its place; anew with every frame of its way where the graphics card draws, what is in it
// growing with it.
void StageManager::MakeLarge(Canvas& c, Flight& f)
{
    if (!f.other || !f.large)
        return;
    const float wide = f.at.rect.right - f.at.rect.left;
    const float of = c.Hardware() && f.scale > 0 && wide > 0 ?
                         f.scale * float(f.had.cx) / PopupScale(MonitorInfo().rcWork) / wide * float(f.large->width) / float(f.other->width) :
                         1.f;
    c.MakeGrown(f.largeKey, f.key + L"|L", f.other->image, PictureTone(*f.picture), D2D1::SizeU(UINT32(f.large->image.width), UINT32(f.large->image.height)),
                float(kPicturePad), f.large->corner, of, f.madeOf);
}

void StageManager::Reveal()
{
    SetWindowRgn(flight_.Hwnd(), nullptr, FALSE);
    flightUnseen_ = revealOnPresent_ = false;
    primedShown_ = nullptr;
}

MONITORINFO StageManager::MonitorInfo() const
{
    MONITORINFO mi{sizeof(mi)};
    if (monitor_ && GetMonitorInfoW(monitor_, &mi))
        return mi;
    if (const HMONITOR primary = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY); primary && GetMonitorInfoW(primary, &mi))
        return mi;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &mi.rcWork, 0);
    mi.rcMonitor = mi.rcWork;
    return mi;
}

// What the others leave of the screen: the strip's own place at its edge (UpdateReserve) counts as free.
RECT StageManager::WorkArea() const
{
    const RECT work = screen_air::Ahead(monitor_, MonitorInfo().rcWork, GetTickCount64());
    return reserved_ && reservedMonitor_ == monitor_ ? StageAreaWithStrip(work, reservedRect_, reservedRight_) : work;
}

RECT StageManager::ZoomArea() const { return screen_air::Ahead(monitor_, MonitorInfo().rcWork, GetTickCount64()); }

RECT StageManager::StripRoom() const
{
    const MONITORINFO mi = MonitorInfo();
    return screen_air::Without(monitor_, WorkArea(), mi.rcMonitor);
}

// Always shown, the strip keeps its edge of the screen, as the bar keeps its own: maximized windows end
// beside it instead of covering it (Windows' own work area, given back when it goes or WuYou ends).
void StageManager::UpdateReserve()
{
    if (reserving_)
        return; // the calls below let messages in, and those may come back here
    APPBARDATA abd{sizeof(abd)};
    abd.hWnd = surface_.Hwnd();
    const bool want = Active() && reserve_ && !autoHide_ && monitor_ && !IsRectEmpty(&rect_);
    if (!want) {
        if (!reserved_)
            return;
        reserving_ = true;
        AppBarMessage(ABM_REMOVE, abd);
        reserving_ = false;
        reserved_ = false;
        reservedRect_ = reservedWant_ = RECT{};
        reservedMonitor_ = nullptr;
        coveredAt_ = 0;
        Log(L"stage: its edge of the screen given back");
        return;
    }
    const MONITORINFO mi = MonitorInfo();
    const RECT wa = StripRoom(), band = Band();
    const LONG width = onRight_ ? wa.right - band.left : band.right - wa.left;
    if (width <= 0 || width * 2 > mi.rcMonitor.right - mi.rcMonitor.left)
        return; // no room for it on a screen this narrow
    RECT place = mi.rcMonitor;
    (onRight_ ? place.left : place.right) = onRight_ ? place.right - width : place.left + width;
    if (reserved_ && reservedMonitor_ == monitor_ && reservedRight_ == onRight_ && EqualRect(&reservedWant_, &place))
        return;
    reserving_ = true;
    const bool fresh = !reserved_;
    if (fresh) {
        abd.uCallbackMessage = ReserveNotice();
        reserved_ = AppBarMessage(ABM_NEW, abd) != 0;
    }
    UINT_PTR out = 0;
    abd.uEdge = onRight_ ? ABE_RIGHT : ABE_LEFT;
    abd.rc = place;
    if (reserved_ && TryAppBarMessage(ABM_QUERYPOS, abd, out)) { // inside the bars already at that edge
        (onRight_ ? abd.rc.left : abd.rc.right) = onRight_ ? abd.rc.right - width : abd.rc.left + width;
        // Asked again and still its place: not set again, the other bars would only ask in turn.
        const bool same = reservedMonitor_ == monitor_ && reservedRight_ == onRight_ && EqualRect(&abd.rc, &reservedRect_);
        if (same || TryAppBarMessage(ABM_SETPOS, abd, out)) {
            reservedRect_ = abd.rc;
            reservedWant_ = place;
            reservedMonitor_ = monitor_;
            reservedRight_ = onRight_;
            coveredAt_ = 0;
            if (!same)
                Log(L"stage: keeps %ld px at the %s of the screen", width, onRight_ ? L"right" : L"left");
        }
    }
    reserving_ = false;
    if (fresh && !reserved_)
        Log(L"stage: its edge of the screen could not be kept, maximized windows go over the strip");
}

UINT StageManager::ReserveNotice()
{
    static const UINT kNotice = RegisterWindowMessageW(L"WuYou.Stage.AppBar");
    return kNotice;
}

void StageManager::SetReserve(bool on)
{
    if (on == reserve_)
        return;
    reserve_ = on;
    Rebuild();
}

// Explorer started anew: it knows no app bar of before.
void StageManager::OnTaskbarCreated()
{
    if (!reserved_)
        return;
    APPBARDATA abd{sizeof(abd)};
    abd.hWnd = surface_.Hwnd();
    reserving_ = true;
    AppBarMessage(ABM_REMOVE, abd); // the shell host's own TaskbarCreated: Explorer still has it
    reserving_ = false;
    reserved_ = false;
    reservedRect_ = reservedWant_ = RECT{};
    Rebuild();
}

int StageManager::Capacity() const
{
    const RECT wa = StripRoom();
    float avail = float(wa.bottom - wa.top) / PopupScale(wa) - 2 * kVPad - (Vertical(barEdge_) ? 0 : kBarRoom);
    return std::clamp(int((avail + kSlotGap) / kSlot), 1, kMaxEntries);
}

std::vector<StageManager::Entry> StageManager::BuildStripEntries() const
{
    std::vector<Entry> next;
    if (!Active())
        return next;
    // Copied first: the virtual desktop check is a cross-process COM call, and the messages it lets in
    // may change parked_ and recent_.
    struct ParkedWindow {
        HWND h;
        std::wstring key;
        uint64_t seq;
    };
    std::vector<ParkedWindow> parked;
    for (const auto& [h, p] : parked_)
        if (IsWindow(h))
            parked.push_back({h, p.key, p.seq});
    std::erase_if(parked, [&](const ParkedWindow& w) {
        BOOL here = TRUE; // windows put away on another virtual desktop wait there
        return desktops_ && SUCCEEDED(desktops_->IsWindowOnCurrentVirtualDesktop(w.h, &here)) && !here;
    });
    const std::vector<Set> cards = StageFoldApps(recent_); // each app once
    for (const Set& set : cards) {
        std::vector<std::pair<uint64_t, const ParkedWindow*>> mine;
        for (const ParkedWindow& w : parked)
            if (HasKey(set, w.key))
                mine.emplace_back(w.seq, &w);
        if (mine.empty())
            continue;
        std::ranges::sort(std::ranges::reverse_view(mine)); // most recent first
        Entry e;
        e.keys = set;
        std::ranges::stable_sort(e.keys, [&](const std::wstring& a, const std::wstring& b) {
            auto newest = [&](const std::wstring& k) {
                uint64_t n = 0;
                for (const auto& [seq, w] : mine)
                    if (w->key == k)
                        n = std::max(n, seq);
                return n;
            };
            return newest(a) > newest(b);
        });
        for (size_t i = 0; i < mine.size() && i < kStack; ++i)
            e.windows.push_back(mine[i].second->h);
        next.push_back(std::move(e));
    }
    return next;
}

void StageManager::Rebuild(bool keepAnchor)
{
    if (fan_.Visible() && !fan_.Whole())
        fan_.Close(); // one of its windows is gone
    std::vector<Entry> next = BuildStripEntries();
    scrollCount_ = next.size();
    const size_t cap = size_t(Capacity());
    scroll_.Fit(scrollCount_, cap);
    if (keepAnchor && !entries_.empty()) {
        auto anchor = std::ranges::find_if(next, [&](const Entry& e) { return e.keys == entries_.front().keys; });
        if (anchor != next.end())
            scroll_.Anchor(size_t(anchor - next.begin()), scrollCount_, cap);
    }
    if (!next.empty())
        std::ranges::rotate(next, next.begin() + scroll_.Offset());
    if (next.size() > cap)
        next.resize(cap);
    // An index can now name another group. Check identity before the old keys are moved/cleared.
    auto sameSlot = [&](int index) {
        return index >= 0 && size_t(index) < next.size() && size_t(index) < entries_.size() && next[size_t(index)].keys == entries_[size_t(index)].keys;
    };
    if (!sameSlot(pressed_))
        pressed_ = -1;
    if (!sameSlot(closeHot_))
        closeHot_ = -1;
    if (!sameSlot(closePressed_))
        closePressed_ = -1;
    const bool visible = shown_ && surface_.Visible();
    // A set keeps its card (where it is, how far it is hovered), also as a window joins or leaves it.
    std::vector<bool> kept(next.size(), false);
    const auto keep = [&](size_t i, Entry& old) {
        Entry& e = next[i];
        e.hover = old.hover;
        e.drop = old.drop;
        e.press = old.press;
        e.icons = old.icons;
        e.y = old.y;
        e.vy = old.vy;
        e.appear = old.appear;
        e.va = old.va;
        e.closeAt = old.closeAt;
        e.pluck = old.pluck;
        old.keys.clear(); // taken
        kept[i] = true;
    };
    for (size_t i = 0; i < next.size(); ++i)
        if (auto old = std::ranges::find_if(entries_, [&](const Entry& o) { return o.keys == next[i].keys; }); old != entries_.end())
            keep(i, *old);
    for (size_t i = 0; i < next.size(); ++i) {
        if (kept[i])
            continue;
        std::vector<Set> before; // empty: taken
        for (const Entry& o : entries_)
            before.push_back(o.keys);
        if (const int old = StageSameCard(before, next[i].keys); old >= 0) {
            keep(i, entries_[size_t(old)]);
            continue;
        }
        next[i].appear = visible ? 0.f : 1.f; // a new card fades in; a strip coming out slides as a whole
        next[i].icons.value = 1;
    }
    // Cards that went fade out where they were.
    for (Entry& old : entries_) {
        if (old.keys.empty() || !visible || old.appear < 0.02f)
            continue;
        old.targetAppear = 0;
        old.hover = motion::Follow{};
        old.drop = motion::Follow{};
        old.press = motion::Follow{};
        leaving_.push_back(std::move(old));
    }
    if (!visible)
        leaving_.clear();
    const bool changed = next.size() != entries_.size() ||
                         !std::equal(next.begin(), next.end(), entries_.begin(), [](const Entry& a, const Entry& b) { return a.keys == b.keys; }) ||
                         !leaving_.empty();
    entries_ = std::move(next);
    if (hover_ >= int(entries_.size()))
        hover_ = -1;
    if (pressed_ >= int(entries_.size()))
        pressed_ = -1;
    Layout();
    PruneSurfaceCaches();
    if (entries_.empty() && leaving_.empty()) {
        Hide();
        SyncWatchTimer(GetTickCount64());
        return;
    }
    if (surface_.Visible()) {
        surface_.Move(rect_, sunk_);
        surface_.Invalidate();
    }
    if (changed)
        Watch();
    else
        SyncWatchTimer(GetTickCount64());
}

// The strip's window has room for Capacity() boxes, in the middle of what the bar leaves of the
// screen's height, from the screen's edge; the boxes stand in the middle of it, and glide when
// that changes.
void StageManager::Layout()
{
    const RECT wa = StripRoom();
    const float s = PopupScale(wa);
    const int cap = Capacity();
    size_ = D2D1::SizeF(kStripW, float(cap) * kSlot - kSlotGap + 2 * kVPad);
    const size_t n = entries_.size();
    const float used = n ? float(n) * kSlot - kSlotGap : 0;
    const float top = (size_.height - used) / 2;
    const bool snap = !surface_.Visible();
    for (size_t i = 0; i < n; ++i) {
        Entry& e = entries_[i];
        e.targetY = top + float(i) * kSlot;
        if (snap || e.appear == 0) {
            e.y = e.targetY; // a new card fades in at its place
            e.vy = 0;
        }
    }
    const LONG w = LONG(std::lround(size_.width * s)), h = LONG(std::lround(size_.height * s));
    const LONG room = LONG(std::lround(kBarRoom * s));
    const LONG x0 = wa.left + (!onRight_ && barEdge_ == BarEdge::Left ? room : 0);
    const LONG x1 = wa.right - (onRight_ && barEdge_ == BarEdge::Right ? room : 0);
    const LONG y0 = wa.top + (barEdge_ == BarEdge::Top ? room : 0);
    const LONG y1 = wa.bottom - (barEdge_ == BarEdge::Bottom ? room : 0);
    LONG x = onRight_ ? x1 - w : x0;
    LONG y = y0 + std::max<LONG>(0, (y1 - y0 - h) / 2);
    rect_ = RECT{x, y, x + w, y + h};
    PostMessageW(surface_.Hwnd(), kReserveMessage, 0, 0); // not here: UpdateReserve lets messages in
}

float StageManager::Reveal(int index, double nowMs) const
{
    // Out: one card after the other, from the top. In: all together.
    const double delay = shown_ && revealFrom_ < 0.01f ? kRevealStagger * index : 0;
    const float t = float(std::clamp((nowMs - revealStart_ - delay) / (shown_ ? kRevealInMs : kRevealOutMs), 0.0, 1.0));
    const float target = shown_ ? 1.f : 0.f;
    return revealFrom_ + (target - revealFrom_) * (shown_ ? EaseOut3(t) : t * t);
}

bool StageManager::Animate(double nowMs)
{
    if (!entries_.empty() || !leaving_.empty())
        RecordActiveIconKeys();
    const bool hadLeaving = !leaving_.empty();
    const float dt = lastStep_ > 0 ? float(std::clamp((nowMs - lastStep_) / 1000.0, 0.0, 0.05)) : 0.f;
    lastStep_ = nowMs;
    bool moving = false;
    auto step = [&](Entry& e) {
        kGlide.Step(e.y, e.vy, e.targetY, dt);
        kFadeSpring.Step(e.appear, e.va, e.targetAppear, dt);
        if (motion::Spring::AtRest(e.y, e.vy, e.targetY, 0.2f))
            e.y = e.targetY, e.vy = 0;
        else
            moving = true;
        if (motion::Spring::AtRest(e.appear, e.va, e.targetAppear, 0.004f))
            e.appear = e.targetAppear, e.va = 0;
        else
            moving = true;
        e.appear = std::clamp(e.appear, 0.f, 1.f);
    };
    for (Entry& e : entries_)
        step(e);
    for (Entry& e : leaving_)
        step(e);
    std::erase_if(leaving_, [](const Entry& e) { return e.appear <= 0.01f; });
    if (hadLeaving && leaving_.empty())
        PruneSurfaceCaches();
    const double span = shown_ ? kRevealInMs + kRevealStagger * double(entries_.size()) : kRevealOutMs;
    if (nowMs - revealStart_ < span)
        moving = true;
    if (!moving) {
        lastStep_ = 0;
        SyncWatchTimer(GetTickCount64());
    }
    return moving;
}

// The boxes' span, with room for their shadows and a hovered box's growth: the rest of the column
// lets clicks through. While cards move the region only grows (where they go is in it already); it
// is fitted again when they rest.
void StageManager::UpdateRegion(bool moving)
{
    float top = size_.height, bottom = 0;
    for (const auto* list : {&entries_, &leaving_})
        for (const Entry& e : *list) {
            top = std::min({top, e.y, e.targetY});
            bottom = std::max({bottom, e.y + kBoxH, e.targetY + kBoxH});
        }
    RECT wr{};
    if (!GetWindowRect(surface_.Hwnd(), &wr))
        return;
    const float s = surface_.Scale();
    const LONG inset = rect_.top - wr.top;
    RECT r{0, std::max<LONG>(0, inset + LONG(std::floor((top - 24) * s))), wr.right - wr.left,
           std::min<LONG>(wr.bottom - wr.top, inset + LONG(std::ceil((bottom + 34) * s)))};
    if (bottom <= top)
        r = RECT{0, 0, 0, 0};
    if (moving && !IsRectEmpty(&region_))
        UnionRect(&r, &r, &region_);
    if (EqualRect(&r, &region_))
        return;
    region_ = r;
    HRGN rgn = CreateRectRgn(r.left, r.top, r.right, r.bottom);
    if (!SetWindowRgn(surface_.Hwnd(), rgn, FALSE))
        DeleteObject(rgn);
}

RECT StageManager::Zone() const
{
    const MONITORINFO mi = MonitorInfo();
    return onRight_ ? RECT{rect_.left, rect_.top, mi.rcMonitor.right, rect_.bottom} : RECT{mi.rcMonitor.left, rect_.top, rect_.right, rect_.bottom};
}

RECT StageManager::Band() const
{
    RECT band = Zone();
    const LONG free = LONG(std::lround((kStageStripW - kStageEdge - kStageBoxW - kBandGap) * PopupScale(WorkArea())));
    (onRight_ ? band.left : band.right) += onRight_ ? free : -free;
    return band;
}

bool StageManager::Covered()
{
    const ULONGLONG now = GetTickCount64();
    if (coveredAt_ && now - coveredAt_ < kCoverMs)
        return covered_;
    coveredAt_ = now;
    // An app filling the whole screen (a game, a video): out of its way.
    covered_ = FullScreenInFront(monitor_);
    if (covered_)
        return covered_;
    const RECT zone = Band();
    const LONG most = LONG(std::lround(kOverStrip * PopupScale(WorkArea())));
    std::vector<HWND> windows = excludedWindows_; // an excluded app's window over the strip counts too
    for (const TaskItem& t : items_)
        windows.insert(windows.end(), t.windows.begin(), t.windows.end());
    for (HWND h : windows) {
        if (h == dragWindow_ || parked_.contains(h) || !IsWindowVisible(h) || IsIconic(h) || !OnMonitor(h, monitor_))
            continue;
        RECT r{}, hit{};
        if (Moving(h)) // maybe beside the screens meanwhile: where it goes counts
            r = PlaceOf(h);
        else if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))) && !GetWindowRect(h, &r))
            continue;
        BOOL cloaked = FALSE;
        if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
            continue; // on another virtual desktop
        // A few px over it are none: an app that draws its own frame is a border off until its place is put right.
        if (IntersectRect(&hit, &r, &zone) && hit.right - hit.left > most)
            return covered_ = true;
    }
    return covered_;
}

bool StageManager::NeedsAdopt(ULONGLONG now) const
{
    if (!minimizeToStrip_)
        return false;
    if (std::ranges::any_of(up_, [this, now](const auto& u) {
            return !parked_.contains(u.first) && IsIconic(u.first) && OnMonitor(u.first, monitor_) && !IsRestoring(u.first, now);
        }))
        return true;
    for (const TaskItem& t : items_) {
        if (!HasKey(stage_, t.key))
            continue;
        for (HWND h : t.windows) {
            if (parked_.contains(h) || !IsWindowVisible(h))
                continue;
            if (IsIconic(h)) {
                if (OnMonitor(h, monitor_) && !IsRestoring(h, now))
                    return true;
            } else if (!up_.contains(h) && OnMonitor(h, monitor_)) {
                return true;
            }
        }
    }
    return false;
}

bool StageManager::WatchActive(ULONGLONG now) const
{
    if (dragWindow_ != nullptr || carrying_ || !flights_.empty() || !slides_.empty() || !leaving_.empty() || lastStep_ != 0)
        return true;
    if (fan_.Visible() || peek_.out || peek_.edgeSince != 0 || inside_ || pressed_ >= 0 || closePressed_ >= 0)
        return true;
    if ((desktopStow_.desktopSince != 0 && !desktopStow_.onDesktop) || desktopStow_.buttonDown)
        return true;
    if (!pending_.empty() || !restoring_.empty() || TilesOpen() || NeedsAdopt(now))
        return true;
    if (now < downSoon_ || heldMinimize_.window || !looks_.empty())
        return true;
    if (outCue_.moving || std::ranges::any_of(entries_, [](const Entry& e) { return e.hover.moving || e.dim.moving || e.drop.moving || e.press.moving; }))
        return true;
    return std::ranges::any_of(parked_, [](const auto& kv) { return !kv.second.down; });
}

void StageManager::SyncWatchTimer(ULONGLONG now)
{
    if (!Active())
        return;
    if (entries_.empty() && !minimizeToStrip_ && leaving_.empty() && flights_.empty() && dragWindow_ == nullptr && tiles_.empty() && unseen_.empty()) {
        if (watchMs_ != 0) {
            KillTimer(surface_.Hwnd(), kWatchTimer);
            watchMs_ = 0;
        }
        return;
    }
    LASTINPUTINFO input{sizeof(input), 0};
    const bool hand = !entries_.empty() && !shown_ && GetLastInputInfo(&input) && StageHandOn(input.dwTime, GetTickCount());
    const UINT want = WatchActive(now) ? kWatchActiveMs : hand ? kWatchHandMs : kWatchIdleMs;
    if (want == watchMs_)
        return;
    watchMs_ = want;
    SetTimer(surface_.Hwnd(), kWatchTimer, want, nullptr);
}

StageEdgeResult StageManager::EdgeAt(POINT p, bool dragging) const
{
    const MONITORINFO mi = MonitorInfo();
    // Below the work area it counts as well, down to the corner, unless a bar is under the pointer there.
    RECT work = screen_air::Without(monitor_, screen_air::Ahead(monitor_, mi.rcWork, GetTickCount64()), mi.rcMonitor);
    if (HWND at = p.y >= work.bottom && !dragging ? WindowFromPoint(p) : nullptr; at) {
        DWORD pid = 0;
        GetWindowThreadProcessId(at, &pid);
        if (pid != GetCurrentProcessId())
            work.bottom = mi.rcMonitor.bottom;
    }
    const bool adjacentAtPointerY = MonitorFromPoint(POINT{onRight_ ? mi.rcMonitor.right : mi.rcMonitor.left - 1, p.y}, MONITOR_DEFAULTTONULL) != nullptr;
    return EvaluateStageEdge(mi.rcMonitor, work, p, onRight_, adjacentAtPointerY, PopupScale(mi.rcWork), dragging, dragWindow_ != nullptr, kEdgeMs, 100, 14,
                             kNearEdge);
}

void StageManager::YieldStrip(HWND window)
{
    if (!surface_.Visible() || GetTickCount64() >= yields_ || carrying_ || dragWindow_ || pressed_ >= 0 || !IsWindow(window))
        return;
    RECT hit{};
    if (const RECT band = Band(), at = PlaceOf(window); !IntersectRect(&hit, &at, &band) || hit.right - hit.left <= LONG(kOverStrip * PopupScale(WorkArea())))
        return;
    for (HWND above = sunk_ ? surface_.Hwnd() : nullptr; above; above = GetWindow(above, GW_HWNDPREV))
        if (above == window)
            return; // under it as well as under the first of them
    sunk_ = SetWindowPos(surface_.Hwnd(), window, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER) != FALSE;
}

void StageManager::YieldStripToStage()
{
    if (GetTickCount64() >= yields_ || !surface_.Visible())
        return;
    for (const auto& [h, was] : up_)
        if (InStage(h) && !parked_.contains(h) && IsWindow(h) && IsWindowVisible(h) && !IsIconic(h) && !Flying(h) && !glide_.Veiled(h) && !glide_.Away(h))
            YieldStrip(h);
}

void StageManager::StripOnTop()
{
    yields_ = 0;
    if (std::exchange(sunk_, false) && surface_.Visible())
        SetWindowPos(surface_.Hwnd(), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

void StageManager::UpdateAutoHidePeek(POINT p, bool dragging, ULONGLONG now)
{
    if (!autoHide_ && !Covered()) {
        peek_ = {};
        Show();
        return;
    }
    const RECT zone = Zone();
    StagePeekLook look;
    look.edge = EdgeAt(p, dragging);
    look.inZone = PtInRect(&zone, p) != FALSE;
    look.held = fan_.Visible() || pressed_ >= 0 || closePressed_ >= 0 || std::ranges::any_of(flights_, [](const Flight& f) { return f.toStrip; });
    look.blocked = !peek_.out && look.edge.atEdge && FullScreenInFront(monitor_);
    look.pointer = p;
    const bool was = peek_.out;
    const bool out = StepStagePeek(peek_, look, GetSystemMetrics(SM_CXDRAG), now, kPeekLeaveMs);
    if (out && (!was || (sunk_ && !peek_.spent)))
        StripOnTop(); // called again
    if (out)
        Show();
    else
        Hide();
}

void StageManager::LetGoStale(POINT p, bool dragging, ULONGLONG now)
{
    if (dragging)
        buttonAt_ = now;
    const HWND holds = GetCapture();
    const bool captured = holds == surface_.Hwnd() || (fan_.Carrying() && holds == fan_.Hwnd()), let = !dragging && now - buttonAt_ >= kStaleMs;
    if (carrying_ && (!captured || let))
        DropCarry(p, true);
    if (let && captured)
        ReleaseCapture();
    if (let && (pressed_ >= 0 || closePressed_ >= 0))
        pressed_ = closePressed_ = -1, surface_.Invalidate();
    if (dragWindow_ && let && now - buttonAt_ >= 5 * kStaleMs)
        CancelDrag(); // its app never said that the drag was over
    if (inside_ && !captured) {
        if (HWND at = WindowFromPoint(p); at != surface_.Hwnd()) {
            inside_ = tracking_ = false;
            hover_ = closeHot_ = -1;
            iconHot_.clear();
            surface_.Invalidate();
        }
    }
}

// Every kWatchActiveMs while active or kWatchIdleMs while idle. Always shown, the strip is out unless a
// window covers its place; then, as auto-hidden, it comes out over the windows while the pointer rests
// on that edge of the screen, and goes once the pointer has left it.
void StageManager::Watch()
{
    const ULONGLONG now = GetTickCount64();
    watchedAt_ = now;
    // A picture that never showed (the flight layer not painting): its window goes down all the same.
    for (Flight& f : flights_)
        if (auto p = parked_.find(f.window); f.down && (f.cover ? now - f.since > kDownLateMs : p == parked_.end() || now - p->second.since > kDownLateMs))
            GoDown(f);
    for (Slide& s : slides_)
        if (s.release && now - s.since > kDownLateMs)
            LetChange(s);
    // No one sees the screen: nothing to follow or picture until input comes (screen_state.h).
    if (ScreenAsleep()) {
        if (Active() && watchMs_ != kWatchIdleMs)
            watchMs_ = kWatchIdleMs, SetTimer(surface_.Hwnd(), kWatchTimer, kWatchIdleMs, nullptr);
        return;
    }
    POINT p{};
    GetCursorPos(&p);
    const bool anyButtonDown = ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000) != 0;
    const bool dragging = (GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0;
    LetGoStale(p, dragging, now);
    // A click on the desktop clears the stage, while pressing to drag a desktop file must not.
    if (Active()) {
        HWND fg = GetForegroundWindow();
        wchar_t cls[16] = {};
        const bool rawDesktop = fg && GetClassNameW(fg, cls, 16) && (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW"));
        // The window in front was closed or put away and Windows gave the desktop the front: the others stay, and the
        // topmost of them is in front now. (A click on the desktop leaves the window it takes the front from up.)
        if (!rawDesktop) {
            if (HWND root = fg ? GetAncestor(fg, GA_ROOTOWNER) : nullptr)
                lastFront_ = InStage(root) ? root : nullptr;
        } else if (HWND was = std::exchange(lastFront_, nullptr); was && (!IsWindow(was) || !IsWindowVisible(was) || IsIconic(was))) {
            HoldStageDesktopStow(desktopStow_);
            if (HWND next = pending_.empty() ? FrontOf(stage_, was) : nullptr) {
                Log(L"stage: %p in front, the one before it is gone", next);
                EnqueueAction({Action::Kind::Activate, next});
            }
        }
        if (!rawDesktop)
            desktopFgMonitor_ = nullptr;
        else if (!desktopFgMonitor_ || (anyButtonDown && !desktopStow_.buttonDown))
            desktopFgMonitor_ = MonitorFromPoint(p, MONITOR_DEFAULTTONULL);
        const bool atDesktop = rawDesktop && IsDesktopStowOnMonitor(monitor_, desktopFgMonitor_);
        const auto onDesktop = [p, this] {
            wchar_t under[16] = {};
            HWND at = WindowFromPoint(p);
            at = at ? GetAncestor(at, GA_ROOT) : nullptr;
            if (!at || !GetClassNameW(at, under, 16) || (wcscmp(under, L"Progman") && wcscmp(under, L"WorkerW")))
                return false;
            RECT band{};
            if (!autoHide_) {
                const RECT screen = MonitorInfo().rcMonitor;
                band = Band();
                band.top = screen.top, band.bottom = screen.bottom;
            }
            std::vector<RECT> windows;
            for (const auto& [h, frame] : up_)
                if (!parked_.contains(h) && InStage(h) && IsWindowVisible(h) && !IsIconic(h))
                    windows.push_back(PlaceOf(h));
            return StageOpenDesktop(p, band, windows, 2 * Gap());
        };
        // A press counts as one on the desktop only there: one on a card, the desktop still in front, picks its set.
        if (anyButtonDown && !pressSeen_)
            pressOnDesktop_ = onDesktop();
        pressSeen_ = anyButtonDown;
        // What comes back, comes up over the desktop: seen to at every look while something is on its way.
        if (now - sunkAt_ >= kWatchIdleMs || WatchActive(now))
            stage_order::SinkDesktop(), sunkAt_ = now;
        if (now - snapAt_ >= kWatchIdleMs)
            window_snap::Look(), snapAt_ = now;
        if (!unseen_.empty())
            TendClosed();
        // A window minimized on the stage goes to the strip even when nothing else told of it.
        if (NeedsAdopt(now) && AdoptMinimized())
            Rebuild();
        // A card held or carried: the stage stays for it to be let go on, whatever is in front. No window in front at all is
        // one of the moments between two.
        if (pressed_ >= 0 || carrying_)
            HoldStageDesktopStow(desktopStow_);
        else if (fg && StepStageDesktopStow(desktopStow_, atDesktop, anyButtonDown && pressOnDesktop_, p, GetSystemMetrics(SM_CXDRAG),
                                            GetSystemMetrics(SM_CYDRAG), now, kDesktopMs, Settling(), atDesktop && onDesktop())) {
            if (AdoptMinimized())
                Rebuild();
            if (!stage_.empty()) {
                pending_.clear();
                Stage(Set{}, false, nullptr, false);
                Rebuild();
            }
        }
        TendSlides(now);
        if (const RECT work = MonitorInfo().rcWork; !EqualRect(&work, &worked_)) {
            worked_ = work;
            workedAt_ = now;
        }
        FitAgain(now);
        Refit(false);
        KeepPicture();
        PictureStage();
        LookAgain(now);
        TendZoomed(now);
        TendAlone();
        StepLink(p);
        TendStrays();
        TendTiles();
        PartWindows();
    }
    if (!Active() || entries_.empty()) {
        peek_ = {};
        StepDrag(POINT{});
        if (leaving_.empty())
            Hide();
        SyncWatchTimer(now);
        return;
    }
    if (!carrying_) // a card carried: the strip stays out for it to fall back into
        UpdateAutoHidePeek(p, dragging, now);
    if (!shown_)
        YieldStripToStage();
    StepDrag(p);
    SyncWatchTimer(now);
}

void StageManager::Show()
{
    if (shown_) {
        if (surface_.Visible()) {
            surface_.Move(rect_, sunk_);
            return;
        }
        shown_ = false; // its window went all the same: out again
    }
    const double now = ClockMs();
    const bool visible = surface_.Visible();
    revealFrom_ = visible ? Reveal(0, now) : 0.f; // turning back on its way in
    revealStart_ = now;
    shown_ = true;
    closeHot_ = closePressed_ = -1;
    if (!visible) {
        sunk_ = false; // it comes on top of all
        hover_ = pressed_ = dragHover_ = -1;
        leaving_.clear();
        for (Entry& e : entries_) {
            e.y = e.targetY, e.vy = 0;
            e.appear = e.targetAppear = 1, e.va = 0;
            e.hover = e.drop = e.press = motion::Follow{};
            e.icons.value = 1;
        }
        region_ = RECT{};
        const MONITORINFO mi = MonitorInfo();
        POINT anchor{onRight_ ? mi.rcMonitor.right : mi.rcMonitor.left, (rect_.top + rect_.bottom) / 2};
        surface_.Show(rect_, false, anchor, false); // the cards slide out themselves
    } else {
        surface_.Move(rect_, sunk_);
        surface_.Invalidate();
    }
    SyncWatchTimer(GetTickCount64());
}

void StageManager::Hide()
{
    if (!shown_)
        return;
    const double now = ClockMs();
    revealFrom_ = Reveal(0, now), revealStart_ = now, shown_ = false, inside_ = false;
    hover_ = pressed_ = dragHover_ = closeHot_ = closePressed_ = -1;
    YieldStripToStage();
    surface_.Invalidate(); // the cards slide back into the edge; then the window goes
    SetTimer(surface_.Hwnd(), kHideTimer, UINT(kRevealOutMs + kRevealStagger * kMaxEntries) + 200, nullptr); // whatever is drawn
    SyncWatchTimer(GetTickCount64());
}

std::shared_ptr<const WindowPicture> StageManager::PictureOf(HWND window, const std::wstring& app, std::wstring& cacheKey)
{
    auto it = pictures_.find(window);
    if (it != pictures_.end() && it->second.picture && it->second.picture->ok) {
        cacheKey = L"stage|w|" + std::to_wstring(reinterpret_cast<uintptr_t>(window)) + L"|" + std::to_wstring(it->second.gen);
        issuedWindowKeys_.insert(cacheKey);
        return it->second.picture;
    }
    // No picture (put away before WuYou started, or one that cannot be printed): its app's icon.
    const std::wstring appKey = AppKeyOf(app);
    cacheKey = L"stage|p|" + appKey;
    issuedPlaceholderApps_.insert(appKey);
    const float s = PopupScale(WorkArea());
    const bool dark = AppsDark();
    auto& ph = placeholders_[appKey];
    if (!ph.picture || !ph.hasIcon || ph.scale != s || ph.dark != dark) {
        const float fine = s * kPictureScale; // as the windows' own small pictures
        const int w = int(std::lround(kBoxW * fine)), h = int(std::lround(kBoxW * fine / 1.6f));
        // The largest icon the app has, up to 60 DIP.
        IconImage icon;
        for (int px : {std::min(256, int(std::lround(60 * fine))), 64, 48, 32}) {
            icon = tasks_.Icon(appKey, px);
            if (!icon.Empty())
                break;
        }
        if (!ph.picture || ph.scale != s || ph.dark != dark || !icon.Empty()) {
            if (ph.picture)
                ForgetImages(cacheKey, false);
            ph.picture = std::make_shared<const WindowPicture>(PlaceholderPicture(icon, w, h, dark));
            ph.hasIcon = !icon.Empty();
            ph.dark = dark;
            ph.scale = s;
        }
    }
    return ph.picture;
}

} // namespace wuyou
