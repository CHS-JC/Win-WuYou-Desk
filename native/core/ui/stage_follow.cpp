// A window of the stage going to another size, seen with what it shows right then: not a picture of it that is cut or filled up
// with a plain colour and gives way to another one, but the window itself, laying itself out as it grows or shrinks, in the
// same frame as its outline.
//
// No app can be made to have drawn in the very frame its window gets another size. So the window goes beside the screens
// (StageGlide::Aside) and gets its new size there, once; what it draws is on the graphics card already, and is drawn from
// there on our own layer where the user sees the window (ui/live_window.h), cut to the outline of that frame. Until it has
// drawn itself anew its picture goes the way; then the new look comes over it, as the outline opens up or draws in. In the
// end the window goes to its place under what is drawn of it, the same to the px, and that is taken away.
//
// It is only ever something on top: a window that cannot be captured, or does not go there, or shows nothing meanwhile, is
// put back at once, and its picture goes the way as it did before (ui/stage_slide.cpp).
#include "ui/stage_manager.h"

#include "clock.h"
#include "log.h"
#include "performance.h"
#include "render/capture.h"
#include "render/capture_origin.h"
#include "shell/stage_aside.h"
#include "ui/popup_theme.h"
#include "ui/stage_motion.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace wuyou {

namespace {

constexpr size_t kMostLive = 3;          // at once
constexpr double kChangedMs = 12;        // one that changes its size itself has done so for so long before it is put aside
constexpr double kBlindMs = 8;           // a frame made so shortly after it is seen again may still be of before
constexpr double kNoFrameMs = 320;       // from being put aside to the first of its frames: later its picture goes on
constexpr double kNotReadyMs = 260;      // and before it is: the capture not running yet
constexpr double kInMs = 45;             // its new look comes over the old one, where it is laid out for another size: else at once
constexpr double kWholeLateMs = 260;     // beside the screens for so long: seen as far as it has drawn itself
constexpr double kGapLateMs = 900;       // one with a black part it did not have before is not shown for so long: what was seen last has none
constexpr double kProvesMs = 130;        // seen in its new size: each frame is looked at first for so long still
constexpr int kProved = 3;               // so many are shown only once they are known to show something
constexpr double kBlankMs = 130;         // told to draw itself anew, and still nothing there
constexpr double kLookAgainMs = 24;      // later on they are only looked at so often
constexpr double kLandLateMs = 260;      // on its place, and it has not drawn itself whole yet
constexpr double kLandedMs = 24;         // back at its place for so long, it is on the screen under what is drawn of it
constexpr double kNotLandedMs = 15'400;  // it does not come back, its app being busy: longer than it is waited for (kAsideBackMs)
constexpr int kBadMost = 2;              // nothing to be seen so often: not tried again with this window
constexpr float kBrightest = 1.02f;      // a screen in HDR shows other apps' white brighter than what is drawn of them here
constexpr double kBackMs = 260;           // one left beside the screens glides back
constexpr ULONGLONG kStrayMs = 240;       // those are looked for so often at most
constexpr LONG kStrayPx = 40;
constexpr UINT kSoonMs = 900;            // a button is pressed: its frames are kept ready so long
constexpr UINT kPaceAheadMs = 1500;      // the pointer is at the buttons: frames of our own for so long

SIZE SizeOf(const RECT& r) { return {r.right - r.left, r.bottom - r.top}; }

SIZE Larger(SIZE a, SIZE b) { return {std::max(a.cx, b.cx), std::max(a.cy, b.cy)}; }

bool Near(SIZE a, SIZE b) { return std::abs(a.cx - b.cx) <= 2 && std::abs(a.cy - b.cy) <= 2; }

bool Covers(SIZE a, SIZE b) { return a.cx + 1 >= b.cx && a.cy + 1 >= b.cy; }

std::vector<RECT> OtherScreens(HMONITOR own)
{
    struct Seen {
        HMONITOR own;
        std::vector<RECT> others;
    } seen{own, {}};
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR m, HDC, LPRECT r, LPARAM l) -> BOOL {
            if (auto& to = *reinterpret_cast<Seen*>(l); m != to.own)
                to.others.push_back(*r);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&seen));
    return std::move(seen.others);
}

} // namespace

// A window with its own dialog open, one that has one size only, one its app keeps out of every picture: not these.
bool StageManager::CanFollow(HWND h)
{
    if (!liveOn_ || Lean() || !monitor_ || !IsWindow(h) || IsIconic(h) || !IsWindowVisible(h) || IsHungAppWindow(h) ||
        !(GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME))
        return false;
    if (std::ranges::count_if(slides_, [](const Slide& s) { return s.live.has_value(); }) >= ptrdiff_t(kMostLive))
        return false;
    DWORD kept = 0;
    if (GetWindowDisplayAffinity(h, &kept) && kept != 0)
        return false;
    if (const HWND dialog = GetWindow(h, GW_ENABLEDPOPUP); dialog && dialog != h && IsWindowVisible(dialog))
        return false;
    if (const auto bad = liveBad_.find(h); bad != liveBad_.end() && bad->second >= kBadMost)
        return false;
    if (brightAt_ == 0 || GetTickCount64() - brightAt_ > 10'000) {
        const MonitorColorInfo color = QueryMonitorColorInfo(monitor_);
        bright_ = color.hdr && color.sdrWhiteScale > kBrightest;
        brightAt_ = GetTickCount64();
    }
    return !bright_;
}

// The pointer is down on a button that will change its size: Windows takes a few frames until the first one of a window.
void StageManager::LiveSoon(HWND h) { LiveSoon(std::span(&h, 1), kSoonMs); }

void StageManager::LiveSoon(std::span<const HWND> windows, UINT ms)
{
    if (!Active() || carrying_ || dragWindow_ || linked_)
        return;
    std::erase_if(soon_, [&](const auto& kv) { return std::ranges::find(windows, kv.first) == windows.end(); });
    for (const HWND h : windows) {
        if (soon_.contains(h) || soon_.size() >= kMostLive || Moving(h) || Flying(h) || !CanFollow(h))
            continue;
        if (auto open = lives_.Open(h, SizeOf(MonitorInfo().rcMonitor), DrawDevice::Get()))
            soon_[h] = std::move(open);
    }
    if (!soon_.empty())
        SetTimer(flight_.Hwnd(), kSoonTimer, ms, nullptr);
    PaceAhead();
}

// Frames of our own beside what is seen, before anything moves: see ui/dock_pace.h.
void StageManager::Pace(bool on)
{
    if (on && Lean())
        return;
    if (!pace_) {
        if (!on)
            return;
        pace_ = std::make_unique<DockPace>(GetModuleHandleW(nullptr));
    }
    const RECT screen = MonitorInfo().rcMonitor;
    pace_->Run(on, POINT{screen.left, screen.bottom - 8});
}

void StageManager::PaceAhead()
{
    Pace(true);
    SetTimer(flight_.Hwnd(), kPaceTimer, kPaceAheadMs, nullptr);
}

// The corners of the screen another window lies in, over this one, or waits in as this one is to.
std::array<bool, kStageCorners> StageManager::TakenCorners(HWND h) const
{
    std::array<bool, kStageCorners> taken{};
    const RECT screen = MonitorInfo().rcMonitor;
    const auto each = [&](const auto& is) {
        for (size_t i = 0; i < kStageCorners; ++i)
            taken[i] = taken[i] || is(StageCorner(screen, i));
    };
    for (const Slide& s : slides_)
        if (s.window != h && s.live)
            each([&](const StageAsidePlace& p) { return p.right == s.live->place.right && p.bottom == s.live->place.bottom; });
    int looked = 0;
    for (HWND over = GetWindow(h, GW_HWNDPREV); over && looked < 400; over = GetWindow(over, GW_HWNDPREV), ++looked) {
        RECT is{};
        DWORD cloaked = 0;
        if (!IsWindowVisible(over) || IsIconic(over) || (GetWindowLongPtrW(over, GWL_EXSTYLE) & (WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_TRANSPARENT)) ||
            std::ranges::any_of(slides_, [over](const Slide& s) { return s.window == over; }) || !GetWindowRect(over, &is) ||
            (SUCCEEDED(DwmGetWindowAttribute(over, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked))
            continue;
        each([&](const StageAsidePlace& p) {
            const POINT at{p.right ? p.at.x : p.at.x - 1, p.bottom ? p.at.y : p.at.y - 1};
            return PtInRect(&is, at) != FALSE;
        });
    }
    return taken;
}

void StageManager::Follow(Slide& s)
{
    if (std::exchange(s.tried, true) || s.live || s.by || !CanFollow(s.window)) {
        soon_.erase(s.window);
        return;
    }
    const RECT screen = MonitorInfo().rcMonitor;
    const RECT whole = s.waits || s.end.maximize || IsZoomed(s.window) ? screen : s.to;
    const SIZE most = Larger(SizeOf(s.from), SizeOf(whole));
    const std::vector<RECT> others = OtherScreens(monitor_);
    const auto place = StageAside(screen, others, SIZE{most.cx + 64, most.cy + 64}, TakenCorners(s.window));
    std::shared_ptr<LiveWindow> window;
    if (const auto soon = soon_.find(s.window); soon != soon_.end()) {
        window = std::move(soon->second);
        soon_.erase(soon);
    }
    if (!place)
        return; // another screen lies on every side: it would be seen there
    if (!window || window->Now() == LiveWindow::State::Failed)
        window = lives_.Open(s.window, most, DrawDevice::Get());
    if (!window)
        return;
    s.live.emplace();
    s.live->window = std::move(window);
    s.live->place = *place;
}

// Beside the screens. to: its place, for one that has not been given it yet; none: it is there already.
bool StageManager::PutAside(Slide& s, const std::optional<RECT>& to, double now)
{
    Live& l = *s.live;
    RECT seen{}, frame{}; // of one moment: a size less another one's would be asked for later on
    if (!SeenFrame(s.window, seen, &frame))
        return false;
    const RECT b = BorderOf(s.window), whole{frame.left + b.left, frame.top + b.top, frame.right + b.right, frame.bottom + b.bottom};
    l.fromFrame = {seen.left - frame.left, seen.top - frame.top};
    l.fromWhole = {seen.left - whole.left, seen.top - whole.top};
    l.overFrame = {SizeOf(frame).cx - SizeOf(seen).cx, SizeOf(frame).cy - SizeOf(seen).cy};
    l.overWhole = {SizeOf(whole).cx - SizeOf(seen).cx, SizeOf(whole).cy - SizeOf(seen).cy};
    l.zoomed = IsZoomed(s.window) != FALSE;
    l.blind = !to; // unseen until now: what was captured meanwhile is empty
    l.asideAt = now;
    l.aside = true;
    l.drawn.Was(SizeOf(seen), now);
    const SIZE want = SizeOf(s.to);
    glide_.Aside(s.window, l.place, SIZE{want.cx + l.overFrame.cx, want.cy + l.overFrame.cy}, to);
    return true;
}

// It goes beside the screens once more; its last frame is drawn until the next one comes.
void StageManager::AgainLive(Live& l)
{
    l.aside = l.there = l.unzoom = false;
    l.blind = true;
    l.blindTo = 1e300;
    l.arrived = l.landing = l.blankAt = -1;
    l.elastic = {};
    l.proved = 0;
    l.turned = true;
    if (std::exchange(l.waiting, false))
        l.window->Back();
}

// Without its frames from here on: as its picture goes.
void StageManager::Unfollow(Slide& s, PCWSTR why)
{
    const bool aside = s.live->aside, was = s.live->there;
    s.ahead = false; // Windows is told now
    Log(L"stage: %p goes on as a picture: %s", s.window, why);
    s.live.reset();
    s.looked = false;
    if (!aside || !IsWindow(s.window) || IsIconic(s.window))
        return;
    if (glide_.Away(s.window))
        glide_.Land(s.window, true);
    else if (!was && !s.itself)
        glide_.Under(s.window, s.to, s.end); // it never went
}

// How large the window is in a frame of that size: without what the capture has around it.
SIZE StageManager::DrawnOf(const Live& l, SIZE frame)
{
    const SIZE over = l.window->Origin() == int(CaptureOf::Frame) ? l.overFrame : l.overWhole;
    return {std::max<LONG>(0, frame.cx - over.cx), std::max<LONG>(0, frame.cy - over.cy)};
}

void StageManager::ShowLive(Slide& s, LiveWindow::Frame frame, double now)
{
    Live& l = *s.live;
    l.frame = std::move(frame);
    l.drawn.Frame(DrawnOf(l, l.frame.size), now);
    ++l.frames;
}

// What Windows has captured of it since, if there is something in it. An app that does not draw beside the screens is told to
// once more; meanwhile what was seen last is. False: its picture goes on without its frames.
bool StageManager::TakeLive(Canvas& c, Slide& s)
{
    Live& l = *s.live;
    const HWND h = s.window;
    if (!std::exchange(l.compared, true)) // only now: it can be followed before its picture is there
        if (const IconImage& image = Taken(s).image; image.Data() && image.width >= Taken(s).width + 2 * kPicturePad)
            l.was = StageLines::Of(image.Data() + (size_t(kPicturePad) * size_t(image.width) + kPicturePad) * 4, Taken(s).width, Taken(s).height,
                                   size_t(image.width) * 4);
    // Where it goes, and Windows puts it there: it may draw itself anew with each step of the work area. What was seen last is
    // whole and stays until it is seen itself.
    const bool kept = l.good && (l.landing >= 0 || (s.bar && s.itself && !s.ahead));
    const bool proving = kept || l.proved < kProved || !l.good || c.now - l.goodAt < kProvesMs;
    if (const auto seen = l.window->Look(proving || c.now - l.lookedAt >= kLookAgainMs)) {
        l.lookedAt = c.now;
        l.loose |= seen->lines.Loose();
        const bool blank = StageBlank(seen->lines, l.was, std::max({s.tone.r, s.tone.g, s.tone.b}) <= 0.12f);
        if (l.waiting && seen->nth == l.next.nth) {
            l.waiting = false;
            if (blank) {
                l.window->Back();
            } else if (const bool gap = StageGap(seen->lines, l.was, int(l.next.size.cx)); gap && l.good && (kept || c.now - l.askedAt < kGapLateMs)) {
                l.window->Back(); // what was seen last was whole
            } else if (kept && !Near(DrawnOf(l, l.next.size), SizeOf(s.to))) {
                l.window->Back(); // of a step in between
            } else {
                l.gap = gap;
                ShowLive(s, std::exchange(l.next, {}), c.now);
                ++l.proved;
            }
        } else if (blank && !l.waiting && l.good && !kept) {
            l.good = false; // its picture again
            l.proved = 0;
            l.frame = {};
            l.drawn.Forget();
        }
        if (!blank || kept || l.landing >= 0) { // (back on the screen it is drawn anew: until then as it was seen last)
            l.blankAt = -1;
        } else if (l.blankAt < 0) {
            l.blankAt = c.now;
            StageGlide::Redraw(h);
        }
    }
    if (l.blankAt >= 0 && c.now - l.blankAt > kBlankMs) {
        std::erase_if(liveBad_, [](const auto& kv) { return !IsWindow(kv.first); });
        ++liveBad_[h];
        Unfollow(s, L"nothing in its frames");
        return false;
    }
    if (l.waiting || !(l.there || !l.blind) || l.window->Now() != LiveWindow::State::Runs)
        return true;
    if (LiveWindow::Frame frame; l.window->Next(c.D2D(), 0, l.blind ? l.blindTo : -1, frame)) {
        if (!proving) {
            ShowLive(s, std::move(frame), c.now);
        } else {
            l.next = std::move(frame);
            l.waiting = true;
            l.window->Look(true); // known by the next frame
        }
    }
    return true;
}

// One frame of it. The time its way goes on by: less than `step` where it would open up further than there is something to see.
double StageManager::StepLive(Canvas& c, Slide& s, double step)
{
    Live& l = *s.live;
    const HWND h = s.window;
    const LiveWindow::State state = l.window->Now();
    if (std::exchange(l.turned, false) && l.good) { // it is to have another size again: what is seen of it now is how it was
        const POINT from = l.window->Origin() == int(CaptureOf::Frame) ? l.fromFrame : l.fromWhole;
        const SIZE drawn = l.drawn.drawn;
        if (auto copy = c.Copied(l.frame.bitmap.get(), D2D1::Point2U(UINT32(std::max<LONG>(0, from.x)), UINT32(std::max<LONG>(0, from.y))),
                                 D2D1::SizeU(UINT32(drawn.cx), UINT32(drawn.cy)))) {
            l.base = std::move(copy);
            l.baseSize = drawn;
            l.good = false;
        }
    }
    if (l.over)
        return step;
    if (state == LiveWindow::State::Failed || (state == LiveWindow::State::Runs && l.window->Origin() == int(CaptureOf::Other))) {
        Unfollow(s, L"no frames of it");
        return step;
    }
    const auto paced = [&] {
        if (!s.moving || l.landing >= 0)
            return step;
        const SIZE next = SizeOf(SlideRect(s, step)), is = LookSize(s);
        return l.elastic.Step(step, GivesWay(CalmOf(s), is, next) || Covers(Larger(is, SizeOf(s.from)), next) || (l.good && Covers(l.drawn.drawn, next)));
    };
    const bool changed = s.itself || s.end.maximize || l.unzoom;
    if (!l.aside && s.ahead) { // it takes the size it will have there, before Windows knows of the area
        if (state != LiveWindow::State::Runs && s.elapsed > kNotReadyMs) {
            Unfollow(s, L"its frames come too late");
            return step;
        }
        if (!s.under || state != LiveWindow::State::Runs)
            return paced();
        if (!PutAside(s, s.to, c.now)) {
            Unfollow(s, L"no place of it");
            return step;
        }
        l.blind = true;
        return paced();
    }
    if (!l.aside) {
        const double sized = s.under && changed && !s.release && !s.comes ? glide_.SizedFor(h) : -1;
        if (sized >= kChangedMs && s.revealed < 0) {
            if (state == LiveWindow::State::Runs) {
                if (!PutAside(s, std::nullopt, c.now)) {
                    Unfollow(s, L"no place of it");
                    return step;
                }
            } else if (sized > kNotReadyMs) {
                Unfollow(s, L"its frames come too late");
                return step;
            }
        }
        return paced();
    }
    if (!glide_.Away(h)) {
        if (IsIconic(h) && !s.by && !s.adopts && !s.release)
            return 0; // minimized this very moment: its picture goes on from here with the next frame (WentDown)
        if (!l.there) {
            Unfollow(s, L"it does not go beside the screen");
        } else { // minimized, made as large as the screen, closed: the user, or its app, meanwhile
            Log(L"stage: %p was changed on its way", h);
            l.over = true;
            s.moving = true;
            s.revealed = s.fadeAt = s.elapsed;
        }
        return step;
    }
    if (const double out = l.there ? 0.0 : glide_.AsideFor(h); !l.there && out >= 0) {
        l.there = true;
        l.thereAt = c.now;
        l.proved = 0; // from here on it draws where no screen shows it
        StageGlide::Redraw(h);
        if (l.blind)
            l.blindTo = ClockMs() - out + kBlindMs;
        s.moving = true;
    }
    if (!TakeLive(c, s))
        return step;
    l.drawn.Look(c.now);
    if (!l.frame.bitmap && c.now - std::max(l.there ? l.thereAt : l.asideAt, l.lookedAt - kBlankMs) > kNoFrameMs) {
        Unfollow(s, L"its frames do not come");
        return step;
    }
    if (l.landing >= 0) {
        if (s.revealed < 0 && glide_.LandedFor(h) >= kLandedMs)
            s.revealed = s.fadeAt = s.elapsed;
        else if (s.revealed < 0 && c.now - l.landing > kNotLandedMs)
            Unfollow(s, L"it does not come back to its place");
        return step;
    }
    if (RECT home{}; glide_.PlaceMoved(h, home)) { // the bars left another area, its app wants to be elsewhere
        home = RECT{home.left + l.fromFrame.x, home.top + l.fromFrame.y, home.left + l.fromFrame.x + SizeOf(home).cx - l.overFrame.cx,
                    home.top + l.fromFrame.y + SizeOf(home).cy - l.overFrame.cy};
        if (!StageNearRect(home, s.to, 2))
            TurnTo(s, home);
    }
    if (!l.there)
        return paced();
    const SIZE to = SizeOf(s.to);
    glide_.Size(h, SIZE{to.cx + l.overFrame.cx, to.cy + l.overFrame.cy});
    if (to.cx != l.asked.cx || to.cy != l.asked.cy)
        l.asked = to, l.askedAt = c.now, l.drewAt = -1;
    const bool whole = l.frame.bitmap && l.drawn.stands && Near(l.drawn.size, to) && !l.gap;
    if (whole && l.drewAt < 0)
        l.drewAt = c.now;
    if (!l.good && l.frame.bitmap && (whole || (!l.gap && c.now - l.askedAt >= kWholeLateMs)) && NewLookDue(s)) {
        const SIZE was = LookSize(s);
        l.good = true;
        l.goodAt = c.now;
        l.inMs = Near(l.drawn.drawn, was) ? 0 : kInMs;
    }
    step = paced();
    // Still black where it became larger: that is never shown. It draws the rest once it is back, its picture over it till then.
    const bool unseen = !l.good && l.gap && c.now - l.askedAt >= kWholeLateMs;
    if ((unseen || (l.good && c.now - l.goodAt >= l.inMs)) && s.moving && (s.elapsed >= s.ms || StageNearRect(SlideRect(s), s.to, 1))) {
        if (l.arrived < 0)
            l.arrived = c.now;
        const bool all = Covers(l.drawn.drawn, to) || c.now - l.arrived >= kLandLateMs;
        s.ahead &= !all; // nothing moves any more: Windows is told (SlidesShown)
        if (all && !AreaUnknown(s)) {
            glide_.Land(h);
            l.landing = c.now;
            l.proved = 0;
        }
    }
    return step;
}

// What it shows in its new size, over how it was.
void StageManager::PaintLive(Canvas& c, const Slide& s, const D2D1_RECT_F& at)
{
    const Live& l = *s.live;
    const bool good = l.good && l.frame.bitmap;
    const float in = !good ? 0.f : l.inMs > 0 ? float(std::clamp((c.now - l.goodAt) / l.inMs, 0.0, 1.0)) : 1.f;
    const POINT from = l.window->Origin() == int(CaptureOf::Frame) ? l.fromFrame : l.fromWhole;
    const float round = kWindowCorner * PopupScale(MonitorInfo().rcWork), first = s.large->corner;
    const float last = l.zoomed || s.end.maximize ? 0.f : first > 0 ? first : round;
    const float corner = first + (last - first) * float(std::clamp(s.elapsed / s.ms, 0.0, 1.0));
    const StageCalm* calm = CalmOf(s);
    const Look was{[&](float opacity) {
                       if (l.base)
                           c.Live(l.base.get(), D2D1::Point2F(0, 0), D2D1::SizeF(float(l.baseSize.cx), float(l.baseSize.cy)), at, corner, opacity, l.loose,
                                  calm);
                       else
                           c.ImageWithin(s.largeKey, s.large->image, float(kPicturePad), at, corner, opacity, 0, calm);
                   },
                   SeenSize(c, s, calm, at)};
    const SIZE drawn = l.drawn.drawn;
    const StageCalm opens = OpensAt(s);
    const Look now{[&](float opacity) {
                       c.Live(l.frame.bitmap.get(), D2D1::Point2F(float(from.x), float(from.y)), D2D1::SizeF(float(drawn.cx), float(drawn.cy)), at, corner,
                              opacity, l.loose, opens.rows ? &opens : nullptr);
                   },
                   good ? drawn : SIZE{}};
    PaintLooks(c, at, corner, s.tone, was, now, SizeOf(s.to), in, l.loose);
}

// The clicks meant for windows that are out of sight meanwhile.
void StageManager::CatchClicks()
{
    RECT over{};
    for (const Slide& s : slides_)
        if (s.going && s.under && s.revealed < 0) {
            const RECT is = SlideRect(s), was = over;
            UnionRect(&over, &was, &is);
        }
    catch_.Over(over, flight_.Hwnd());
}

// One left beside the screens (StageStray) comes to where it belongs, else into the middle of the screen.
void StageManager::TendStrays()
{
    const ULONGLONG now = GetTickCount64();
    if (now - straysAt_ < kStrayMs)
        return;
    straysAt_ = now;
    const RECT screen = MonitorInfo().rcMonitor;
    RECT most = screen; // one that reaches further in is none, whatever its shadow adds to it
    InflateRect(&most, -kStrayPx, -kStrayPx);
    std::vector<RECT> screens;
    for (const TaskItem& t : items_)
        for (const HWND h : t.windows) {
            RECT is{}, in{};
            if (!GetWindowRect(h, &is) || IntersectRect(&in, &is, &most))
                continue;
            if (!IsWindow(h) || !IsWindowVisible(h) || IsIconic(h) || IsHungAppWindow(h) || h == dragWindow_ || h == linked_ || Moving(h) || Flying(h) ||
                glide_.Away(h) || stage_aside::Is(h) || GetPropW(h, detail::kDockedMark) || !SeenFrame(h, is) || !StageStray(is, std::span(&screen, 1)))
                continue;
            if (screens.empty())
                screens = OtherScreens(monitor_), screens.push_back(screen);
            if (!StageStray(is, screens))
                continue;
            Log(L"stage: %p was left beside the screens, and comes back", h);
            if (IsZoomed(h)) {
                stage_aside::FitMaximized(h, screen);
                continue;
            }
            const RECT area = ArrangeArea();
            const SIZE size{std::min(is.right - is.left, area.right - area.left), std::min(is.bottom - is.top, area.bottom - area.top)};
            RECT to{(area.left + area.right - size.cx) / 2, (area.top + area.bottom - size.cy) / 2, 0, 0};
            to.right = to.left + size.cx, to.bottom = to.top + size.cy;
            if (const auto tile = tiles_.find(h); tile != tiles_.end() && !IsRectEmpty(&tile->second.rect))
                to = tile->second.rect;
            glide_.To(h, to, kBackMs * (inMs_ / kStageInMs), {});
        }
}

} // namespace wuyou
