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

#include "log.h"
#include "shell/displays.h"
#include "shell/own_app_bars.h"
#include "shell/shell_taskbar.h"
#include "shell/task_model.h"
#include "ui/stage_empty.h"

#include <algorithm>
#include <utility>

namespace wuyou {

namespace {

constexpr ULONGLONG kPictureDockedMs = 700;
constexpr ULONGLONG kFitAgainMs = 700; // after the bars left another area: any window still not in it?
constexpr int kEmptyMost = 3; // an app with nothing to show is left alone after that

} // namespace

bool StageManager::CoverZoom(HWND window, std::function<void()> release, bool guess)
{
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!release || !Active() || !IsWindow(window) || !(GetWindowLongPtrW(window, GWL_STYLE) & WS_MAXIMIZEBOX) || !GetWindowPlacement(window, &wp))
        return false;
    const bool zoomed = IsZoomed(window) != FALSE;
    RECT to = zoomed ? NormalOf(window, wp) : WorkArea();
    if (guess && !SeenFrame(window, to))
        return false;
    // One docked at the screen's edge is none of the stage's, and changes its size as those do.
    const bool docked = GetPropW(window, detail::kDockedMark) != nullptr;
    if (SlideOver(window, to, guess, release, docked)) {
        SlideOf(window)->guess = guess;
        if (!guess)
            Log(L"stage: %p %s under its picture%s", window, zoomed ? L"restored" : L"maximized", docked ? L", docked" : L"");
        return true;
    }
    if (!guess && (docked || InStage(window)) && !Flying(window) && !Moving(window)) {
        Log(L"stage: %p %s with no picture of it as it is", window, zoomed ? L"restored" : L"maximized");
        SetTransitions(window, true); // Windows' own animation; off again with its next picture
    }
    return false;
}

bool StageManager::CoverRefit(std::function<void()> release)
{
    if (!Active() || !release)
        return false;
    HWND front = nullptr;
    for (HWND h = GetTopWindow(nullptr); h && !front; h = GetWindow(h, GW_HWNDNEXT))
        if (InStage(h) && TileUp(h))
            front = h;
    if (Slide* s = front ? SlideOf(front) : nullptr)
        return SlideAgain(*s, release);
    RECT is{};
    return front && IsZoomed(front) && SeenFrame(front, is) && SlideOver(front, is, true, release);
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

void StageManager::Refit(bool now)
{
    if (now)
        fitAt_ = GetTickCount64() + kFitAgainMs;
    const MONITORINFO mi = MonitorInfo();
    const RECT area = ArrangeArea();
    const POINT work{mi.rcWork.left, mi.rcWork.top};
    if (!Active() || IsRectEmpty(&laidArea_) || !EqualRect(&laidScreen_, &mi.rcMonitor)) {
        laidArea_ = nextArea_ = area;
        laidScreen_ = mi.rcMonitor;
        laidWork_ = work;
        return;
    }
    const bool stood = EqualRect(&area, &nextArea_) != FALSE;
    nextArea_ = area;
    if (EqualRect(&area, &laidArea_)) {
        laidWork_ = work;
        return;
    }
    if ((!stood && !now) || carrying_ || dragWindow_ || linked_ || Settling() ||
        ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000 && !now))
        return; // looked at again
    const RECT was = std::exchange(laidArea_, area);
    const POINT corner = std::exchange(laidWork_, work);
    const LONG gap = Gap(), reach = gap + 6;
    const auto alone = [&](HWND h, const RECT& r) { return StageFrameIn(r, was, area, reach, !Sizable(h)); };
    const auto tile = [&](Tile& t) {
        t.slot = StageSlotIn(t.slot, was, area, gap);
        t.rect = StageSlotIn(t.rect, was, area, gap);
        t.settled = false;
        t.tries = 0;
    };
    Log(L"stage: the bar leaves another area, the windows go along (%ld,%ld,%ld,%ld)", area.left, area.top, area.right, area.bottom);
    for (auto& [h, own] : own_) { // where they go back to once alone, too
        own.frame = alone(h, own.frame);
        OffsetRect(&own.normal, corner.x - work.x, corner.y - work.y);
    }
    if (alone_.tile)
        tile(*alone_.tile);
    if (alone_.own) {
        alone_.own->frame = alone(alone_.window, alone_.own->frame);
        OffsetRect(&alone_.own->normal, corner.x - work.x, corner.y - work.y);
    }
    std::vector<HWND> up;
    for (HWND h : WindowsOf(stage_))
        if (TileUp(h) && !IsZoomed(h))
            up.push_back(h);
    std::vector<std::pair<HWND, RECT>> goals;
    for (HWND h : up) {
        const auto t = tiles_.find(h);
        if (t == tiles_.end() || t->second.free) {
            goals.emplace_back(h, alone(h, PlaceOf(h)));
            continue;
        }
        tile(t->second);
        t->second.rect = StageFit(TileOf(h), t->second.slot, area);
        goals.emplace_back(h, t->second.rect);
    }
    for (const auto& [h, to] : goals)
        MoveTo(h, to);
    for (auto& [h, p] : parked_) {
        WINDOWPLACEMENT wp{sizeof(wp)};
        if (!IsWindow(h) || !GetWindowPlacement(h, &wp))
            continue;
        if (IsZoomed(h) || (wp.flags & WPF_RESTORETOMAXIMIZED)) {
            p.frame = WorkArea();
            continue;
        }
        const RECT is = PlaceOf(h);
        const auto t = tiles_.find(h);
        const bool laid = t != tiles_.end() && !t->second.free;
        if (laid) {
            tile(t->second);
            t->second.rect = StageFit(TileOf(h), t->second.slot, area);
        }
        const RECT to = laid ? t->second.rect : alone(h, is);
        if (IsRectEmpty(&is) || EqualRect(&is, &to))
            continue;
        if (IsIconic(h))
            PlaceParked(h, to, nullptr);
        else
            p.frame = to;
    }
}

bool StageManager::Grow(HWND window, const RECT& to)
{
    if (!Active() || carrying_ || !InStage(window) || !TileUp(window) || Flying(window))
        return false;
    if (Moving(window))
        return true; // it joined others: on its way to its place beside them
    RECT at = to;
    Beside(at);
    Log(L"stage: %p undocked, as large as it was", window);
    return SlideTo(window, at, {}, 1.0);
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
    if (carrying_ || dragWindow_ || linked_ || Settling())
        return;
    if (const HWND h = alone_.window; h && TileUp(h) && !IsZoomed(h) && !FillsScreen(h)) {
        if (glide_.Veiled(h) && glide_.SizedFor(h) < 0)
            return; // on its way there
        const Alone was = std::exchange(alone_, {});
        const bool waits = std::ranges::any_of(recent_, [&](const Set& set) { return Sorted(set) == was.others; });
        if (waits && stage_.size() == 1) {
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
        if (grown && stage_.size() > 1) {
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
    for (const std::wstring& k : stage_)
        if (k != key)
            alone.others.push_back(k);
    alone.others = Sorted(std::move(alone.others));
    if (key.empty() || alone.others.empty())
        return;
    if (const auto t = tiles_.find(h); t != tiles_.end())
        alone.tile = t->second;
    if (const auto own = own_.find(h); own != own_.end())
        alone.own = own->second;
    tiles_.erase(h); // the place it had is not one to go back to now
    own_.erase(h);
    Log(L"stage: %p maximized, %zu window(s) beside it wait in the strip", h, alone.others.size());
    alone_ = std::move(alone);
    Stage(Set{key}, false, h, false);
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

} // namespace wuyou
