// Windows on the stage going to another size there: their pictures slide, drawn by the graphics card, while the windows
// themselves are unseen (shell/stage_veil.h), take their new size once and have the way's time to draw themselves in it.
// The picture is not stretched: it keeps its size, cut where its place is smaller. Once the window has drawn itself in its new
// size, that comes over it, still on the way: as soon as the way opens up further than the old picture reaches, or, where it
// gets smaller, half of the way there. Those that go together go in the same steps (ui/stage_way.h).
//
// A window the user maximizes or restores (its button, a double click on its title bar), or that is fitted into another
// work area, changes itself: its picture is over it first, then it is let do so, unseen, and the picture grows or shrinks
// to what it made of it (SlideOver).
//
// One that only moves goes itself (ui/stage_glide.h): nothing in it changes. So does one no picture is taken of in time.
#include "ui/stage_manager.h"

#include "clock.h"
#include "log.h"
#include "shell/patient_call.h"
#include "shell/screen_air.h"
#include "ui/dock_slide.h"
#include "ui/genie_windows.h"
#include "ui/popup_theme.h"
#include "ui/stage_motion.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace wuyou {

namespace {

constexpr double kSlideMs = 400;             // at normal speed (stageInSpeed)
constexpr LONG kSlidePx = 24;                // a smaller change of size is made by the window itself
constexpr ULONGLONG kPictureWaitMs = 130;    // for the pictures of all that go together
constexpr ULONGLONG kPictureSoonMs = 40;     // after that an earlier one does, about its size: standing still is seen, that is not
constexpr ULONGLONG kPictureNewMs = 1000;    // one this new needs no other: its frames as it is come over it on the way
constexpr ULONGLONG kPictureOldMs = 1500;    // and an older one than this shows what is no longer there
constexpr ULONGLONG kPictureKeptMs = 20'000; // but one of just its size does, sooner than a window that stands still
constexpr double kLookMs = 45;               // a window in its new size this long is pictured, unseen (as good as drawn: kDrawnMs)
constexpr double kAfterMs = 45;              // from the corners it had to those it has now
constexpr double kDrawnMs = 110;             // a window in its new size this long has drawn itself
constexpr double kLateMs = 500;              // after landing: seen, drawn or not
constexpr double kRevealPart = 0.9, kFadePart = 0.96; // of the way: it is there, and seen again under its picture; the picture fades
constexpr double kBentPart = 0.68;           // of the way: a picture that gave way (ui/stage_calm.h) becomes how it looks now
constexpr double kCatchUp = 1.7;             // so much faster, until it is where the taskbar is
constexpr double kSlideFadeMs = 110;
constexpr double kOldGoesMs = 16;            // a picture laid out for another size goes at once, this long after its window is seen for sure
constexpr double kClearMostMs = 500;         // landed, its picture waits so long for the window to be wholly back
constexpr double kAskZoomMs = 90, kAskZoomLateMs = 260, kAskZoomMostMs = 1200; // let maximize itself, and nothing changed: it is asked to
constexpr double kLetMs = 120;               // the longest a window waits to be let change itself, its picture over it
constexpr ULONGLONG kMostMs = 2500;          // besides its way: a picture there longer hides a window the user cannot see any more
constexpr ULONGLONG kBackMs = 15'000;        // and one whose window is on its way back from beside the screens (StageGlide, kAsideBackMs)
constexpr double kWayMs = 500;               // it waits for its app so long already: then it gives way to what comes in front
constexpr LONG kWayPx = 24;                  // and lies over so much of it
constexpr ULONGLONG kDockedOldMs = 60'000;   // a docked one's picture may be older: without any it jumped
constexpr double kGuessMs = 200;             // unchanged for so long after the click: it was another button
constexpr double kGoneMs = 260;              // hidden for so long: it was closed. Less: it hid while it changed
constexpr double kComesMostMs = 1500;        // the bars leave another area: it is waited for so long until Windows has the last of it
constexpr double kAnswersMs = 400;           // told of it: whatever it is by then is the last of it
constexpr double kFittedMs = 250;            // and then so long until the window has its size
constexpr double kStalledMs = 400;           // no frame of its picture for so long: its window is seen again
constexpr double kNewWayPart = 0.45;         // of the time, at least, for the way to where it really went
constexpr double kUnseenMostMs = 450;        // a way waits for its frames to be seen so long in all, then it goes on
constexpr ULONGLONG kStoppedMs = 300;        // not looked at for so long, while it is at every few frames
constexpr double kStallMs = 50;              // none of them shown for so long: more than Windows is ever behind by
constexpr size_t kMissMost = 16;

SIZE SizeOf(const RECT& r) { return {r.right - r.left, r.bottom - r.top}; }

// It is turned on its way: what is seen of it by now is how it was.
template<class S> void TakeAfter(S& s)
{
    if (s.after && s.afterAt >= 0) {
        s.large = std::move(s.after);
        s.largeKey = std::move(s.afterKey);
    }
    s.after = nullptr;
    s.afterKey.clear();
    s.afterAt = -1;
}

bool Fits(const WindowPicture& p, const RECT& frame, bool about)
{
    const LONG w = frame.right - frame.left, h = frame.bottom - frame.top;
    return p.ok && std::abs(p.width - w) <= (about ? w / 3 : 2) && std::abs(p.height - h) <= (about ? h / 3 : 2);
}

} // namespace

RECT StageManager::SlideRect(const Slide& s, double ahead) const
{
    const double at = s.elapsed + ahead;
    const float t = float(std::clamp(at / s.ms, 0.0, 1.0));
    if (s.by)
        return DockLeaveAt(s.from, *s.by, s.to, at, s.ms).at;
    return s.carry.On(s.bar ? StageRectAt(s.from, s.to, motion::BarSlide(t)) : StageWayAt({s.from, s.to}, s.way, t), at);
}

// What it has of its movement as it is turned `to` elsewhere. One that goes along with the taskbar keeps to that.
StageCarry StageManager::CarryOf(const Slide& s, const RECT& to) const
{
    constexpr double kBeforeMs = 12;
    if (s.by || s.bar || !s.moving || s.elapsed < kBeforeMs || s.elapsed >= s.ms)
        return {};
    return StageCarryOf(SlideRect(s, -kBeforeMs), SlideRect(s), kBeforeMs, s.to, to);
}

void StageManager::TurnTo(Slide& s, const RECT& to)
{
    if (s.live) {
        s.live->arrived = -1;
        s.live->turned |= std::abs((to.right - to.left) - (s.to.right - s.to.left)) > 2 || std::abs((to.bottom - to.top) - (s.to.bottom - s.to.top)) > 2;
    }
    const RECT is = SlideRect(s); // before it has the new carry: that counts from its new start
    s.carry = CarryOf(s, to);
    s.from = is;
    s.to = to;
    s.shadeFrom = std::max(s.shade, 0.f);
    s.way = {};
    s.fresh = false;
    s.ms = std::max(s.ms - s.elapsed, kNewWayPart * s.ms);
    s.elapsed = 0;
}

// How dark its shadow is by now. A window seen beneath has its own, a maximized one has none; in between it gets darker or
// lighter as it goes.
void StageManager::StepShade(Slide& s, double step, double sized)
{
    bool bare = s.shadeFrom <= 0;
    if (s.by)
        bare = false;
    else if (!s.itself)
        bare = s.end.maximize;
    else if (sized >= 0 && IsWindow(s.window))
        bare = IsZoomed(s.window) != FALSE;
    else if (s.want)
        bare = s.want == SC_MAXIMIZE;
    const float t = float(std::clamp(s.elapsed / s.ms, 0.0, 1.0));
    const float goal = !s.under || (s.revealed >= 0 && !s.by) ? 0.f : s.shadeFrom + ((bare ? 0.f : 1.f) - s.shadeFrom) * t;
    s.shade = StageShadeStep(s.shade, goal, step);
}

// Those that set off together, in the same two steps, or in one movement.
void StageManager::SetWays()
{
    std::vector<StageFromTo> all;
    for (const Slide& s : slides_)
        if (s.going && s.fresh && !s.itself && !s.by)
            all.push_back({s.from, s.to});
    StageWay way = StageWayOf(all);
    if (!way.two)
        way.ahead = StageApart(all);
    for (Slide& s : slides_)
        if (s.going && std::exchange(s.fresh, false) && !s.itself && !s.by) {
            s.way = way;
            if (way.two)
                s.ms *= StageWay::kLonger;
        }
}

// How large what is seen of it was drawn: its picture, or what it showed as it was turned on its way.
SIZE StageManager::LookSize(const Slide& s) { return s.live && s.live->base ? s.live->baseSize : s.large ? SIZE{s.large->width, s.large->height} : SIZE{}; }

// Its picture gives way (ui/stage_calm.h), so nothing is missing while its app lays itself out: one of the same size does for
// what was seen of it as it was turned on its way, too.
std::optional<StageCalm> StageManager::CalmOf(const Slide& s) const
{
    const SIZE is = LookSize(s), to = SizeOf(s.to);
    const auto of = [&](const WindowPicture& p) { return StageCalmFor(p.calm, int(is.cx), int(is.cy), int(to.cx), int(to.cy)); };
    const auto same = [&](const std::shared_ptr<const WindowPicture>& p) { return p && std::abs(p->width - is.cx) <= 2 && std::abs(p->height - is.cy) <= 2; };
    if (s.live && s.live->base && s.live->loose)
        return std::nullopt;
    if (same(s.large))
        return of(*s.large);
    const auto p = pictures_.find(s.window);
    return p != pictures_.end() && same(p->second.large) ? std::optional(of(*p->second.large)) : std::nullopt;
}

bool StageManager::GivesWay(const StageCalm* calm, SIZE is, SIZE want)
{
    return calm && (want.cx <= is.cx + 1 || calm->columns) && (want.cy <= is.cy + 1 || (calm->bands.count ? calm->bands.smooth : bool(calm->rows)));
}

// It gets only taller (the taskbar goes), and its picture gives way for that: its new look can come at once, opening up at the
// same place.
StageCalm StageManager::OpensAt(const Slide& s) const
{
    const auto calm = CalmOf(s);
    const SIZE is = LookSize(s), to = SizeOf(s.to);
    return calm && std::abs(is.cx - to.cx) <= 2 ? StageOpensUp(*calm, int(is.cy), int(to.cy)) : StageCalm{};
}

// Is it time for how it looks in its new size? (ui/stage_way.h)
bool StageManager::NewLookDue(const Slide& s) const
{
    if (OpensAt(s).Gives())
        return true;
    // Its picture gives way and shows the same: what stands at its edge goes along with that. The new look, as large as it will
    // be, would have it past the edge, or not there yet; so that comes when the edge is nearly there.
    if (const auto calm = CalmOf(s)) {
        const SIZE is = LookSize(s), to = SizeOf(s.to);
        if (StageBends(calm->columns, int(is.cx), int(to.cx)) && (calm->bands.count || StageBends(calm->rows, int(is.cy), int(to.cy))))
            return s.elapsed >= kBentPart * s.ms;
    }
    return s.elapsed >= s.ms || StageLookDue(LookSize(s), SizeOf(SlideRect(s)), SizeOf(s.to));
}

// The time of a picture on its way goes on only while it is seen. Windows can take a tenth of a second and more to bring
// the layer up, or stop showing its frames for a moment: what moved on meanwhile was then seen to jump.
double StageManager::SeenStep(bool drawn, unsigned shown, double& waited, double step)
{
    if (!drawn || waited >= kUnseenMostMs || flightUnseen_ || (flight_.Seen(shown) && flight_.Stalled() < kStallMs))
        return step;
    waited += step;
    return 0;
}

StageManager::Slide* StageManager::SlideOf(HWND h)
{
    const auto it = std::ranges::find_if(slides_, [h](const Slide& s) { return s.window == h; });
    return it != slides_.end() ? &*it : nullptr;
}

bool StageManager::Moving(HWND h) const
{
    return glide_.Moving(h) || std::ranges::any_of(slides_, [h](const Slide& s) { return s.window == h; });
}

// Another size: its picture slides there. False: it goes itself.
bool StageManager::SlideTo(HWND h, const RECT& to, const StageGlide::End& end, double part)
{
    Slide* old = SlideOf(h);
    if (IsIconic(h))
        return false;
    RECT is{};
    if (old && old->going)
        is = SlideRect(*old);
    else if (!SeenFrame(h, is))
        return false;
    const bool sizes = std::abs((is.right - is.left) - (to.right - to.left)) > kSlidePx || std::abs((is.bottom - is.top) - (to.bottom - to.top)) > kSlidePx;
    if (!old && !sizes && !end.maximize && !IsZoomed(h))
        return false;
    glide_.Stop(h);
    Slide s;
    if (old) {
        LetChange(*old);
        s = std::move(*old);
        s.itself = s.waits = s.looked = s.guess = false;
        s.by.reset();
        s.narrow = nullptr;
        s.unseen = 0;
        s.since = GetTickCount64();
        TakeAfter(s);
    } else
        slides_.emplace_back(), old = &slides_.back();
    s.window = h;
    s.carry = s.going && barMs_ <= 0 ? CarryOf(s, to) : StageCarry{};
    s.from = is;
    s.to = to;
    s.shadeFrom = s.going ? std::max(s.shade, 0.f) : IsZoomed(h) ? 0.f : 1.f;
    s.want = 0;
    s.end = end;
    s.end.border = OrdinaryBorderOf(h);
    s.ms = kSlideMs * (inMs_ / kStageInMs) * std::max(part, 0.75);
    s.way = {};
    s.bar = barMs_ > 0;
    if (s.bar)
        s.ms = barMs_;
    s.fresh = !s.bar;
    s.elapsed = 0;
    s.revealed = s.fadeAt = -1;
    if (s.live && s.live->aside && !s.live->over && !end.maximize && !s.live->zoomed && glide_.Away(h)) {
        s.live->arrived = s.live->landing = -1;
        s.live->turned = true;
        glide_.Home(h, to); // it goes on, too
    } else if (s.under) { // turned on its way: its picture goes on from where it is
        s.live.reset();
        glide_.Under(h, to, s.end);
    }
    *old = std::move(s);
    if (!old->going) {
        old->since = GetTickCount64();
        if (!SlidePicture(*old) && !old->asked) {
            old->asked = true;
            Picture& p = pictures_[h];
            old->askedGen = p.gen;
            p.taken = old->since;
            RequestPicture(h, true);
        }
        SetTimer(surface_.Hwnd(), kSlideTimer, USER_TIMER_MINIMUM, nullptr); // once all that go together are told
    }
    return true;
}

// What is seen of it: a maximized one can lie a little over the screen's edges. Minimized, nothing is: Windows gives a place
// far off the screen's top left corner then, and a picture that went there flew off across it.
bool StageManager::SeenFrame(HWND h, RECT& frame, RECT* all) const
{
    if (!UpFrame(h, frame))
        return false;
    if (all)
        *all = frame;
    if (IsZoomed(h)) {
        const RECT screen = MonitorInfo().rcMonitor, whole = frame;
        IntersectRect(&frame, &whole, &screen);
    }
    return !IsRectEmpty(&frame);
}

// A window docked at the screen's edge goes away (ui/edge_dock.h) from another size than it has there: first it gets as
// narrow as that (`docked`), then it slides out over the edge. release: it is minimized by its button, under its picture.
bool StageManager::SlideAway(HWND h, const RECT& docked, const RECT& away, std::function<void()>& release)
{
    if (!Active() || carrying_ || dragWindow_ || linked_ || !IsWindow(h) || IsIconic(h) || IsHungAppWindow(h) || Flying(h))
        return false;
    if (Slide* on = SlideOf(h); on && on->live)
        Unfollow(*on, L"it goes over the edge");
    if (release ? !SlideOver(h, away, false, release, true) : !SlideTo(h, away, {}, 1.0))
        return false;
    Slide& s = *SlideOf(h);
    Leaves(s, docked);
    Log(L"stage: %p, docked, %s and goes over the edge", h, StageNearRect(s.from, docked, 2) ? L"is minimized" : L"gets narrow");
    return true;
}

// From where it is now over the edge (Slide::to). How it looked when it was as narrow as that the last time is at hand: the
// window itself is still large, or minimized already.
void StageManager::Leaves(Slide& s, const RECT& docked)
{
    s.by = docked;
    s.ms = DockLeaveMs(s.from, docked, s.to) * (inMs_ / kStageInMs);
    if (narrow_.window != s.window || !narrow_.look || !DockLeaveNarrows(s.from, docked, s.to) || !Fits(*narrow_.look, docked, true))
        return;
    s.narrow = narrow_.look;
    s.narrowKey = narrow_.key;
    s.looked = true;
}

RECT StageManager::StopAway(HWND h)
{
    const Slide* s = SlideOf(h);
    const RECT at = s && s->going ? SlideRect(*s) : RECT{};
    StopMove(h);
    return at;
}

bool StageManager::SlideOver(HWND h, const RECT& to, bool waits, std::function<void()>& release, bool docked)
{
    if (!Active() || carrying_ || dragWindow_ || linked_ || (!docked && (!InStage(h) || !TileUp(h))) || Flying(h) || Moving(h) || glide_.Veiled(h) ||
        IsHungAppWindow(h))
        return false;
    Slide s;
    s.window = h;
    s.itself = s.asked = true; // there is no time for another picture
    s.docked = docked;
    if (!SeenFrame(h, s.from) || !SlidePicture(s))
        return false;
    s.to = to;
    s.shadeFrom = IsZoomed(h) ? 0.f : 1.f;
    s.waits = waits;
    s.ms = kSlideMs * (inMs_ / kStageInMs);
    s.since = GetTickCount64();
    s.going = true;
    s.release = std::move(release);
    if (RECT whole{}; UpFrame(h, whole))
        if (const auto seen = Seen(h, whole); seen && EqualRect(&seen->at, &s.from)) {
            s.spare = std::exchange(s.large, SeenPicture(*seen));
            s.spareKey = std::exchange(s.largeKey, seen->key);
        }
    SetTransitions(h, false);
    if (primedShown_ == h)
        primedShown_ = nullptr; // drawn ahead for a minimize: the same picture at the same place
    primed_ = nullptr;
    primedPicture_ = nullptr;
    primedSeen_.reset();
    slides_.push_back(std::move(s));
    Launch();
    if (docked) // over all others, as the docked ones are: right under its picture, or that is not seen
        SetWindowPos(h, flight_.Hwnd(), 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
    return true;
}

// The bars leave another area again while its picture is still over it from the last time: on from there. False: the
// change can be made at once, unseen; the picture follows it (PaintSlides).
bool StageManager::SlideAgain(Slide& s, std::function<void()>& release)
{
    if (s.release) { // it has not been let do the first one yet: both together
        s.release = [first = std::move(s.release), then = std::move(release)] {
            first();
            then();
        };
        return true;
    }
    RECT is{};
    if (!s.going || s.revealed < 0 || !SeenFrame(s.window, is))
        return false;
    // It is seen again, its picture about to go: over it once more, then unseen.
    s.from = s.to = is;
    s.shadeFrom = IsZoomed(s.window) ? 0.f : 1.f;
    s.want = 0;
    s.way = {};
    TakeAfter(s);
    s.itself = s.waits = true;
    s.under = s.moving = s.looked = s.ahead = false;
    s.shown = 0;
    if (s.live && !s.live->over && s.live->good) {
        AgainLive(*s.live); // what it shows now is drawn over it
    } else {
        s.live.reset();
        s.tried = false;
    }
    s.told = s.drawn = false;
    s.unseen = s.notYet = 0;
    s.elapsed = s.held = 0;
    s.revealed = s.fadeAt = -1;
    s.ms = kSlideMs * (inMs_ / kStageInMs);
    s.since = GetTickCount64();
    s.release = std::move(release);
    Launch();
    return true;
}

// Maximized a moment ago and restored at once, or the other way round: it turns where it is seen to be.
bool StageManager::SlideBack(Slide& s, const RECT& to, std::function<void()>& release)
{
    if (!s.going || !s.itself || !s.under || s.release || s.by || s.adopts || s.guess || !IsWindowVisible(s.window) || IsHungAppWindow(s.window))
        return false;
    Log(L"stage: %p turns on its way", s.window);
    const bool seen = s.revealed >= 0; // it has arrived, and its picture is about to go
    s.shadeFrom = seen ? (IsZoomed(s.window) ? 0.f : 1.f) : std::max(s.shade, 0.f);
    s.want = IsZoomed(s.window) ? SC_RESTORE : SC_MAXIMIZE;
    s.letAt = -1;
    s.from = SlideRect(s);
    s.carry = {};
    s.to = to;
    s.way = {};
    s.ms = kSlideMs * (inMs_ / kStageInMs);
    s.elapsed = s.held = 0;
    s.revealed = s.fadeAt = -1;
    s.moving = s.looked = s.waits = s.told = s.bar = s.ahead = false;
    s.since = GetTickCount64();
    TakeAfter(s);
    if (s.live && s.live->over)
        s.live.reset();
    if (s.live)
        AgainLive(*s.live);
    s.release = std::move(release);
    SetTransitions(s.window, false);
    if (seen) { // over it once more first, or neither is seen for a moment
        s.under = s.drawn = false;
        s.shown = 0;
        s.unseen = 0;
        glide_.Reveal(s.window, true);
    } else {
        glide_.Again(s.window);
    }
    return true;
}

void StageManager::TurnOnTitle(POINT at)
{
    const LONG tall = std::lround(36 * PopupScale(MonitorInfo().rcWork));
    for (Slide& s : slides_) {
        const RECT is = SlideRect(s);
        WINDOWPLACEMENT wp{sizeof(wp)};
        if (!PtInRect(&is, at) || at.y >= is.top + tall || !(GetWindowLongPtrW(s.window, GWL_STYLE) & WS_MAXIMIZEBOX) || !GetWindowPlacement(s.window, &wp))
            continue;
        const HWND h = s.window;
        const bool zoomed = IsZoomed(h) != FALSE;
        std::function<void()> release = [h, zoomed] { PostMessageW(h, WM_SYSCOMMAND, zoomed ? SC_RESTORE : SC_MAXIMIZE, 0); };
        SlideBack(s, zoomed ? NormalOf(h, wp) : ZoomArea(), release);
        return;
    }
}

// Something else is in front of where the picture of one that hangs is: a dialog, or the Task Manager that is to end it.
bool StageManager::SlideInTheWay(const Slide& s) const
{
    const HWND front = GetForegroundWindow();
    DWORD process = 0;
    if (!front || front == s.window || GetWindow(front, GW_OWNER) == s.window || !GetWindowThreadProcessId(front, &process) || process == GetCurrentProcessId())
        return false;
    RECT is{}, both{};
    const RECT at = SlideRect(s);
    return SeenFrame(front, is) && IntersectRect(&both, &is, &at) && both.right - both.left > kWayPx && both.bottom - both.top > kWayPx;
}

// Whatever went wrong on its way (no frames came, an app that hangs): no picture stays over a window.
bool StageManager::SlideLate(const Slide& s, ULONGLONG now) const
{
    const bool comes = s.live && s.live->landing >= 0 && !s.live->over; // its app is busy: its last look stays until it is back
    if (comes && ClockMs() - s.live->landing > kWayMs && SlideInTheWay(s))
        return true;
    return s.going && (now > s.since + kMostMs + (comes ? kBackMs : 0) + ULONGLONG(s.ms + s.unseen) ||
                       (s.under && s.revealed < 0 && s.last > 0 && ClockMs() - s.last > kStalledMs));
}

void StageManager::TendSlides(ULONGLONG now)
{
    std::vector<HWND> late;
    const bool held = lookedAt_ > 0 && now - lookedAt_ > kStoppedMs; // this thread itself was: the frames go on with it
    lookedAt_ = now;
    for (const Slide& s : slides_)
        if (!held && SlideLate(s, now))
            late.push_back(s.window);
    for (const HWND h : late) {
        Log(L"stage: the picture of %p was still over it, taken away", h);
        StopMove(h);
    }
    if (!late.empty() && slides_.empty())
        GlideDone();
    if (areaRelease_ && !AreaWaits(now))
        LetArea();
    TurnLater();
}

void StageManager::LetChange(Slide& s)
{
    if (!s.release)
        return;
    releases_.push_back(std::exchange(s.release, nullptr)); // off any pass over the slides
    s.letAt = ClockMs();
    if (s.want)
        glide_.Listen(s.window);
    if (!PostMessageW(flight_.Hwnd(), kReleaseMessage, 0, 0))
        RunReleases();
}

// Its button was clicked, or its title bar twice, and it was let have that under its picture. An app from the Store does not get
// a click where it is not seen: it grew and shrank straight back. It is asked in words then: to be as large as the screen, or not,
// not to change, so one that did it after all stays as it is. Any other is asked only once it has come to its messages since: one
// that is busy has the click still before it, and would turn back on that.
void StageManager::AskZoom(Slide& s)
{
    if (!s.want || s.release || s.letAt < 0)
        return;
    if (!IsWindow(s.window) || IsIconic(s.window) || (IsZoomed(s.window) != FALSE) == (s.want == SC_MAXIMIZE)) {
        s.want = 0;
        return;
    }
    const double since = ClockMs() - s.letAt;
    if (since < (genie::StoreFrame(s.window) ? kAskZoomMs : kAskZoomLateMs))
        return;
    glide_.Await(s.window);
    if (!glide_.Listened(s.window)) {
        if (since > kAskZoomMostMs)
            s.want = 0;
        return;
    }
    const UINT want = std::exchange(s.want, 0);
    Log(L"stage: %p did not take the click, asked to be %s", s.window, want == SC_MAXIMIZE ? L"maximized" : L"restored");
    PostMessageW(s.window, WM_SYSCOMMAND, want, 0);
}

// Its picture as it is now, at its own size (`about`: or one a little larger or smaller, cut or drawn out).
bool StageManager::SlidePicture(Slide& s, bool about)
{
    if (s.large)
        return true;
    const auto p = pictures_.find(s.window);
    if (p == pictures_.end() || !p->second.gen || !p->second.picture || !p->second.large || !Fits(*p->second.large, s.from, about) ||
        (about && std::abs(p->second.full.cx - p->second.large->width) > 2)) // (kept smaller: it is not in the screen's px)
        return false;
    const bool came = s.asked && !s.itself && p->second.gen != s.askedGen;
    const ULONGLONG most = s.docked                              ? kDockedOldMs :
                           s.itself                              ? kFreshMs :
                           !about                                ? kPictureNewMs :
                           Fits(*p->second.large, s.from, false) ? kPictureKeptMs :
                                                                   kPictureOldMs;
    if (!came && GetTickCount64() - p->second.seen > most)
        return false;
    s.picture = p->second.picture;
    s.large = p->second.large;
    s.tone = PictureTone(*s.picture);
    s.key = L"stage|w|" + std::to_wstring(reinterpret_cast<uintptr_t>(s.window)) + L"|" + std::to_wstring(p->second.gen);
    s.largeKey = s.key + L"|L";
    return true;
}

// Those told to go set off together, once their pictures are there; one without goes itself.
void StageManager::StartSlides()
{
    const ULONGLONG now = GetTickCount64();
    bool late = false, waits = false;
    for (Slide& s : slides_)
        if (!s.going) {
            if (!s.tried)
                Follow(s); // its frames, while its picture is waited for
            late |= now - s.since >= kPictureWaitMs, waits |= !SlidePicture(s, now - s.since >= kPictureSoonMs);
        }
    if (waits && !late)
        return; // the timer comes again
    KillTimer(surface_.Hwnd(), kSlideTimer);
    std::vector<Slide> without;
    bool any = false;
    for (Slide& s : slides_) {
        if (s.going)
            continue;
        if (!s.large || !IsWindow(s.window) || IsIconic(s.window) || Flying(s.window)) {
            without.push_back(s);
            continue;
        }
        s.going = any = true;
        SetTransitions(s.window, false); // it changes unseen (GlideDone gives them back)
    }
    std::erase_if(slides_, [](const Slide& s) { return !s.going; });
    if (!above_.empty()) // drawn over the others, as they lie over them
        std::ranges::stable_sort(slides_, {}, [this](const Slide& s) { return above_.contains(s.window); });
    for (const Slide& s : without)
        if (IsWindow(s.window) && !IsIconic(s.window) && !Flying(s.window)) {
            Log(L"stage: %p goes without a picture", s.window);
            glide_.To(s.window, s.to, s.ms, s.end);
        }
    if (any)
        Launch();
    else if (slides_.empty())
        LetArea();
    SyncWatchTimer(now);
}

// Minimized already, with no word of it before: its picture as it last was, over where it was.
bool StageManager::SlideGone(HWND h, const RECT& from, const RECT& docked, const RECT& away)
{
    if (!Active() || carrying_ || dragWindow_ || linked_ || !IsWindow(h) || Flying(h) || SlideOf(h))
        return false;
    const RECT screen = MonitorInfo().rcMonitor;
    Slide s;
    s.window = h;
    s.docked = s.itself = s.asked = s.going = s.moving = s.under = s.tried = s.told = true;
    if (!IntersectRect(&s.from, &from, &screen) || !SlidePicture(s))
        return false;
    s.to = away;
    s.since = GetTickCount64();
    Leaves(s, docked);
    slides_.push_back(std::move(s));
    Launch();
    Log(L"stage: %p, docked, was minimized and goes over the edge", h);
    return true;
}

// It is wanted elsewhere: seen again where it is.
void StageManager::StopMove(HWND h)
{
    glide_.Stop(h);
    if (Slide* s = SlideOf(h))
        LetChange(*s);
    if (std::erase_if(slides_, [h](const Slide& s) { return s.window == h; }) > 0 && flight_.Visible())
        flight_.Invalidate();
    glide_.Reveal(h, true);
}

void StageManager::LeaveMove(HWND h)
{
    glide_.Stop(h);
    if (Slide* s = SlideOf(h))
        LetChange(*s);
    std::erase_if(slides_, [h](const Slide& s) { return s.window == h; });
    glide_.RevealDown(h);
}

void StageManager::StopSlides()
{
    for (Slide& s : slides_)
        LetChange(s);
    slides_.clear();
    KillTimer(surface_.Hwnd(), kSlideTimer);
    glide_.RevealAll();
    LetArea();
    TurnLater();
}

// A frame with their pictures was shown: their windows go under them.
void StageManager::SlidesShown()
{
    if (flightUnseen_)
        return; // no window goes before its picture is on the screen
    if (turnLater_) {
        releases_.push_back([this] { TurnLater(); });
        if (!PostMessageW(flight_.Hwnd(), kReleaseMessage, 0, 0))
            RunReleases();
    }
    if (areaRelease_) {
        if (!AreaWaits(GetTickCount64())) {
            releases_.push_back([this] { LetArea(); }); // off any pass over the slides, as LetChange
            if (!PostMessageW(flight_.Hwnd(), kReleaseMessage, 0, 0))
                RunReleases();
        }
        if (!areaAfter_ && AreaFirst())
            return; // then they go
    }
    for (Slide& s : slides_)
        if (s.going && s.drawn && !s.under && (flight_.Seen(s.shown) || s.unseen >= kUnseenMostMs)) {
            s.under = true;
            const bool ordinary = !s.itself && !s.end.maximize && !IsZoomed(s.window);
            if (s.live && ordinary && PutAside(s, s.to, ClockMs()))
                continue; // it needs not be unseen: it goes, and its frames with it
            if (s.live)
                s.live->unzoom = !s.itself;
            s.itself ? glide_.Hide(s.window) : glide_.Under(s.window, s.to, s.end);
        } else if (s.release && s.under && (glide_.Veiled(s.window) || glide_.Unveilable(s.window) || s.held >= kLetMs)) {
            LetChange(s);
        }
}

// What is seen of it is laid out for another size than the window under it has by now: the one does not fade over the other.
bool StageManager::ShowsOld(const Slide& s)
{
    if (s.live ? s.live->good : s.after && s.afterAt >= 0)
        return false;
    const SIZE is = LookSize(s), to = SizeOf(s.to);
    return std::abs(is.cx - to.cx) > 2 || std::abs(is.cy - to.cy) > 2;
}

// How far right in `at` what is `wide` wide begins, where it stays with the right edge; 0: it is laid at the left one.
float StageManager::AcrossOf(const Canvas& c, const Slide& s, const D2D1_RECT_F& at, LONG wide)
{
    return !s.by && StageStaysRight(s.from, s.to) ? std::round((at.right - at.left) * c.scale) - float(wide) : 0.f;
}

// How it was, the same: where its picture does not give way for all of it (`calm`, none then).
float StageManager::AcrossWas(const Canvas& c, const Slide& s, const D2D1_RECT_F& at, const StageCalm*& calm)
{
    const LONG is = LookSize(s).cx, to = s.to.right - s.to.left;
    if (calm && (to > is ? calm->columns.length > 0 : calm->columns.length > is - to))
        return 0;
    const float across = AcrossOf(c, s, at, is);
    if (across != 0)
        calm = nullptr;
    return across;
}

// How a window was, and how it is in its new size, which is seen from the moment it is `there` and covers the other. Where only
// one of them reaches, that one is seen, whole; the plain background only where neither does.
void StageManager::PaintLooks(Canvas& c, const D2D1_RECT_F& at, float corner, const D2D1_COLOR_F& tone, const Look& was, const Look& now, const SIZE& to,
                              bool there, bool loose)
{
    const float wide = (at.right - at.left) * c.scale, tall = (at.bottom - at.top) * c.scale;
    const bool over = there && StageLookOver(now.size, SIZE{LONG(std::lround(wide)), LONG(std::lround(tall))}, to);
    const auto reaches = [&](const SIZE& s) { return float(s.cx) + 1 >= wide && float(s.cy) + 1 >= tall; };
    const bool all = over && reaches(now.size);
    if (loose || !(reaches(was.size) || (there && reaches(now.size))))
        c.Plain(at, corner, tone);
    if (!all) {
        if (there && !over && !reaches(was.size))
            now.draw(1);
        was.draw(1);
    }
    if (over)
        now.draw(1);
}

// One docked at the screen's edge gets narrow and goes. While it does the first, what is in it stays where it is, only the
// side towards the middle of the screen draws in; so it is not taken for one that goes already.
void StageManager::PaintLeaving(Canvas& c, const Slide& s, const D2D1_RECT_F& at)
{
    const DockLeave now = DockLeaveAt(s.from, *s.by, s.to, s.elapsed, s.ms);
    const LONG goes = std::max<LONG>(1, (s.from.right - s.from.left) - (s.by->right - s.by->left));
    const float part = std::clamp(float((s.from.right - s.from.left) - (now.at.right - now.at.left)) / float(goes), 0.f, 1.f);
    const float first = s.large->corner, last = first > 0 ? first : kWindowCorner * PopupScale(MonitorInfo().rcWork), corner = first + (last - first) * part;
    const auto& look = s.narrow ? s.narrow : s.after;
    const bool in = (s.narrow || (s.after && s.afterAt >= 0)) &&
                    float(s.by->right - s.by->left) >= kStageCovers * float(now.at.right - now.at.left); // over the middle of a wide one it is none of it
    c.Plain(at, corner, s.tone);
    if (!in || part < 1)
        c.ImageWithin(s.largeKey, s.large->image, float(kPicturePad), at, corner, 1, float(s.from.left + now.over - now.at.left));
    if (in)
        c.ImageWithin(s.narrow ? s.narrowKey : s.afterKey, look->image, float(kPicturePad), at, corner, 1, float(s.by->left + now.over - now.at.left));
}

// How far what is seen of it reaches.
SIZE StageManager::SeenSize(const Canvas& c, const Slide& s, const StageCalm* calm, const D2D1_RECT_F& at)
{
    const SIZE is = LookSize(s), want{LONG(std::ceil((at.right - at.left) * c.scale)), LONG(std::ceil((at.bottom - at.top) * c.scale))};
    return GivesWay(calm, is, want) ? SIZE{std::max(is.cx, want.cx), std::max(is.cy, want.cy)} : is;
}

void StageManager::PaintSlide(Canvas& c, const Slide& s, const D2D1_RECT_F& at, float opacity)
{
    if (opacity < 0.004f)
        return;
    if (opacity < 1)
        c.BeginLayer(opacity); // as one: the lower ones would show through the upper
    if (s.live) {
        PaintLive(c, s, at);
    } else if (s.by && DockLeaveNarrows(s.from, *s.by, s.to)) {
        PaintLeaving(c, s, at);
    } else {
        const float in = s.after && s.afterAt >= 0 ? float(std::clamp((c.now - s.afterAt) / kAfterMs, 0.0, 1.0)) : 0.f;
        const float corner = s.large->corner + (in > 0 ? (s.after->corner - s.large->corner) * in : 0.f);
        const auto gives = CalmOf(s);
        const StageCalm* calm = gives ? &*gives : nullptr;
        const float across = AcrossWas(c, s, at, calm), acrossNow = s.after ? AcrossOf(c, s, at, s.after->width) : 0.f;
        const Look was{[&](float o) { c.ImageWithin(s.largeKey, s.large->image, float(kPicturePad), at, corner, o, across, calm); }, SeenSize(c, s, calm, at)};
        const StageCalm opens = OpensAt(s);
        const Look now{
            [&](float o) { c.ImageWithin(s.afterKey, s.after->image, float(kPicturePad), at, corner, o, acrossNow, opens.Gives() ? &opens : nullptr); },
            s.after ? SIZE{s.after->width, s.after->height} : SIZE{}};
        PaintLooks(c, at, corner, s.tone, was, now, SizeOf(s.to), s.after && s.afterAt >= 0, false);
    }
    if (opacity < 1)
        c.EndLayer();
}

void StageManager::PaintSlides(Canvas& c)
{
    SetWays();
    bool ended = false;
    for (Slide& s : slides_) {
        if (!s.going)
            continue;
        double step = s.last > 0 ? std::clamp(c.now - s.last, 0.0, StageStepCap()) : 0.0;
        s.last = c.now;
        ++s.frames;
        if (s.spare && !s.large->image.Data() && !c.Cached(s.largeKey))
            s.large = s.spare, s.largeKey = s.spareKey;
        if (!s.tried)
            Follow(s);
        step = SeenStep(s.drawn, s.shown, s.unseen, step);
        if (s.bar && s.moving) // the bar did not wait for its picture
            step = std::clamp(c.now - barAt_ - s.elapsed, step, step * kCatchUp);
        if (!std::exchange(s.drawn, true))
            s.shown = flight_.Presents() + 1; // this frame
        if (!s.release && !s.by && !s.adopts && s.fadeAt < 0 && IsIconic(s.window))
            WentDown(s);
        AskZoom(s);
        s.comes = AreaComes(s, c.now);
        const double sized = s.under && !s.comes ? glide_.SizedFor(s.window) : -1; // -1: not under it yet
        if (RECT is{}; s.itself && !s.by && !s.release && !(s.live && s.live->aside) && sized >= 0 && s.revealed < 0 && SeenFrame(s.window, is) &&
                       !StageNearRect(is, s.to, 2))
            TurnTo(s, is); // it went elsewhere: on to there. (Before it goes beside the screens, where its place says nothing.)
        if (s.live)
            step = StepLive(c, s, step);
        const bool aside = s.live && s.live->aside; // then it is looked after there
        if (s.itself && !s.by && !s.release && (sized >= 0 || aside) && !std::exchange(s.told, true)) {
            s.guess = false;
            PostMessageW(surface_.Hwnd(), kZoomedMessage, 0, 0); // those beside it go, or come, with it
        }
        // One that only grows covers its window from the first frame on: no need to wait until that is unseen.
        const bool grows = !s.itself && !s.by && !s.adopts && !flightUnseen_ && s.to.left <= s.from.left + 1 && s.to.top <= s.from.top + 1 &&
                           s.to.right >= s.from.right - 1 && s.to.bottom >= s.from.bottom - 1;
        s.moving = StageSlideGoes(s.moving, s.release != nullptr, s.waits, sized,
                                  grows || (s.under && (glide_.Veiled(s.window) || glide_.Unveilable(s.window))), s.held);
        if (s.guess && !s.release && s.under && !s.moving && s.held >= kGuessMs) {
            s.guess = false;
            s.moving = true; // nothing changed: there already
            s.elapsed = s.revealed = s.ms;
            s.fadeAt = s.ms + StageGlide::kRevealMs;
            glide_.Reveal(s.window, true);
            std::erase_if(guessMiss_, [](const auto& kv) { return !IsWindow(kv.first); });
            if (narrow_.window == s.window)
                narrow_ = {};
            if (std::vector<POINT>& missed = guessMiss_[s.window]; missed.size() < kMissMost)
                missed.push_back(s.guessAt); // another button of the app's: left alone from now on
        }
        if (s.moving && !(s.adopts && s.fadeAt < 0)) // minimized: it stands until it flies on from there
            s.elapsed += step;
        else
            s.held += step;
        if (s.comes || (s.bar && s.itself && sized < 0 && PatientCallUnderWay()))
            s.notYet += step; // Windows is only being told of the area it is to go into: its own time begins after that
        if (!s.by && !aside && s.revealed < 0 && s.elapsed >= kRevealPart * s.ms && (sized >= kDrawnMs || s.elapsed >= s.ms + kLateMs + s.notYet)) {
            s.revealed = s.elapsed;
            s.fadeAt = std::max(kFadePart * s.ms, s.elapsed + StageGlide::kRevealMs);
            glide_.Reveal(s.window);
        }
        if (sized >= kLookMs && !s.release && !s.live && !(s.by && s.itself) && !std::exchange(s.looked, true)) {
            const auto had = pictures_.find(s.window);
            s.lookGen = had != pictures_.end() ? had->second.gen : 0;
            RequestPicture(s.window, true, kUnseenLook);
        }
        if (s.looked && !s.after)
            if (const auto p = pictures_.find(s.window);
                p != pictures_.end() && p->second.gen != s.lookGen && p->second.large && Fits(*p->second.large, s.to, false)) {
                s.after = p->second.large;
                s.afterKey = L"stage|w|" + std::to_wstring(reinterpret_cast<uintptr_t>(s.window)) + L"|" + std::to_wstring(p->second.gen) + L"|L";
            }
        if (s.after && s.afterAt < 0 && (s.by || NewLookDue(s)))
            s.afterAt = c.now;
        const bool there = IsWindow(s.window) && IsWindowVisible(s.window), down = IsIconic(s.window) && !(s.by && s.itself);
        if (there && !(down && s.adopts)) {
            s.gone = -1;
        } else if (s.gone < 0) {
            s.gone = c.now;
        } else if (s.fadeAt < 0 && c.now - s.gone >= kGoneMs) {
            s.moving = true; // closed: its picture goes softly
            s.fadeAt = s.elapsed;
        }
        // Not before the window is wholly back under it, or it is seen through the picture that it is gone for a frame.
        if (s.revealed >= 0 && s.fadeAt >= s.elapsed && !aside && s.elapsed - s.revealed < kClearMostMs)
            if (const double clear = glide_.ClearFor(s.window); clear < StageGlide::kClearMs)
                s.fadeAt = std::max(s.fadeAt, s.elapsed + StageGlide::kClearMs - std::max(clear, 0.0));
        StepShade(s, step, sized);
        float opacity = s.fadeAt < 0 ? 1.f : 1 - float(std::clamp((s.elapsed - s.fadeAt) / kSlideFadeMs, 0.0, 1.0));
        if (opacity < 1 && s.revealed >= 0 && !s.by && there && !down && !(s.live && s.live->over) && ShowsOld(s))
            opacity = s.elapsed < std::max(s.ms, s.fadeAt + kOldGoesMs) ? 1.f : 0.f;
        const Pose pose = PlacePose(SlideRect(s));
        DrawPicture(c, *s.picture, s.key, pose, opacity, s.shade, false);
        PaintSlide(c, s, pose.rect, opacity);
        if (s.by && s.itself && !s.release && s.revealed < 0 && s.under) {
            s.revealed = s.elapsed;
            glide_.RevealDown(s.window); // as soon as it is minimized
        }
        // Minimized by its button it is to be, its picture goes on (s.by); and one that was only hidden may come back.
        if (opacity <= 0 || (!there && !s.itself) || (down && !s.adopts) || (s.by && s.elapsed >= s.ms)) {
            LetChange(s);
            if (s.live)
                Log(L"stage: %p's way done, %d frames, %d of its own, waited %.0f ms, %.0f ms for the screen, %.0f ms for it, drawn anew after %.0f ms",
                    s.window, s.frames, s.live->frames, s.held, s.unseen, s.live->elastic.lost, s.live->drewAt < 0 ? -1.0 : s.live->drewAt - s.live->askedAt);
            else
                Log(L"stage: %p's picture done, %d frames, waited %.0f ms, %.0f ms for the screen, its new look %s%s", s.window, s.frames, s.held, s.unseen,
                    s.after ? L"came on the way" : L"did not come", glide_.Unveilable(s.window) ? L", seen beneath" : L"");
            if (!s.by)
                glide_.Reveal(s.window);
            else if (!s.itself && sized >= 0) // else it is still on the screen: unseen until it has gone (StageGlide looks after that)
                glide_.Reveal(s.window, true);
            s.window = nullptr;
            ended = true;
        }
    }
    if (ended) {
        std::erase_if(slides_, [](const Slide& s) { return !s.window; });
        if (slides_.empty())
            PostMessageW(surface_.Hwnd(), kGlidedMessage, 0, 0);
    }
    CatchClicks();
}

bool StageManager::AreaUnknown(const Slide& s) const
{
    const RECT work = MonitorInfo().rcWork, ahead = screen_air::Ahead(monitor_, work, GetTickCount64());
    return s.bar && s.itself && IsZoomed(s.window) && !EqualRect(&ahead, &work) &&
           (areaRelease_ || PatientCallUnderWay() || ClockMs() - areaTold_ < kAnswersMs);
}

// Explorer, where it counts the strips, gives the work area they leave in steps, and Windows fits a maximized window into each of
// them. Its picture turned back for those, up to three times, before it went where it was to go.
bool StageManager::AreaComes(Slide& s, double now) const
{
    if (!s.bar || !s.itself || s.by || s.release || s.revealed >= 0 || s.notYet > kComesMostMs || !IsZoomed(s.window))
        return false;
    if (RECT is{}; SeenFrame(s.window, is) && StageNearRect(is, s.to, 2))
        return false;
    if (AreaUnknown(s)) {
        s.knownAt = -1;
        return true;
    }
    if (s.knownAt < 0)
        s.knownAt = now;
    return now - s.knownAt < kFittedMs;
}

// Minimized on its way: what was clicked among the buttons an app draws itself was that one, or it was done from the
// keyboard. One docked at the screen's edge goes back over it, as by any other way; one of the stage is taken into the strip,
// its picture going there from where it is (FlyAdopted). Another one's picture fades.
void StageManager::WentDown(Slide& s)
{
    s.guess = false;
    glide_.RevealDown(s.window);
    const RECT is = SlideRect(s);
    RECT docked{}, away{};
    if (!s.docked || !dockedAway || !dockedAway(s.window, docked, away)) {
        s.adopts = true; // the picture waits where it is, not for long
        if (s.live)
            s.live->over = true;
        if (s.docked || !minimizeToStrip_ || !Active()) {
            s.moving = true;
            s.fadeAt = s.elapsed;
        }
        return;
    }
    Log(L"stage: %p, docked, was minimized on its way", s.window);
    s.live.reset();
    s.from = is;
    s.to = away;
    Leaves(s, docked);
    s.elapsed = 0;
    s.moving = s.itself = true;
}

} // namespace wuyou
