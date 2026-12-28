// Work&Flow's sets laid out: windows brought together stand beside each other (ui/stage_arrange.h), glide to
// their places (the windows themselves: ui/stage_glide.h), close up as one leaves, and go back to the place they
// had once alone again.
//
// They know the borders between them (stageAdjust): one made larger or smaller, the others follow as it goes; one
// dragged over another, the two change places. Off, a window the user moves or sizes is left alone from then on.
#include "ui/stage_manager.h"

#include "clock.h"
#include "log.h"
#include "shell/displays.h"
#include "shell/opened_from.h"
#include "shell/restores_as.h"
#include "shell/screen_air.h"
#include "ui/edge_dock.h"
#include "ui/window_place.h"

#include <algorithm>
#include <cmath>
#include <ranges>

namespace wuyou {

namespace {

constexpr float kTileGap = kScreenAir;       // DIP between windows laid out, as to the screen's edges
constexpr LONG kLaidPx = 6;                  // a window this near its place is where it was laid
constexpr ULONGLONG kWorkedMs = 1500;        // so long after the work area changed, apps put their windows into it
constexpr ULONGLONG kOverMs = 350;           // lying over each other so long: they are parted
constexpr ULONGLONG kPartedMs = 10000;       // apart so long: that counts as settled
constexpr int kPartMost = 3;                 // so often in a row
constexpr LONG kLeastPx = 8;                 // larger than its place by this: the least size it takes
constexpr int kShortTries = 2;               // smaller than its place: put right so often
constexpr LONG kFollowPx = 200;             // let go: the others go so far themselves, without a picture
constexpr int kMoreTries = 4;                // larger, and it has not said that it takes no less
constexpr LONG kSmallestPx = 4;              // as small as its app lets it be, by this
constexpr double kGlideMs = 340;             // to another place on the stage, at normal speed (stageInSpeed)
constexpr double kSettleGlide = 0.6;         // of that: back into its place after the user let go of it
constexpr ULONGLONG kSwapMs = 140;           // held over another window's place: the two change places
constexpr float kCarriedPart = 0.5f;         // a card carried over the stage, against the place it would get
constexpr float kPlaceIcon = 64;             // DIP, in the middle of each place shown while a card is carried
constexpr motion::Spring kPreviewGlide{0.32f, 0.9f};
constexpr double kPreviewInMs = 150, kPreviewOutMs = 240;

bool RestoresMaximized(HWND h, const WINDOWPLACEMENT& wp) { return IsZoomed(h) || restores::Maximized(h, wp); }

// Smaller than its place, not larger (as an app that has a least size is).
bool Short(const RECT& is, const RECT& place)
{
    return is.right - is.left < place.right - place.left - kLaidPx || is.bottom - is.top < place.bottom - place.top - kLaidPx;
}

bool Within(const RECT& r, const RECT& in, LONG by)
{
    return r.left >= in.left - by && r.top >= in.top - by && r.right <= in.right + by && r.bottom <= in.bottom + by;
}

// WINDOWPLACEMENT's coordinates start at the work area's corner, not the screen's.
POINT PlacementOffset(HWND h, const RECT& place)
{
    MONITORINFO mi{sizeof(mi)};
    if ((GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) || !GetMonitorInfoW(MonitorFromRect(&place, MONITOR_DEFAULTTONEAREST), &mi))
        return POINT{};
    return POINT{mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top};
}

} // namespace

bool StageManager::Sizable(HWND h) const { return (GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME) != 0 && !glide_.OneSize(h); }

// Over which window does it lie, its app being on the stage already? Over the app's own there, rather one that is laid out; over
// that at the screen's edge, if it is seen; or over the one whose program started this one to do a part of its work (a messenger's
// viewer, its mini programs). One pinned to the taskbar is an app by itself. Null: over none.
HWND StageManager::BaseOf(const TaskItem& item, HWND window) const
{
    const std::wstring app = AppKeyOf(item.key);
    HWND other = nullptr;
    const std::vector<HWND> stage = WindowsOf(stage_);
    for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
        if (h == window || std::ranges::find(stage, h) == stage.end() || AppKeyOf(KeyOf(h)) != app)
            continue;
        if (!above_.contains(h))
            return h;
        other = other ? other : h;
    }
    if (other)
        return other;
    for (HWND h : dockedOut_)
        if (OnMonitor(h, monitor_) && SameProgramWindow(h, window))
            return h;
    if (item.pinned)
        return nullptr;
    std::vector<HWND> all = stage;
    all.insert(all.end(), dockedOut_.begin(), dockedOut_.end());
    std::erase(all, window);
    return OpenedFrom(window, all);
}

bool StageManager::LiesOn(HWND window, HWND base) const
{
    for (int i = 0; i < 8; ++i) { // one opened out of one that was opened itself
        const auto it = above_.find(window);
        if (it == above_.end())
            return false;
        if (it->second == base)
            return true;
        window = it->second;
    }
    return false;
}

std::vector<HWND> StageManager::Ground(std::vector<HWND> windows) const
{
    if (std::ranges::any_of(windows, [this](HWND h) { return !above_.contains(h); }))
        std::erase_if(windows, [this](HWND h) { return above_.contains(h); });
    return windows;
}

// The window it lay over is closed: it lies over another one of its app, or is a window like any other from now on. So is one
// with nothing else on the stage.
void StageManager::TendAbove()
{
    if (above_.empty())
        return;
    std::erase_if(above_, [](const auto& kv) { return !IsWindow(kv.first); });
    for (auto it = above_.begin(); it != above_.end();) {
        const HWND base = it->second;
        if (IsWindow(base) && (EdgeDocked(base) || unseen_.contains(base) || !KeyOf(base).empty())) {
            ++it;
            continue;
        }
        const std::wstring app = AppKeyOf(KeyOf(it->first));
        const auto next = std::ranges::find_if(items_, [&](const TaskItem& t) {
            return !app.empty() && AppKeyOf(t.key) == app && HasKey(stage_, t.key) && !t.windows.empty() && !above_.contains(t.windows.front());
        });
        if (next == items_.end())
            it = above_.erase(it);
        else
            it->second = next->windows.front(), ++it;
    }
    if (!stage_.empty() && std::ranges::none_of(items_, [this](const TaskItem& t) {
            return HasKey(stage_, t.key) && std::ranges::any_of(t.windows, [this](HWND h) { return !above_.contains(h); });
        }))
        std::erase_if(above_, [this](const auto& kv) { return InStage(kv.first); });
}

// The pictures of windows on their way are drawn over all others. What stands still over the one that moves would be gone from
// sight as long as that takes, and flash up again: then they are drawn right under that. Null: there is none.
HWND StageManager::Overhead() const
{
    if ((above_.empty() && beside_.empty()) || carrying_ || dragWindow_ || (slides_.empty() && flights_.empty()) ||
        std::ranges::any_of(slides_, [](const Slide& s) { return s.docked; }) || std::ranges::any_of(flights_, [](const Flight& f) { return !f.toStrip; }))
        return nullptr;
    HWND last = nullptr;
    for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
        if (!IsWindowVisible(h) || IsIconic(h) || (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST))
            continue;
        if (Flying(h) || std::ranges::any_of(slides_, [h](const Slide& s) { return s.window == h; }))
            break;
        if (above_.contains(h) ? InStage(h) && !parked_.contains(h) : beside_.contains(h))
            last = h;
    }
    return last;
}

// A box of an app that has its window on the stage as well (its sign-in, a splash screen): it lies over that.
bool StageManager::BoxOf(HWND h) const
{
    if (Sizable(h))
        return false;
    const std::wstring app = AppKeyOf(KeyOf(h));
    return std::ranges::any_of(items_, [&](const TaskItem& t) {
        return AppKeyOf(t.key) == app && std::ranges::any_of(t.windows, [&](HWND other) { return other != h && TileUp(other) && Sizable(other); });
    });
}

// The area another one, but not yet for the windows (Refit waits until those on their way are there): what is laid out
// meanwhile goes along with the others then. Laid out in the new one already, it was fitted to it twice, and reached over
// the edge of the screen.
RECT StageManager::ArrangeArea() const
{
    const RECT screen = MonitorInfo().rcMonitor;
    return Active() && !IsRectEmpty(&laidArea_) && EqualRect(&laidScreen_, &screen) ? laidArea_ : FreeArea();
}

RECT StageManager::FreeArea() const
{
    RECT area = freeArea && monitor_ ? freeArea(monitor_) : WorkArea();
    if (IsRectEmpty(&area)) {
        area = WorkArea();
        InflateRect(&area, -Gap(), -Gap());
    }
    if (!autoHide_ && !IsRectEmpty(&rect_)) {
        const RECT band = Band(); // with room of its own to the cards
        if (onRight_)
            area.right = std::max(area.left + 1, std::min(area.right, band.left));
        else
            area.left = std::min(area.right - 1, std::max(area.left, band.right));
    }
    return area;
}

RECT StageManager::PlaceOf(HWND h) const
{
    if (RECT to{}; glide_.Target(h, to))
        return to; // on its way there
    for (const Slide& s : slides_)
        if (s.window == h)
            return s.to;
    if (RECT to{}; glide_.HomeOf(h, to))
        return to; // beside the screens still, or on its way back from there
    if (const auto home = home_.find(h); home != home_.end())
        return home->second;
    if (const auto p = parked_.find(h); p != parked_.end() && !IsRectEmpty(&p->second.frame))
        return p->second.frame;
    for (const Flight& f : flights_)
        if (f.window == h && !f.toStrip && !IsRectEmpty(&f.to))
            return f.to;
    RECT r{};
    if (UpFrame(h, r))
        return r;
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!GetWindowPlacement(h, &wp))
        return r;
    return RestoresMaximized(h, wp) ? ZoomArea() : NormalOf(h, wp);
}

// Its frame as an ordinary window: neither maximized nor minimized.
RECT StageManager::NormalOf(HWND h, const WINDOWPLACEMENT& wp) const
{
    RECT r = wp.rcNormalPosition;
    const POINT off = PlacementOffset(h, r);
    OffsetRect(&r, off.x, off.y);
    const RECT b = OrdinaryBorderOf(h);
    return RECT{r.left - b.left, r.top - b.top, r.right - b.right, r.bottom - b.bottom};
}

RECT StageManager::OwnPlace(HWND window) const
{
    const auto tile = tiles_.find(window);
    const auto own = own_.find(window);
    return tile != tiles_.end() && !tile->second.free && own != own_.end() && !own->second.maximized ? own->second.frame : RECT{};
}

std::wstring StageManager::KeyOf(HWND h) const
{
    for (const TaskItem& t : items_)
        if (std::ranges::find(t.windows, h) != t.windows.end())
            return t.key;
    const auto p = parked_.find(h);
    return p != parked_.end() ? p->second.key : std::wstring{};
}

std::vector<HWND> StageManager::WindowsOf(const Set& keys) const
{
    std::vector<HWND> out;
    for (const TaskItem& t : items_) {
        if (!HasKey(keys, t.key))
            continue;
        for (HWND h : t.windows) {
            if (!IsWindow(h) || !IsWindowVisible(h) || !OnMonitor(h, monitor_))
                continue;
            if (IsIconic(h) ? !parked_.contains(h) && !Flying(h) && !restoring_.contains(h) : Transient(h) || FillsScreen(h))
                continue; // minimized by the user, or over everything
            out.push_back(h);
        }
    }
    return out;
}

// As a window of its own, for one at `place`: that. But an app built on Chromium keeps the size it was left with, also one no
// one gave it: as small as it can be, in the corner of a place once meant for it, is no size to go back to.
RECT StageManager::OwnFrame(HWND h, const RECT& place) const
{
    const SIZE least = LeastOf(h);
    if (least.cx <= 0 || least.cy <= 0 || place.right - place.left > least.cx + kSmallestPx || place.bottom - place.top > least.cy + kSmallestPx ||
        !StageGlide::Chromium(h))
        return place;
    const RECT area = ArrangeArea();
    const LONG w = area.right - area.left, t = area.bottom - area.top;
    const SIZE size{std::min(w, std::max(least.cx, w * 5 / 8)), std::min(t, std::max(least.cy, t * 4 / 5))};
    const POINT at{area.left + (w - size.cx) / 2, area.top + (t - size.cy) / 2};
    return RECT{at.x, at.y, at.x + size.cx, at.y + size.cy};
}

const StageManager::Own* StageManager::OwnOf(HWND h, const RECT& place) const
{
    // The size the set gave it is none of its own, wherever it is now: moved by the user, along with the bars by its app (which
    // keeps the size from before them), or smaller than that. Any other size in another place is one the user gave it.
    const auto given = [&](const RECT& rect, const RECT& slot, const RECT& was) {
        const auto sized = [&](const RECT& r) {
            return std::abs(place.right - place.left - r.right + r.left) <= kLaidPx && std::abs(place.bottom - place.top - r.bottom + r.top) <= kLaidPx;
        };
        return Within(place, slot, kLaidPx) || sized(rect) || sized(was);
    };
    const auto tile = tiles_.find(h);
    if (const auto own = own_.find(h);
        tile != tiles_.end() && own != own_.end() && (!tile->second.free || given(tile->second.rect, tile->second.slot, tile->second.was)))
        return &own->second;
    const auto left = left_.find(h);
    return left != left_.end() && given(left->second.rect, left->second.slot, left->second.was) ? &left->second.own : nullptr;
}

StageTile StageManager::TileFor(HWND h) const
{
    const RECT place = PlaceOf(h);
    const auto tile = tiles_.find(h);
    const Own* own = OwnOf(h, place);
    const bool sized = own && tile != tiles_.end() && tile->second.sized; // by the user: that counts
    const RECT size = sized ? tile->second.slot : own ? own->frame : OwnFrame(h, place);
    StageTile t;
    t.own = SIZE{std::max<LONG>(1, size.right - size.left), std::max<LONG>(1, size.bottom - size.top)};
    t.least = LeastOf(h);
    t.most = glide_.Most(h);
    t.fixed = !Sizable(h);
    return t;
}

std::optional<StageManager::Tiles> StageManager::PlanCloseUp(const std::vector<HWND>& windows) const
{
    std::vector<RECT> slots;
    std::vector<char> fixed;
    for (HWND h : windows) {
        const auto t = tiles_.find(h);
        if (t == tiles_.end() || t->second.free || IsRectEmpty(&t->second.slot))
            return std::nullopt;
        slots.push_back(t->second.slot);
        fixed.push_back(!Sizable(h) || glide_.Most(h).cx > 0);
    }
    const RECT area = ArrangeArea();
    const auto to = StageCloseUp(slots, area, fixed, Gap());
    if (!to)
        return std::nullopt;
    Tiles all, out;
    for (size_t i = 0; i < windows.size(); ++i) {
        all[windows[i]] = Spot{(*to)[i], (*to)[i]};
        if (!EqualRect(&(*to)[i], &slots[i]))
            out[windows[i]] = Spot{StageFit(TileFor(windows[i]), (*to)[i], area), (*to)[i]};
    }
    if (Crowded(all))
        return std::nullopt;
    return out;
}

StageManager::Tiles StageManager::PlanTiles(const std::vector<HWND>& windows, const std::vector<HWND>& held, POINT at) const
{
    const RECT area = ArrangeArea();
    std::vector<StageTile> tiles;
    LONG step = 0;
    for (HWND h : windows) {
        const RECT place = PlaceOf(h);
        StageTile t = TileFor(h);
        if (std::ranges::find(held, h) != held.end()) {
            t.at = POINT{at.x + step, at.y + step};
            ++step; // the windows of one card keep their order
        } else {
            t.at = POINT{(place.left + place.right) / 2, (place.top + place.bottom) / 2};
            if (parked_.contains(h)) // out of the strip: rather on its side
                t.at.x += (onRight_ ? 1 : -1) * (area.right - area.left) / 25;
        }
        tiles.push_back(t);
    }
    const std::vector<RECT> slots = StageSlots(tiles, area, Gap());
    Tiles out;
    for (size_t i = 0; i < slots.size(); ++i)
        out[windows[i]] = Spot{StageFit(tiles[i], slots[i], area), slots[i]};
    return out;
}

LONG StageManager::Gap() const { return LONG(std::lround(kTileGap * PopupScale(WorkArea()))); }

SIZE StageManager::LeastOf(HWND h) const
{
    SIZE least = glide_.Least(h);
    if (const auto seen = least_.find(h); seen != least_.end())
        least.cx = std::max(least.cx, seen->second.cx), least.cy = std::max(least.cy, seen->second.cy);
    return least;
}

StageManager::Tiles StageManager::LayOut(const Set& whole, bool made)
{
    if (!arrange_ || whole.empty() || !Active())
        return {};
    const std::vector<HWND> windows = Ground(WindowsOf(whole));
    if (windows.size() < 2)
        return {};
    Set group;
    for (HWND h : windows)
        group.push_back(KeyOf(h));
    group = Sorted(std::move(group));
    if (!made) {
        // Coming back: as it was. Unless it never was laid out and its windows lie over each other (cards let go
        // over each other in the strip), or it was laid out with a window no longer in it.
        bool same = true, partly = false, cut = false;
        std::vector<RECT> frames;
        for (HWND h : windows) {
            const auto t = tiles_.find(h);
            const bool here = t != tiles_.end() && t->second.group == group;
            same &= here;
            partly |= t != tiles_.end() && !here && !t->second.free;
            const auto times = short_.find(h);
            cut |= here && !t->second.free && Short(t->second.rect, StageFit(TileOf(h), t->second.slot, ArrangeArea())) &&
                   (times == short_.end() || times->second < kShortTries); // it did not take all of its place the last time
            frames.push_back(PlaceOf(h));
        }
        if (!cut && (same || (!partly && !StageOverlap(frames))))
            return {};
    }
    Log(L"stage: %zu windows beside each other", windows.size());
    return PlanTiles(windows, dropped_, droppedAt_);
}

void StageManager::KeepTiles(const Tiles& tiles)
{
    Set group;
    for (const auto& [h, spot] : tiles)
        group.push_back(KeyOf(h));
    group = Sorted(std::move(group));
    for (const auto& [h, spot] : tiles) {
        const RECT place = PlaceOf(h);
        const auto old = tiles_.find(h);
        const Own* known = OwnOf(h, place);
        const bool sized = known && old != tiles_.end() && old->second.sized;
        Own own = known ? *known : Own{};
        if (!known) {
            own.frame = OwnFrame(h, place);
            own.border = OrdinaryBorderOf(h);
            if (WINDOWPLACEMENT wp{sizeof(wp)}; GetWindowPlacement(h, &wp) && RestoresMaximized(h, wp))
                own.maximized = true, own.normal = wp.rcNormalPosition;
        }
        own_[h] = own;
        left_.erase(h);
        Tile tile;
        tile.rect = spot.to;
        tile.slot = spot.slot;
        tile.was = old != tiles_.end() ? old->second.rect : RECT{};
        tile.group = group;
        tile.sized = sized;
        tiles_[h] = tile;
    }
}

void StageManager::PlaceParked(HWND h, const RECT& to, const Own* own)
{
    const auto p = parked_.find(h);
    if (p == parked_.end())
        return;
    p->second.frame = to;
    home_.erase(h);
    const bool maximize = own && own->maximized;
    EnqueueAction({Action::Kind::Place, h, maximize ? own->normal : RECT{}, {}, {}, false, to, maximize});
}

bool StageManager::GoHome(HWND h)
{
    const auto t = tiles_.find(h);
    if (t == tiles_.end())
        return false;
    // Up, and put elsewhere by the user: it stays there, only its own size is kept in mind. Out of the strip it goes home,
    // though it may have been minimized before it was at its place in the set.
    const bool parked = parked_.contains(h), stays = t->second.free && !parked;
    const Own* known = OwnOf(h, PlaceOf(h));
    if (known)
        left_[h] = Left{*known, t->second.rect, t->second.slot, t->second.was};
    const auto left = left_.find(h);
    tiles_.erase(t);
    own_.erase(h);
    if (!known || stays)
        return false;
    const Own own = left->second.own;
    if (parked)
        PlaceParked(h, own.frame, &own);
    else
        MoveTo(h, own.frame, &own);
    return true;
}

void StageManager::MoveTo(HWND h, const RECT& to, const Own* own, double part)
{
    if (!IsWindow(h) || IsIconic(h) || !IsWindowVisible(h) || Flying(h) || IsRectEmpty(&to))
        return;
    const bool maximize = own && own->maximized;
    if (!maximize && !IsZoomed(h) && StageNearRect(PlaceOf(h), to, 1))
        return;
    StageGlide::End end;
    end.maximize = maximize;
    end.border = OrdinaryBorderOf(h);
    if (maximize)
        end.normal = own->normal;
    if (!linked_ && SlideTo(h, to, end, part)) // its picture is over all windows, the one the user holds too
        return;
    glide_.To(h, to, kGlideMs * (inMs_ / kStageInMs) * part, end);
    SyncWatchTimer(GetTickCount64());
}

// All windows are where they go: what each made of its place is looked at.
void StageManager::GlideDone()
{
    for (const auto& [h, frame] : up_)
        SetTransitions(h, !minimizeToStrip_ || !HasPicture(h));
    if (!minimizeToStrip_)
        for (const auto& [h, t] : tiles_)
            if (IsWindow(h) && !parked_.contains(h) && !Flying(h))
                SetTransitions(h, true);
    TendTiles();
    if (areaRelease_ && !AreaWaits(GetTickCount64()))
        LetArea();
    SyncWatchTimer(GetTickCount64());
}

// Its set is not wanted after all (another card picked, the desktop clicked) while it is still on its way: it
// turns round where it is.
bool StageManager::TurnBack(HWND h, const std::wstring& key)
{
    const auto f = std::ranges::find_if(flights_, [h](const Flight& x) { return x.window == h && !x.toStrip; });
    if (f == flights_.end() || (f->up >= 0 && (!f->unseen || f->restored)) || (!f->restored && !f->unseen && !IsIconic(h)))
        return false; // up, or not down yet
    Parked p;
    p.key = key;
    p.seq = ++seq_;
    p.since = GetTickCount64();
    p.frame = f->to;
    parked_[h] = p;
    restoring_.erase(h);
    if (f->restored || f->unseen) // told to come up already: down again after that
        EnqueueAction({Action::Kind::Down, h});
    glide_.RevealDown(h);
    f->unseen = false;
    f->up = -1;
    f->place = f->at;
    f->begun = f->scale;
    f->toStrip = true;
    f->hold = f->down = f->restored = f->activate = false;
    f->elapsed = 0;
    f->batch = 0;
    return true;
}

bool StageManager::Settling() const
{
    const ULONGLONG now = GetTickCount64();
    return (!pending_.empty() && now <= pendingUntil_) || std::ranges::any_of(flights_, [](const Flight& f) { return !f.toStrip; }) ||
           std::ranges::any_of(restoring_, [now](const auto& r) { return IsWindow(r.first) && IsIconic(r.first) && now - r.second <= kSettleMs; });
}

bool StageManager::TileUp(HWND h) const { return !parked_.contains(h) && IsWindowVisible(h) && !IsIconic(h) && InStage(h) && OnMonitor(h, monitor_); }

bool StageManager::TilesOpen() const
{
    return linked_ || std::ranges::any_of(tiles_, [this](const auto& t) { return !t.second.settled && !t.second.free && TileUp(t.first); });
}

// Windows brought together stay together: with too little room for all of them they lie over each other a little, none is
// sent away (one that went by itself was a window lost).
bool StageManager::Crowded(const Tiles& tiles) const
{
    std::vector<StageTile> wants;
    std::vector<RECT> slots;
    for (const auto& [h, spot] : tiles) {
        StageTile t;
        const RECT place = PlaceOf(h);
        t.own = SIZE{place.right - place.left, place.bottom - place.top};
        t.least = LeastOf(h);
        t.fixed = !Sizable(h);
        wants.push_back(t);
        slots.push_back(spot.slot);
    }
    return wants.size() > 1 && StageCrowded(wants, slots);
}

// How long ago the work area changed, in ms. Looked at anew each time: Windows may have been told of it a moment ago.
ULONGLONG StageManager::SinceWorked()
{
    const ULONGLONG now = GetTickCount64();
    if (const RECT work = MonitorInfo().rcWork; !EqualRect(&work, &worked_)) {
        worked_ = work;
        workedAt_ = now;
    }
    return now - workedAt_;
}

void StageManager::TendTiles()
{
    const auto dead = [](const auto& kv) { return !IsWindow(kv.first); };
    std::erase_if(own_, dead);
    std::erase_if(least_, dead);
    std::erase_if(short_, dead);
    std::erase_if(left_, [&](const auto& kv) { // back to its size: any other it gets from now on is its own
        const HWND h = kv.first;
        return dead(kv) || !arrange_ || (TileUp(h) && !Moving(h) && !Flying(h) && StageNearRect(PlaceOf(h), kv.second.own.frame, kLaidPx));
    });
    if (!arrange_) {
        tiles_.clear();
        own_.clear();
    }
    std::erase_if(tiles_, dead);
    if (tiles_.empty() || carrying_ || dragWindow_ || linked_ || ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000))
        return;
    std::vector<HWND> live; // laid out and up on the stage
    Set up;
    for (const auto& [h, t] : tiles_)
        if (TileUp(h))
            live.push_back(h), up.push_back(KeyOf(h));
    // One that is slow to come up keeps none of the others waiting: each that is there is looked at by itself. But they are laid
    // out anew once all are.
    const bool settling = Settling();
    bool again = std::exchange(tightAgain_, false); // one takes more room than it was given
    // A window of the set has gone, or is back (minimized for a while, or slow to come up).
    const bool lost = std::ranges::any_of(live, [&, all = Sorted(up)](HWND h) { return tiles_[h].group != all; });
    for (HWND h : live) {
        Tile& t = tiles_[h];
        if (Moving(h) || Flying(h) || glide_.Veiled(h) || glide_.Away(h))
            continue;
        const RECT is = PlaceOf(h);
        if (const auto least = least_.find(h); least != least_.end() && !IsZoomed(h)) // it can be smaller than was thought
            least->second = SIZE{std::min(least->second.cx, is.right - is.left), std::min(least->second.cy, is.bottom - is.top)};
        if (t.free) { // maximized or full screen for a while, and back in its place
            t.free = !adjust_ || IsZoomed(h) || !StageNearRect(is, t.rect, kLaidPx);
            continue;
        }
        if (IsZoomed(h) || FillsScreen(h)) {
            t.free = true;
        } else if (t.settled) {
            t.free = !StageNearRect(is, t.rect, kLaidPx);
            // Another work area came late, or from elsewhere, and its app put it in there, a border or two off its place
            // (StageGlide::HeedNow): that is no place the user gave it.
            if (t.free && SinceWorked() < kWorkedMs && StageNearRect(is, t.rect, 2 * OrdinaryBorderOf(h).right + 2)) {
                t.free = t.settled = false;
                t.tries = 0;
                MoveTo(h, t.rect, nullptr, kSettleGlide);
            }
        } else if (StageNearRect(is, t.rect, 2)) {
            t.settled = true;
            short_.erase(h);
        } else if (const SIZE to{t.rect.right - t.rect.left, t.rect.bottom - t.rect.top};
                   Short(is, t.rect) ? t.tries < kShortTries : t.tries < kMoreTries && !glide_.Refused(h, to)) { // it only took part of it: put right
            ++t.tries;
            MoveTo(h, t.rect, nullptr, kSettleGlide);
        } else {
            const LONG w = is.right - is.left, tall = is.bottom - is.top;
            SIZE least = LeastOf(h);
            bool more = false;
            // Only ever more, by more than a line of text: an app that sizes itself in steps does not go round in circles.
            const LONG most = 4 * kLeastPx;
            const bool takesNoLess = glide_.Refused(h, to); // else it only did not answer: that says nothing about it
            if (takesNoLess && w > t.rect.right - t.rect.left + kLeastPx && (least.cx == 0 || w > least.cx + most))
                least.cx = w, more = true;
            if (takesNoLess && tall > t.rect.bottom - t.rect.top + kLeastPx && (least.cy == 0 || tall > least.cy + most))
                least.cy = tall, more = true;
            if (more)
                least_[h] = least, again |= !t.sized;
            if (Short(is, t.rect))
                ++short_[h];
            t.rect = is;
            t.settled = true;
        }
        if (t.free && !adjust_)
            own_.erase(h);
    }
    if (!lost && !again)
        return;
    if (settling) {
        tightAgain_ = again;
        return;
    }
    // Who closes up: all but those the user has put elsewhere; with borders that hold (stageAdjust), those too.
    std::vector<HWND> mine;
    for (HWND h : live)
        if (!IsZoomed(h) && !Transient(h) && !FillsScreen(h) && (adjust_ || !tiles_[h].free))
            mine.push_back(h);
    if (live.size() == 1) {
        if (lost)
            GoHome(live.front());
        return;
    }
    if (mine.size() < 2) { // the others lie where the user has them
        for (HWND h : live)
            tiles_[h].group = Sorted(up);
        return;
    }
    for (HWND h : live)
        tiles_[h].group = Sorted(up);
    LayBeside(mine, up, again ? L" (one takes more room)" : L"", lost && !again && mine.size() == live.size());
}

// The windows go beside each other where they are up.
void StageManager::LayBeside(const std::vector<HWND>& windows, const Set& up, PCWSTR why, bool closeUp)
{
    const auto few = closeUp ? PlanCloseUp(windows) : std::nullopt;
    const Tiles tiles = few ? *few : PlanTiles(windows);
    if (Crowded(tiles))
        parted_ = kPartMost; // over each other however they lie: not again and again
    KeepTiles(tiles);
    for (HWND h : windows)
        tiles_[h].group = Sorted(up);
    Log(L"stage: %zu of %zu windows close up%s", tiles.size(), windows.size(), why);
    for (const auto& [h, spot] : tiles)
        MoveTo(h, spot.to);
}

// stageAdjust: no window of the stage lies over another, whatever put it there (an app that sizes or moves its window
// itself, a window it opens over the others, one let go over them). A maximized one is meant to cover the others.
void StageManager::PartWindows()
{
    if (!Active() || !arrange_ || !adjust_ || stage_.size() < 2 || carrying_ || dragWindow_ || linked_ || Settling() || TilesOpen() || !flights_.empty() ||
        ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000))
        return;
    std::vector<HWND> windows;
    std::vector<RECT> frames;
    Set up;
    for (HWND h : Ground(WindowsOf(stage_))) {
        if (!TileUp(h))
            continue;
        if (Moving(h))
            return;
        up.push_back(KeyOf(h));
        if (IsZoomed(h) || BoxOf(h))
            continue;
        windows.push_back(h);
        frames.push_back(PlaceOf(h));
    }
    const ULONGLONG now = GetTickCount64();
    if (windows.size() < 2 || !StageOverlap(frames)) {
        overSince_ = 0;
        if (now - partedAt_ > kPartedMs)
            parted_ = 0;
        return;
    }
    if (overSince_ == 0)
        overSince_ = now;
    // Not while the app is still at it, and not for ever against one that insists on its place.
    if (now - overSince_ < kOverMs || parted_ >= kPartMost)
        return;
    overSince_ = 0;
    partedAt_ = now;
    ++parted_;
    LayBeside(windows, up, L" (they lay over each other)");
}

// ---- the borders between them (stageAdjust) ------------------------------------------------------

// The user takes hold of a window laid out, to size it or to move it.
void StageManager::BeginLink(HWND window)
{
    EndLink(false);
    const auto held = tiles_.find(window);
    if (!Active() || !arrange_ || !adjust_ || held == tiles_.end() || held->second.free || IsZoomed(window) || !TileUp(window) || Flying(window))
        return;
    // Taken again before all was still: they go on from where they are.
    const bool still = !Moving(window);
    StopMove(window); // it is the user's now
    linkFrame_ = PlaceOf(window);
    if (still && held->second.settled && !StageNearRect(linkFrame_, held->second.rect, 4 * kLaidPx))
        return; // the user has it elsewhere
    for (const auto& [h, t] : tiles_)
        if (h != window && !t.free && SlideOf(h) && TileUp(h))
            StopMove(h);
    std::vector<StageGlide::Linked> links{{window, TileOf(window), held->second.slot}};
    for (const auto& [h, t] : tiles_)
        if (h != window && !t.free && TileUp(h) && !IsZoomed(h))
            links.push_back({h, TileOf(h), t.slot});
    if (links.size() < 2)
        return;
    if (!held->second.settled && !StageNearRect(linkFrame_, held->second.rect, 2)) {
        // Taken on its way: its borders are where the user has hold of them now, or the others would not go along.
        std::vector<RECT> slots;
        std::vector<SIZE> least;
        for (const StageGlide::Linked& l : links)
            slots.push_back(l.slot), least.push_back(l.tile.least);
        slots = StageResize(slots, 0, held->second.rect, linkFrame_, least, Gap());
        for (size_t i = 0; i < links.size(); ++i)
            tiles_[links[i].window].slot = links[i].slot = slots[i];
        held->second.rect = linkFrame_;
    }
    linked_ = window;
    linkOver_ = nullptr;
    glide_.Link(std::move(links), 0, linkFrame_, ArrangeArea(), Gap());
    SyncWatchTimer(GetTickCount64());
}

StageTile StageManager::TileOf(HWND h) const
{
    StageTile tile;
    const auto t = tiles_.find(h);
    const auto own = own_.find(h);
    const RECT& size = t != tiles_.end() && t->second.sized ? t->second.slot : own != own_.end() ? own->second.frame : t->second.rect;
    tile.own = SIZE{size.right - size.left, size.bottom - size.top};
    tile.least = LeastOf(h);
    tile.most = glide_.Most(h);
    tile.fixed = !Sizable(h);
    if (tile.fixed)
        tile.own = SIZE{t->second.rect.right - t->second.rect.left, t->second.rect.bottom - t->second.rect.top};
    return tile;
}

// Moved over another's place and held there a moment: that one goes where this one was, at once.
void StageManager::StepLink(POINT p)
{
    if (!linked_)
        return;
    if (!IsWindow(linked_) || IsIconic(linked_) || !tiles_.contains(linked_)) {
        glide_.Unlink();
        linked_ = nullptr;
        return;
    }
    RECT is{};
    if (!UpFrame(linked_, is) || is.right - is.left != linkFrame_.right - linkFrame_.left || is.bottom - is.top != linkFrame_.bottom - linkFrame_.top ||
        EqualRect(&is, &linkFrame_) || dragHover_ >= 0 || dragOut_ || (docking && docking(linked_)))
        return; // sized, or not moved yet, or on its way to the strip, or to the other edge
    HWND over = nullptr;
    for (const auto& [h, t] : tiles_)
        if (h != linked_ && !t.free && TileUp(h) && PtInRect(&t.slot, p))
            over = h;
    const ULONGLONG now = GetTickCount64();
    if (over != linkOver_)
        linkOver_ = over, linkOverSince_ = now;
    if (!over || now - linkOverSince_ < kSwapMs)
        return;
    linkOver_ = nullptr;
    ChangePlaces(linked_, over);
}

void StageManager::ChangePlaces(HWND window, HWND over)
{
    Tile &mine = tiles_[window], &other = tiles_[over];
    std::swap(mine.slot, other.slot);
    mine.sized = other.sized = true; // as the user has them
    mine.rect = StageFit(TileOf(window), mine.slot, ArrangeArea());
    other.rect = StageFit(TileOf(over), other.slot, ArrangeArea());
    other.settled = false;
    other.tries = 0;
    MoveTo(over, other.rect);
}

// Let go: the others are where they followed it to; it goes back into its place if it is out of it.
void StageManager::EndLink(bool keep)
{
    const HWND window = std::exchange(linked_, nullptr);
    if (!window)
        return;
    const bool sized = glide_.Unlink();
    const auto held = tiles_.find(window);
    if (!keep || held == tiles_.end() || !IsWindow(window) || IsIconic(window) || !TileUp(window) || !arrange_ || !adjust_)
        return;
    RECT is{};
    if (!UpFrame(window, is))
        return;
    const bool same = is.right - is.left == linkFrame_.right - linkFrame_.left && is.bottom - is.top == linkFrame_.bottom - linkFrame_.top;
    if (IsZoomed(window) || (!sized && !same)) { // let go at the screen's edge: Windows has placed it
        held->second.free = true;
        return;
    }
    const RECT area = ArrangeArea();
    if (sized) {
        std::vector<HWND> windows{window};
        std::vector<RECT> slots{held->second.slot};
        std::vector<SIZE> least{LeastOf(window)};
        for (const auto& [h, t] : tiles_)
            if (h != window && !t.free && TileUp(h) && !IsZoomed(h))
                windows.push_back(h), slots.push_back(t.slot), least.push_back(LeastOf(h));
        std::vector<char> fixed;
        for (HWND h : windows)
            fixed.push_back(!Sizable(h));
        slots = StageFill(StageResize(slots, 0, linkFrame_, is, least, Gap()), 0, area, fixed, Gap());
        for (size_t i = 0; i < windows.size(); ++i) {
            Tile& t = tiles_[windows[i]];
            if (EqualRect(&t.slot, &slots[i]))
                continue;
            t.slot = slots[i];
            t.sized = true;
        }
        held->second.sized = true;
    }
    for (auto& [h, t] : tiles_) {
        if (t.free || !TileUp(h) || IsZoomed(h))
            continue;
        t.rect = StageFit(TileOf(h), t.slot, area);
        t.settled = false;
        t.tries = 0;
        // They have followed all the way: what is left is a small way of the window itself. With pictures it could not be
        // taken again until those had landed.
        if (StageNearRect(PlaceOf(h), t.rect, kFollowPx)) {
            glide_.To(h, t.rect, kGlideMs * (inMs_ / kStageInMs) * kSettleGlide, {});
        } else {
            MoveTo(h, t.rect, nullptr, kSettleGlide);
        }
    }
    SyncWatchTimer(GetTickCount64());
}

// ---- a card carried over the stage ---------------------------------------------------------------

void StageManager::PlanCarry()
{
    carryPlan_.clear();
    const RECT zone = Zone();
    if (!carrying_ || !arrange_ || dragHover_ >= 0 || PtInRect(&zone, carryAt_) || !StageHasWindows())
        return;
    std::vector<HWND> all = Ground(WindowsOf(stage_));
    const std::vector<HWND> carried = WindowsOf(carryKeys_);
    for (HWND h : carried)
        if (std::ranges::find(all, h) == all.end())
            all.push_back(h);
    carryPlan_ = PlanTiles(all, carried, carryAt_);
}

bool StageManager::Welcome(HWND window, POINT at)
{
    const RECT zone = Zone();
    const bool on = window && Active() && arrange_ && !carrying_ && !linked_ && OnMonitor(window, monitor_) &&
                    MonitorFromPoint(at, MONITOR_DEFAULTTONULL) == monitor_ && !(shown_ && PtInRect(&zone, at)) && !HasKey(stage_, KeyOf(window)) &&
                    Sizable(window) && StageHasWindows();
    if (!on) {
        if (std::exchange(welcomed_, nullptr)) {
            carryPlan_.clear();
            flight_.Invalidate(); // the places go softly
        }
        return false;
    }
    std::vector<HWND> all = Ground(WindowsOf(stage_));
    if (all.empty() || std::ranges::find(all, window) != all.end())
        return false;
    all.push_back(window);
    carryPlan_ = PlanTiles(all, {window}, at);
    if (std::exchange(welcomed_, window) != window) {
        Launch();
        SetWindowPos(flight_.Hwnd(), window, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER); // the user holds it over them
    }
    flight_.Invalidate();
    return true;
}

// Over the stage it is held at half the size of the place it would get, so that the place shows.
SIZE StageManager::CarriedSize(HWND h, float aspect) const
{
    const auto to = carryPlan_.find(h);
    if (to == carryPlan_.end())
        return SIZE{};
    float w = float(to->second.to.right - to->second.to.left) * kCarriedPart, tall = float(to->second.to.bottom - to->second.to.top) * kCarriedPart;
    if (aspect > 0.1f)
        w / tall > aspect ? w = tall* aspect : tall = w / aspect;
    return SIZE{std::max<LONG>(1, LONG(std::lround(w))), std::max<LONG>(1, LONG(std::lround(tall)))};
}

// Whose place it is: the app's icon in its middle, smaller in a narrow place.
void StageManager::PaintPlaceIcon(Canvas& c, HWND window, const D2D1_RECT_F& place, float opacity)
{
    const float side = std::min(kPlaceIcon, std::min(place.right - place.left, place.bottom - place.top) * 0.5f);
    const std::wstring app = AppKeyOf(KeyOf(window));
    if (app.empty() || side < 12)
        return;
    const int px = int(std::lround(kPlaceIcon * c.scale));
    const IconImage icon = tasks_.Icon(app, px);
    if (icon.Empty())
        return;
    const float x = (place.left + place.right) / 2, y = (place.top + place.bottom) / 2;
    c.Image(L"place|" + app + L"|" + std::to_wstring(px), icon, D2D1::RectF(x - side / 2, y - side / 2, x + side / 2, y + side / 2), opacity);
}

void StageManager::PaintPreview(Canvas& c)
{
    const bool on = !carryPlan_.empty();
    // Let go, the places stay a moment and go softly, however long the windows' setting off kept this thread.
    const double step = previewLast_ > 0 ? std::clamp(c.now - previewLast_, 0.0, StageStepCap()) : 0.0;
    previewShown_ = std::clamp(previewShown_ + (on ? step / kPreviewInMs : -step / kPreviewOutMs), 0.0, 1.0);
    const float shown = float(previewShown_ * previewShown_ * (3 - 2 * previewShown_));
    const float dt = previewLast_ > 0 ? float(std::clamp((c.now - previewLast_) / 1000.0, 0.0, 0.05)) : 0.f;
    previewLast_ = c.now;
    if (!on && previewShown_ <= 0) {
        preview_.clear();
        previewLast_ = 0;
        return;
    }
    bool moving = !on || previewShown_ < 1;
    std::erase_if(preview_, [&](const auto& kv) { return on && !carryPlan_.contains(kv.first); });
    for (const auto& [h, spot] : carryPlan_) {
        const D2D1_RECT_F goal = PlacePose(spot.to).rect;
        const float target[4] = {goal.left, goal.top, goal.right, goal.bottom};
        auto [it, fresh] = preview_.try_emplace(h);
        Preview& p = it->second;
        if (fresh) { // out of where its window is; the card's, out of the middle of its place
            p.carried = parked_.contains(h) || h == welcomed_;
            const float cx = (goal.left + goal.right) / 2, cy = (goal.top + goal.bottom) / 2;
            const D2D1_RECT_F at = p.carried ? D2D1::RectF(cx + (goal.left - cx) * 0.9f, cy + (goal.top - cy) * 0.9f, cx + (goal.right - cx) * 0.9f,
                                                           cy + (goal.bottom - cy) * 0.9f) :
                                               PlacePose(PlaceOf(h)).rect;
            p.v[0] = at.left, p.v[1] = at.top, p.v[2] = at.right, p.v[3] = at.bottom;
        }
        for (int i = 0; i < 4; ++i) {
            kPreviewGlide.Step(p.v[i], p.speed[i], target[i], dt);
            if (motion::Spring::AtRest(p.v[i], p.speed[i], target[i], 0.3f))
                p.v[i] = target[i], p.speed[i] = 0;
            else
                moving = true;
        }
    }
    // The stage as it would be: what lies there now steps back into the dark, and every window's place stands on it as a
    // plate with the icon of its app. The one carried has the accent's colour and border, so that its place is seen at once.
    if (on) {
        previewBoard_ = D2D1::RectF(1e9f, 1e9f, -1e9f, -1e9f);
        for (const auto& [h, spot] : carryPlan_) {
            const D2D1_RECT_F to = PlacePose(spot.to).rect;
            previewBoard_ = D2D1::RectF(std::min(previewBoard_.left, to.left), std::min(previewBoard_.top, to.top), std::max(previewBoard_.right, to.right),
                                        std::max(previewBoard_.bottom, to.bottom));
        }
    }
    const D2D1_RECT_F& b = previewBoard_;
    c.Fill(D2D1::RectF(b.left - kTileGap, b.top - kTileGap, b.right + kTileGap, b.bottom + kTileGap), kWindowCorner + kTileGap,
           D2D1::ColorF(0.02f, 0.02f, 0.04f, 0.46f * shown));
    const auto with = [&](D2D1_COLOR_F ink, float a) { return D2D1::ColorF(ink.r, ink.g, ink.b, a * shown); };
    const D2D1_COLOR_F accent = c.theme.accent, white = D2D1::ColorF(1, 1, 1);
    for (const bool carried : {false, true})
        for (const auto& [h, p] : preview_) {
            if (p.carried != carried)
                continue;
            const D2D1_RECT_F r = D2D1::RectF(p.v[0], p.v[1], p.v[2], p.v[3]);
            if (carried) {
                c.Fill(D2D1::RectF(r.left - 5, r.top - 5, r.right + 5, r.bottom + 5), kWindowCorner + 5, with(accent, 0.18f)); // a glow round it
                c.Gradient(r, kWindowCorner, with(accent, 0.42f), with(accent, 0.28f));
                c.Stroke(r, kWindowCorner, with(accent, 1), 3);
            } else {
                c.Gradient(r, kWindowCorner, with(white, 0.20f), with(white, 0.13f));
                c.Stroke(r, kWindowCorner, with(white, 0.34f), 1);
            }
            PaintPlaceIcon(c, h, r, shown);
        }
    if (moving)
        c.Continue();
}

} // namespace wuyou
