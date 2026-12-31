// A window of the stage maximized, and made an ordinary one again.
//
// On its way: its picture is over it before the click reaches it, and grows with it (SlideOver). Windows' own animation
// is off for the stage's windows, as they fly to the strip; without this they jumped from one size to the other.
//
// Maximized, it is alone: the windows beside it would only lie unseen under it. They wait on a card in the strip, where
// they can be reached, and come back to their places as it is an ordinary window again.
//
// And windows that come back empty (ui/stage_empty.h): found by their picture, and made to draw themselves.
#include "ui/stage_manager.h"
#include "ui/edge_dock.h"

#include "clock.h"
#include "log.h"
#include "shell/displays.h"
#include "shell/own_app_bars.h"
#include "shell/patient_call.h"
#include "shell/restores_as.h"
#include "shell/screen_air.h"
#include "shell/shell_taskbar.h"
#include "shell/task_model.h"
#include "ui/stage_empty.h"

#include <algorithm>
#include <utility>

namespace wuyou {

namespace {

constexpr ULONGLONG kMisfitMs = 450; // TendZoomed: so long, and no way in sight
constexpr int kMisfitTries = 2;
constexpr ULONGLONG kPictureDockedMs = 700;
constexpr ULONGLONG kFitAgainMs = 700; // after the bars left another area: any window still not in it?
constexpr double kAreaLateMs = 900; // Windows, or Explorer, took that long, or did not answer: each window is looked at again
constexpr ULONGLONG kAreaMostMs = 1200; // the longest Windows waits to know another work area: until those that go along are there
constexpr ULONGLONG kAreaCoverMs = 450;  // one of them is to change itself for it: until their pictures are seen (kPictureWaitMs, and that)
constexpr int kEmptyMost = 3; // an app with nothing to show is left alone after that

} // namespace

bool StageManager::CoverZoom(HWND window, std::function<void()> release, bool guess)
{
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!release || !Active() || !IsWindow(window) || !(GetWindowLongPtrW(window, GWL_STYLE) & WS_MAXIMIZEBOX) || !GetWindowPlacement(window, &wp))
        return false;
    const bool zoomed = IsZoomed(window) != FALSE;
    RECT to = zoomed ? NormalOf(window, wp) : ZoomArea();
    if (Slide* s = SlideOf(window))
        return !guess && SlideBack(*s, to, release); // on its way still
    if (heldMinimize_.window == window)
        return !guess; // clicked again while its picture is taken
    if (guess && !SeenFrame(window, to))
        return false;
    // One docked at the screen's edge is none of the stage's, and changes its size as those do.
    const bool docked = GetPropW(window, detail::kDockedMark) != nullptr;
    POINT at{};
    if (guess && GetCursorPos(&at)) {
        at = POINT{to.right - at.x, at.y - to.top};
        const auto missed = guessMiss_.find(window);
        if (missed != guessMiss_.end() && std::ranges::any_of(missed->second, [&](POINT m) { return StageMissed(m, at, GetDpiForWindow(window)); }))
            return false; // it changed nothing the last time
    }
    if (SlideOver(window, to, guess, release, docked)) {
        Slide& s = *SlideOf(window);
        s.guess = guess;
        s.want = guess ? 0 : zoomed ? SC_RESTORE : SC_MAXIMIZE;
        s.guessAt = at;
        if (docked && !zoomed)
            narrow_ = {window, s.spare ? s.spare : s.large, s.spare ? s.spareKey : s.largeKey};
        if (!guess)
            Log(L"stage: %p %s under its picture%s", window, zoomed ? L"restored" : L"maximized", docked ? L", docked" : L"");
        return true;
    }
    if (guess || !(docked || (InStage(window) && TileUp(window))) || Flying(window) || Moving(window))
        return false;
    if (carrying_ || dragWindow_ || linked_ || glide_.Veiled(window) || glide_.Away(window) || IsHungAppWindow(window)) {
        SetTransitions(window, true); // Windows' own animation; off again with its next picture
        return false;
    }
    // No picture of it as it is (it has just come to this size): one is taken first, it goes a moment later.
    LetMinimize();
    heldMinimize_ = {window, std::move(release), true, docked};
    RequestPicture(window, true);
    SetTimer(surface_.Hwnd(), kHeldTimer, kHeldMs, nullptr);
    return true;
}

void StageManager::LetZoom(Held held)
{
    const HWND h = held.window;
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!IsWindow(h) || IsIconic(h) || !GetWindowPlacement(h, &wp))
        return;
    const bool zoomed = IsZoomed(h) != FALSE;
    if (!SlideOf(h) && SlideOver(h, zoomed ? NormalOf(h, wp) : ZoomArea(), false, held.release, held.docked)) {
        Slide& s = *SlideOf(h);
        s.want = zoomed ? SC_RESTORE : SC_MAXIMIZE;
        if (held.docked && !zoomed)
            narrow_ = {h, s.spare ? s.spare : s.large, s.spare ? s.spareKey : s.largeKey};
        Log(L"stage: %p %s under its picture, just taken", h, zoomed ? L"restored" : L"maximized");
        return;
    }
    Log(L"stage: %p %s with no picture of it as it is", h, zoomed ? L"restored" : L"maximized");
    SetTransitions(h, true);
    held.release();
}

bool StageManager::CoverRefit(std::function<void()> release)
{
    if (!Active() || !release)
        return false;
    HWND front = nullptr;
    for (HWND h = GetTopWindow(nullptr); h && !front; h = GetWindow(h, GW_HWNDNEXT))
        if (InStage(h) && TileUp(h) && (!above_.contains(h) || IsZoomed(h))) // (what lies over it stays as it is)
            front = h;
    if (Slide* s = front ? SlideOf(front) : nullptr; s && Arrived(*s)) {
        // It is there, and Windows is just told so: turned round now, it would be seen in one jump.
        turnLater_ = [first = std::move(turnLater_), then = std::move(release)] {
            if (first)
                first();
            then();
        };
        return true;
    } else if (s) {
        return (s->itself || IsZoomed(front)) && SlideAgain(*s, release);
    }
    RECT is{};
    return front && IsZoomed(front) && SeenFrame(front, is) && SlideOver(front, is, true, release);
}

// It went along with the bars and is where they left it; its window is just to come up there.
bool StageManager::Arrived(const Slide& s) const
{
    return s.bar && s.itself && s.moving && s.live && !s.release && !s.ahead && !s.by && s.revealed < 0 && !IsIconic(s.window) &&
           StageNearRect(SlideRect(s), s.to, 1);
}

void StageManager::TurnLater()
{
    if (!turnLater_ || std::ranges::any_of(slides_, [this](const Slide& s) { return Arrived(s); }))
        return;
    std::function<void()> release = std::exchange(turnLater_, nullptr);
    if (!CoverRefit(release))
        release();
}

// A maximized window was just being fitted as the bars left yet another area: it was looked at while it still had its old
// size, and would keep a wrong one.
void StageManager::FitAgain(ULONGLONG now)
{
    if (fitAt_ == 0 || now < fitAt_)
        return;
    fitAt_ = 0;
    if (g_appBarHost.load())
        RefitMaximized(true);
}

// The windows go first, and Windows learns of the new work area once they are there. The other way round, an app built on
// Chromium had put its window into it before (StageGlide::HeedNow), in one jump, and only what was left to do was a movement.
// And told on their way, all that belongs to it (Explorer answers, every app hears of it, the bars and the desktop lay
// themselves out) took this thread a tenth of a second and more, in which nothing moved.
void StageManager::RefitAhead(std::function<void()> release)
{
    barMs_ = BarMs(laidArea_, FreeArea());
    barAt_ = ClockMs();
    Refit(true, true);
    barMs_ = 0;
    KeepArea(std::move(release));
    if (slides_.empty() || (AreaFirst() && std::ranges::all_of(slides_, [](const Slide& s) { return s.under; })))
        LetArea();
}

void StageManager::KeepArea(std::function<void()> release)
{
    if (areaRelease_) // the bars turned round before
        areaRelease_ = [first = std::move(areaRelease_), then = std::move(release)] {
            first();
            then();
        };
    else
        areaRelease_ = std::move(release);
    areaSince_ = GetTickCount64();
}

// Explorer, asked for the strips, gave the thread that draws no frame for up to a quarter of a second, however patiently it was
// asked: Windows has other things to do in that time than to answer any question of this process's.
void StageManager::AreaAfter(std::function<void()> release)
{
    bool any = false;
    for (Slide& s : slides_)
        if (s.going && s.bar && s.itself && !s.waits && !s.release && !s.by && s.live && !s.live->over && !s.live->aside && s.revealed < 0 &&
            s.live->window->Now() != LiveWindow::State::Failed && IsZoomed(s.window))
            s.ahead = any = true;
    if (!any) {
        release();
        return;
    }
    Refit(true, true);
    KeepArea(std::move(release));
    areaAfter_ = true;
}

// A window that is to change itself, or is made as large as the work area, needs Windows to know that: it waits under its picture.
bool StageManager::AreaFirst() const
{
    return std::ranges::any_of(slides_, [](const Slide& s) { return !s.ahead && (s.itself || s.end.maximize || IsZoomed(s.window)); });
}

// The taskbar goes, or comes: how long that takes (motion::BarSlide).
double StageManager::BarMs(const RECT& had, const RECT& has)
{
    const auto room = [](const RECT& r) { return int64_t(r.right - r.left) * int64_t(r.bottom - r.top); };
    return room(has) < room(had) ? motion::kBarInMs : motion::kBarOutMs;
}

// A maximized window under its picture, the bars having just been told to leave another area: where it will be is known, and
// its picture sets off with the bar. Waited for until Windows had fitted the window, it came a tenth of a second after it.
void StageManager::ZoomedAhead()
{
    const RECT work = ZoomArea();
    for (Slide& s : slides_)
        if (s.ahead && s.live && s.live->landing < 0 && !StageNearRect(s.to, work, 2)) { // the bar turned round on its way
            TurnTo(s, work);
            s.ms = BarMs(s.from, work);
            barAt_ = ClockMs();
            glide_.Home(s.window, work);
        } else if (s.going && s.itself && s.waits && !s.release && !s.by && !s.moving && IsZoomed(s.window) && !StageNearRect(s.from, work, 2)) {
            s.ms = BarMs(s.from, work);
            barAt_ = ClockMs();
            s.to = work;
            s.bar = true;
            s.waits = false;
        }
}

void StageManager::LetArea()
{
    if (!areaRelease_)
        return;
    if (PatientCallUnderWay()) { // from a frame, while Explorer or Windows is told something else: right after that
        releases_.push_back([this] { LetArea(); });
        PostMessageW(flight_.Hwnd(), kReleaseMessage, 0, 0);
        return;
    }
    const auto release = std::exchange(areaRelease_, nullptr);
    areaAfter_ = false;
    const double from = ClockMs();
    Log(L"stage: Windows is told of the work area, %zu on their way", slides_.size());
    release();
    areaTold_ = ClockMs();
    Log(L"stage: Windows told of the work area, in %.0f ms, %zu on their way", areaTold_ - from, slides_.size());
    if (areaTold_ - from >= kAreaLateMs) { // their apps may have put them somewhere by themselves, and nobody saw to it
        for (auto& [h, t] : tiles_)
            if (!t.free)
                t.settled = false, t.tries = 0;
        SyncWatchTimer(GetTickCount64());
    }
    for (const auto& [h, to] : std::exchange(refitParked_, {}))
        if (IsWindow(h) && IsIconic(h) && parked_.contains(h))
            PlaceParked(h, to, nullptr);
}

// Not all of them are there yet; or, where Windows has to know it first, their pictures not over them.
bool StageManager::AreaWaits(ULONGLONG now)
{
    if (!areaRelease_ || now - areaSince_ >= kAreaMostMs)
        return false;
    if (areaAfter_) // or something else was clicked meanwhile, and flies
        return !flights_.empty() || std::ranges::any_of(slides_, [](const Slide& s) { return s.ahead || (!s.bar && s.revealed < 0 && s.want != SC_MAXIMIZE); });
    if (!AreaFirst())
        return !slides_.empty();
    return now - areaSince_ < kAreaCoverMs &&
           std::ranges::any_of(slides_, [this](const Slide& s) { return !s.under && !(s.going && s.drawn && flight_.Seen(s.shown)); });
}

// `ahead`: Windows does not know of the area yet.
void StageManager::Refit(bool now, bool ahead)
{
    if (now) {
        fitAt_ = GetTickCount64() + kFitAgainMs;
        ZoomedAhead();
    }
    const MONITORINFO mi = MonitorInfo();
    const RECT area = FreeArea();
    const RECT comes = screen_air::Ahead(monitor_, mi.rcWork, GetTickCount64());
    const POINT work{comes.left, comes.top};
    if (!Active() || IsRectEmpty(&laidArea_) || !EqualRect(&laidScreen_, &mi.rcMonitor)) {
        laidArea_ = nextArea_ = area;
        laidScreen_ = mi.rcMonitor;
        laidWork_ = work;
        glide_.Within(area);
        return;
    }
    const bool stood = EqualRect(&area, &nextArea_) != FALSE;
    nextArea_ = area;
    if (EqualRect(&area, &laidArea_)) {
        laidWork_ = work;
        return;
    }
    if ((!stood && !now) || carrying_ || dragWindow_ || linked_ || ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000 && !now))
        return; // looked at again
    const RECT was = std::exchange(laidArea_, area);
    const POINT corner = std::exchange(laidWork_, work);
    const LONG gap = Gap(), reach = gap + 6;
    const auto alone = [&](HWND h, const RECT& r) { return StageFrameIn(r, was, area, reach, !Sizable(h)); };
    const auto tile = [&](Tile& t) {
        t.slot = StageSlotIn(t.slot, was, area, gap);
        t.was = std::exchange(t.rect, StageSlotIn(t.rect, was, area, gap));
        t.settled = false;
        t.tries = 0;
    };
    Log(L"stage: the bar leaves another area, the windows go along (%ld,%ld,%ld,%ld)", area.left, area.top, area.right, area.bottom);
    const auto home = [&](HWND h, Own& own) { // where they go back to once alone, too
        own.frame = alone(h, own.frame);
        OffsetRect(&own.normal, corner.x - work.x, corner.y - work.y);
    };
    for (auto& [h, own] : own_)
        home(h, own);
    for (auto& [h, left] : left_) {
        home(h, left.own);
        left.was = std::exchange(left.rect, StageSlotIn(left.rect, was, area, gap));
        left.slot = StageSlotIn(left.slot, was, area, gap);
    }
    if (alone_.tile)
        tile(*alone_.tile);
    if (alone_.own)
        home(alone_.window, *alone_.own);
    glide_.Within(area);
    std::vector<HWND> up; // or on their way there
    for (HWND h : WindowsOf(stage_))
        if (!IsZoomed(h) && (TileUp(h) || ComesUp(h)))
            up.push_back(h);
    std::vector<std::pair<HWND, RECT>> goals;
    for (HWND h : up) {
        const auto t = tiles_.find(h);
        if (t == tiles_.end() || t->second.free) {
            goals.emplace_back(h, alone(h, PlaceOf(h)));
            if (t != tiles_.end())
                tile(t->second); // an app that pulled its window along by itself before: back in its place, it is one of them again
            continue;
        }
        tile(t->second);
        t->second.rect = StageFit(TileOf(h), t->second.slot, area);
        goals.emplace_back(h, t->second.rect);
    }
    for (const auto& [h, to] : goals)
        if (!Redirect(h, to))
            MoveTo(h, to);
    for (auto& [h, p] : parked_) {
        WINDOWPLACEMENT wp{sizeof(wp)};
        if (!IsWindow(h) || !GetWindowPlacement(h, &wp))
            continue;
        if (IsZoomed(h) || restores::Maximized(h, wp)) {
            p.frame = ZoomArea();
            continue;
        }
        const RECT is = PlaceOf(h);
        const auto t = tiles_.find(h);
        const bool laid = t != tiles_.end() && !t->second.free;
        if (t != tiles_.end())
            tile(t->second);
        if (laid) {
            t->second.rect = StageFit(TileOf(h), t->second.slot, area);
        }
        const RECT to = laid ? t->second.rect : alone(h, is);
        if (IsRectEmpty(&is) || EqualRect(&is, &to))
            continue;
        p.frame = to;
        if (IsIconic(h))
            ahead ? refitParked_.emplace_back(h, to), void() : PlaceParked(h, to, nullptr); // Windows counts its place from the work area
    }
}

// Told to come up, and not up yet.
bool StageManager::ComesUp(HWND h) const
{
    if (parked_.contains(h) || !IsIconic(h))
        return false;
    WINDOWPLACEMENT wp{sizeof(wp)};
    return (FlyingFromStrip(h) || restoring_.contains(h)) && GetWindowPlacement(h, &wp) && !restores::Maximized(h, wp);
}

bool StageManager::Grow(HWND window, const RECT& to)
{
    if (!Active() || carrying_ || !InStage(window) || !TileUp(window) || Flying(window))
        return false;
    if (Moving(window))
        return true; // it joined others: on its way to its place beside them
    RECT at = to;
    Beside(at);
    Log(L"stage: %p goes to its new place", window);
    return SlideTo(window, at, {}, 1.0);
}

// Win+Left, Win+Right. Alone, it takes `half`; laid out with others, it changes places with the one on that side.
bool StageManager::ToSide(HWND window, const RECT& half)
{
    if (!Active() || carrying_ || dragWindow_ || linked_ || !InStage(window) || !TileUp(window) || Flying(window))
        return false;
    if (IsZoomed(window) && alone_.window == window && !alone_.others.empty() && !Moving(window)) // they come back as it leaves the whole screen
        return CoverZoom(window, [window] { ShowWindowAsync(window, SW_RESTORE); });
    const RECT work = WorkArea();
    const bool left = half.left + half.right < work.left + work.right;
    if (const auto mine = tiles_.find(window); arrange_ && adjust_ && mine != tiles_.end() && !mine->second.free && !IsZoomed(window)) {
        const RECT slot = mine->second.slot;
        HWND other = nullptr;
        LONG nearest = 0;
        int beside = 0;
        for (const auto& [h, t] : tiles_) {
            if (h == window || t.free || !InStage(h) || !TileUp(h) || IsZoomed(h) || t.group != mine->second.group)
                continue;
            ++beside;
            if (left ? (t.slot.right > slot.left) : (t.slot.left < slot.right))
                continue;
            const LONG far_ = std::abs(t.slot.left - slot.left) + 2 * std::abs(t.slot.top - slot.top);
            if (!other || far_ < nearest)
                other = h, nearest = far_;
        }
        if (other) {
            Log(L"stage: %p changes places with the one on its %s", window, left ? L"left" : L"right");
            ChangePlaces(window, other);
            mine->second.settled = false;
            mine->second.tries = 0;
            MoveTo(window, mine->second.rect);
        }
        if (beside)
            return true; // on that side already: it stays
    }
    RECT at = half;
    Beside(at);
    Log(L"stage: %p goes to its new place", window);
    MoveTo(window, at, nullptr);
    return true;
}

// The picture of a docked window, ahead, as the pointer comes near its buttons.
void StageManager::PictureDocked(HWND window)
{
    const ULONGLONG now = GetTickCount64();
    if (!Active() || !IsWindow(window) || IsIconic(window) || Moving(window) || now - pictures_[window].taken < kPictureDockedMs)
        return;
    pictures_[window].taken = now;
    RequestPicture(window, true);
}

// Watch: has one of the stage's windows been maximized since the last look, or the one alone been restored?
void StageManager::TendAlone()
{
    std::erase_if(tall_, [this](const auto& kv) { return !IsWindow(kv.first) || !TileUp(kv.first); });
    if (alone_.window && !IsWindow(alone_.window))
        alone_ = {};
    if (narrow_.window && !SlideOf(narrow_.window) && !(IsWindow(narrow_.window) && IsZoomed(narrow_.window)))
        narrow_ = {};
    if (carrying_ || dragWindow_ || linked_ || Settling())
        return;
    if (const HWND h = alone_.window; h && TileUp(h) && !IsZoomed(h) && !FillsScreen(h)) {
        if (glide_.Veiled(h) && glide_.SizedFor(h) < 0)
            return; // on its way there
        const Alone was = std::exchange(alone_, {});
        const bool waits = std::ranges::any_of(recent_, [&](const Set& set) { return Sorted(set) == was.others; });
        if (waits && std::ranges::all_of(WindowsOf(stage_), [&](HWND other) { return other == h || above_.contains(other); })) {
            tall_[h] = false;
            BackTogether(was);
            return;
        }
    }
    for (HWND h : WindowsOf(stage_)) {
        if (!TileUp(h))
            continue;
        const bool tall = IsZoomed(h) != FALSE;
        const auto [it, fresh] = tall_.try_emplace(h, tall);
        const bool grown = !fresh && tall && !it->second;
        it->second = tall;
        if (grown && stage_.size() > 1 && !above_.contains(h)) { // (over the others it covers them, and that is all)
            LeaveAlone(h);
            return;
        }
    }
}

void StageManager::LeaveAlone(HWND h)
{
    const std::wstring key = KeyOf(h);
    Alone alone;
    alone.window = h;
    Set stays{key}; // and what lies over it
    for (const HWND other : WindowsOf(stage_))
        if (const auto on = above_.find(other); other != h && on != above_.end() && (LiesOn(other, h) || EdgeDocked(on->second)))
            stays.push_back(KeyOf(other));
    for (const std::wstring& k : stage_)
        if (!HasKey(stays, k))
            alone.others.push_back(k);
    alone.others = Sorted(std::move(alone.others));
    if (key.empty() || alone.others.empty())
        return;
    if (const auto t = tiles_.find(h); t != tiles_.end())
        alone.tile = t->second;
    if (const auto own = own_.find(h); own != own_.end())
        alone.own = own->second;
    if (alone.tile && alone.own)
        left_[h] = Left{*alone.own, alone.tile->rect, alone.tile->slot, alone.tile->was};
    tiles_.erase(h); // the place it had is not one to go back to now
    own_.erase(h);
    Log(L"stage: %p maximized, %zu window(s) beside it wait in the strip", h, alone.others.size());
    alone_ = std::move(alone);
    Stage(stays, false, h, false);
    Rebuild();
}

void StageManager::BackTogether(const Alone& was)
{
    const HWND h = was.window;
    if (was.tile) {
        Tile tile = *was.tile;
        tile.free = tile.settled = false;
        tile.tries = 0;
        tiles_[h] = tile;
    }
    if (was.own)
        own_[h] = *was.own;
    Log(L"stage: %p restored, the windows beside it come back", h);
    const bool keys = GetForegroundWindow() == h;
    Pick(was.others, true, nullptr, nullptr, true);
    if (keys)
        raise_ = h, raiseActivate_ = true;
}

// Its app, or Windows, gave it the size it had in a set while it came back maximized; the button for it then only makes it an
// ordinary window again, and its place stayed wrong. Not one that takes no more (tried twice for each work area).
void StageManager::TendZoomed(ULONGLONG now)
{
    std::erase_if(misfits_, [](const auto& kv) { return !IsWindow(kv.first) || !IsZoomed(kv.first); });
    const MONITORINFO mi = MonitorInfo();
    for (const auto& [h, was] : up_) {
        if (!IsZoomed(h) || parked_.contains(h) || !InStage(h) || !IsWindowVisible(h) || IsIconic(h) || Moving(h) || Flying(h) || glide_.Veiled(h) ||
            glide_.Away(h) || h == dragWindow_ || areaRelease_ || IsHungAppWindow(h))
            continue;
        RECT frame{};
        const RECT border = OrdinaryBorderOf(h);
        if (!UpFrame(h, frame) || StageFillsWork(frame, mi.rcWork, mi.rcMonitor, std::max<LONG>(12, 2 * border.right))) {
            misfits_.erase(h);
            continue;
        }
        Misfit& m = misfits_[h];
        if (!EqualRect(&m.work, &mi.rcWork))
            m = {now, mi.rcWork, 0};
        if (m.tries >= kMisfitTries || now - m.since < kMisfitMs)
            continue;
        ++m.tries;
        m.since = now;
        const RECT& to = mi.rcWork; // as Windows makes it: its border outside
        SetWindowPos(h, nullptr, to.left + border.left, to.top - border.right, to.right - to.left + border.right - border.left,
                     to.bottom - to.top + 2 * border.right, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
        Log(L"stage: %p maximized at %ld x %ld only, put right", h, frame.right - frame.left, frame.bottom - frame.top);
    }
}

void StageManager::LookAgain(ULONGLONG now)
{
    std::erase_if(looks_, [&](const auto& kv) {
        const auto& [h, at] = kv;
        if (!IsWindow(h) || IsIconic(h) || parked_.contains(h) || !InStage(h))
            return true;
        if (now < at || Moving(h) || Flying(h) || glide_.Veiled(h))
            return false;
        pictures_[h].taken = now;
        RequestPicture(h);
        return true;
    });
}

bool StageManager::Empty(const WindowSnapshots::Result& r)
{
    if (parked_.contains(r.window) || !InStage(r.window) || IsIconic(r.window) || !StageGlide::Chromium(r.window))
        return false;
    const bool taken = r.picture.ok && r.large.ok && !r.large.image.Empty();
    if (taken && !StageEmptyPicture(r.large.image.Data(), r.large.image.width, r.large.image.height, size_t(r.large.image.width) * 4)) {
        empty_.erase(r.window);
        return false;
    }
    std::erase_if(empty_, [](const auto& kv) { return !IsWindow(kv.first); });
    int& times = empty_[r.window];
    if (times >= kEmptyMost)
        return false;
    ++times;
    Log(L"stage: %p came back empty, told to draw itself (%d)", r.window, times);
    glide_.Nudge(r.window);
    looks_[r.window] = GetTickCount64() + 2 * kLookMs;
    // The last one with something in it is the better one for its card and its flight.
    return taken && HasPicture(r.window) && heldMinimize_.window != r.window;
}

// Win+D, Win+M: the stage's windows into the strip, on one card. Those of `open` that are looked after so are taken out of it.
void StageManager::SendDown(HWND window, const Own* own)
{
    if (!IsIconic(window)) // the keys go on with the one in front
        ShowWindowAsync(window, GetForegroundWindow() == window ? SW_MINIMIZE : SW_SHOWMINNOACTIVE);
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!own || !GetWindowPlacement(window, &wp))
        return;
    wp.rcNormalPosition = own->maximized ? own->normal : PlacementOf(window, own->frame, OrdinaryBorderOf(window));
    wp.showCmd = SW_SHOWMINNOACTIVE;
    wp.flags = WPF_ASYNCWINDOWPLACEMENT | (own->maximized ? WPF_RESTORETOMAXIMIZED : 0);
    SetWindowPlacement(window, &wp); // told after it was minimized: its app gets the one after the other
}

void StageManager::AllDown(const std::unordered_map<HWND, Own>& homes)
{
    std::unordered_map<HWND, std::wstring> mine;
    for (const TaskItem& t : items_)
        for (HWND h : t.windows)
            mine.emplace(h, t.key);
    for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) { // the one in front first
        if (!mine.contains(h) || !ShouldParkStageWindow(parked_.contains(h), IsWindowVisible(h) != FALSE, IsIconic(h) != FALSE, OnMonitor(h, monitor_),
                                                        Transient(h), FillsScreen(h), IsWindowEnabled(h) != FALSE, IsAuxiliaryUpdaterWindow(h)))
            continue;
        const auto home = homes.find(h);
        const std::optional<Own> own = home != homes.end() ? std::optional(home->second) : std::nullopt;
        const auto minimize = [h, own] { SendDown(h, own ? &*own : nullptr); };
        bringDown ? bringDown(h, minimize) : minimize();
    }
}

void StageManager::TakeMinimized()
{
    if (!minimizeToStrip_ || !Active())
        return;
    const ULONGLONG now = GetTickCount64();
    size_t n = 0;
    for (const TaskItem& t : items_) {
        bool any = false;
        const bool up = std::ranges::any_of(t.windows, [](HWND h) { return IsWindowVisible(h) && !IsIconic(h); });
        for (HWND h : t.windows) {
            if (up || parked_.contains(h) || !IsWindowVisible(h) || !IsIconic(h) || !OnMonitor(h, monitor_) || GetPropW(h, detail::kDockedMark))
                continue;
            parked_[h] = Parked{t.key, ++seq_, now, true, PlaceOf(h)};
            SetTransitions(h, false); // it flies out of its card
            AskKept(h);
            any = true;
        }
        if (any && std::ranges::none_of(recent_, [&](const Set& set) { return HasKey(set, t.key); }))
            recent_.push_back(Set{t.key}), ++n;
    }
    if (n)
        Log(L"stage: %zu minimized before, on cards now", n);
}

bool StageManager::ToDesktop(std::vector<HWND>& open)
{
    if (!Active() || carrying_)
        return false;
    const bool any = StageHasWindows();
    if (any) {
        beforeDesktop_ = stage_;
        pending_.clear();
        Stage(Set{}, false, nullptr, false);
        goneUntil_ = GetTickCount64() + kClearedMs;
        Rebuild();
    }
    std::erase_if(open, [this](HWND h) { return parked_.contains(h); });
    return any;
}

// Win+D once more: back they come.
bool StageManager::FromDesktop()
{
    const Set set = Sorted(std::exchange(beforeDesktop_, Set{}));
    if (!Active() || carrying_ || set.empty() || StageHasWindows())
        return false;
    const auto card = std::ranges::find_if(recent_, [&](const Set& waits) { return Sorted(waits) == set; });
    if (card == recent_.end())
        return false;
    const Set keys = *card;
    Pick(keys, false);
    return true;
}

} // namespace wuyou
