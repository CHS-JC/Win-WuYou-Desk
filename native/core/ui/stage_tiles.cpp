// Stage Manager's sets laid out: windows brought together stand beside each other (ui/stage_arrange.h), glide to
// their places under their pictures, close up as one leaves, and go back to the place they had once alone again.
//
// A window already on the stage moves as one picked in the strip comes: its picture over it, the window down, its
// place changed while no one sees it draw itself, and up again as the picture lands. Moved by the user, it is left
// alone from then on.
#include "ui/stage_manager.h"

#include "clock.h"
#include "log.h"
#include "shell/displays.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <ranges>

namespace wuyou {

namespace {

constexpr float kTileGap = 12;               // DIP between windows laid out, and to the screen's edges
constexpr LONG kLaidPx = 6;                  // a window this near its place is where it was laid
constexpr LONG kLeastPx = 8;                 // larger than its place by this: the least size it takes
constexpr ULONGLONG kTileLookMs = 200;       // a window put right: looked at again after
constexpr float kCarriedPart = 0.5f;         // a card carried over the stage, against the place it would get
constexpr motion::Spring kPreviewGlide{0.32f, 0.9f};

bool RestoresMaximized(HWND h, const WINDOWPLACEMENT& wp) { return IsZoomed(h) || (IsIconic(h) && (wp.flags & WPF_RESTORETOMAXIMIZED)); }

LONG Border(HWND h)
{
    if (!(GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME))
        return 0;
    const UINT dpi = GetDpiForWindow(h);
    return GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
}

// WINDOWPLACEMENT's coordinates start at the work area's corner, not the screen's.
POINT PlacementOffset(HWND h, const RECT& place)
{
    MONITORINFO mi{sizeof(mi)};
    if ((GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) || !GetMonitorInfoW(MonitorFromRect(&place, MONITOR_DEFAULTTONEAREST), &mi))
        return POINT{};
    return POINT{mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top};
}

HWND ForegroundRoot()
{
    HWND fg = GetForegroundWindow();
    return fg ? GetAncestor(fg, GA_ROOTOWNER) : nullptr;
}

} // namespace

bool StageManager::Sizable(HWND h) { return (GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME) != 0; }

RECT StageManager::ArrangeArea() const
{
    RECT area = freeArea && monitor_ ? freeArea(monitor_) : WorkArea();
    if (IsRectEmpty(&area))
        area = WorkArea();
    const LONG gap = LONG(std::lround(kTileGap * PopupScale(WorkArea())));
    InflateRect(&area, -gap, -gap);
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
    if (const auto m = moves_.find(h); m != moves_.end())
        return m->second.to; // on its way there
    if (const auto home = home_.find(h); home != home_.end())
        return home->second;
    if (const auto p = parked_.find(h); p != parked_.end() && !IsRectEmpty(&p->second.frame))
        return p->second.frame;
    for (const Flight& f : flights_)
        if (f.window == h && !f.toStrip && !IsRectEmpty(&f.to))
            return f.to;
    RECT r{};
    if (!IsIconic(h)) {
        if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))))
            GetWindowRect(h, &r);
        return r;
    }
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!GetWindowPlacement(h, &wp))
        return r;
    if (wp.flags & WPF_RESTORETOMAXIMIZED)
        return WorkArea();
    r = wp.rcNormalPosition;
    const POINT off = PlacementOffset(h, r);
    OffsetRect(&r, off.x, off.y);
    const LONG b = Border(h);
    return RECT{r.left + b, r.top, r.right - b, r.bottom - b};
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

StageManager::Tiles StageManager::PlanTiles(const std::vector<HWND>& windows, const std::vector<HWND>& held, POINT at) const
{
    const RECT area = ArrangeArea();
    const float s = PopupScale(WorkArea());
    std::vector<StageTile> tiles;
    LONG step = 0;
    for (HWND h : windows) {
        const RECT place = PlaceOf(h);
        const auto tile = tiles_.find(h);
        const auto own = own_.find(h);
        const RECT& size = tile != tiles_.end() && !tile->second.free && own != own_.end() ? own->second.frame : place;
        StageTile t;
        t.own = SIZE{std::max<LONG>(1, size.right - size.left), std::max<LONG>(1, size.bottom - size.top)};
        if (const auto least = least_.find(h); least != least_.end())
            t.least = least->second;
        t.fixed = !Sizable(h);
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
    const std::vector<RECT> places = StageArrange(tiles, area, LONG(std::lround(kTileGap * s)));
    Tiles out;
    for (size_t i = 0; i < places.size(); ++i)
        out[windows[i]] = places[i];
    return out;
}

StageManager::Tiles StageManager::LayOut(const Set& whole, bool made)
{
    if (!arrange_ || whole.empty() || !Active())
        return {};
    const std::vector<HWND> windows = WindowsOf(whole);
    if (windows.size() < 2)
        return {};
    Set group;
    for (HWND h : windows)
        group.push_back(KeyOf(h));
    group = Sorted(std::move(group));
    if (made) {
        std::erase(asIs_, group);
    } else {
        // Coming back: as it was. Unless it never was laid out and its windows lie over each other (cards let go
        // over each other in the strip), or it was laid out with a window no longer in it.
        if (std::ranges::find(asIs_, group) != asIs_.end())
            return {};
        bool same = true, partly = false;
        std::vector<RECT> frames;
        for (HWND h : windows) {
            const auto t = tiles_.find(h);
            const bool here = t != tiles_.end() && t->second.group == group;
            same &= here;
            partly |= t != tiles_.end() && !here && !t->second.free;
            frames.push_back(PlaceOf(h));
        }
        if (same || (!partly && !StageOverlap(frames)))
            return {};
    }
    Log(L"stage: %zu windows beside each other", windows.size());
    return PlanTiles(windows, dropped_, droppedAt_);
}

void StageManager::KeepTiles(const Tiles& tiles)
{
    Set group;
    for (const auto& [h, rect] : tiles)
        group.push_back(KeyOf(h));
    group = Sorted(std::move(group));
    for (const auto& [h, rect] : tiles) {
        const RECT place = PlaceOf(h);
        const auto old = tiles_.find(h);
        const bool laid = old != tiles_.end() && !old->second.free && own_.contains(h) && StageNearRect(place, old->second.rect, kLaidPx);
        if (!laid) {
            Own own;
            own.frame = place;
            if (WINDOWPLACEMENT wp{sizeof(wp)}; GetWindowPlacement(h, &wp) && RestoresMaximized(h, wp))
                own.maximized = true, own.normal = wp.rcNormalPosition;
            own_[h] = own;
        }
        tiles_[h] = Tile{rect, group};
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
    const bool free = t->second.free;
    tiles_.erase(t);
    const auto it = own_.find(h);
    if (it == own_.end())
        return false;
    const Own own = it->second;
    own_.erase(it);
    if (free)
        return false;
    if (parked_.contains(h))
        PlaceParked(h, own.frame, &own);
    else
        MoveTo(h, own.frame, &own, false);
    return true;
}

void StageManager::MoveTo(HWND h, const RECT& to, const Own* own, bool activate)
{
    if (!IsWindow(h) || IsIconic(h) || !IsWindowVisible(h) || !IsWindowEnabled(h) || Flying(h) || IsRectEmpty(&to))
        return;
    const bool maximize = own && own->maximized;
    if (!maximize && !IsZoomed(h) && StageNearRect(PlaceOf(h), to, 2))
        return;
    Move m;
    m.to = to;
    if (own)
        m.own = *own, m.home = true;
    m.activate = activate || ForegroundRoot() == h; // it goes down on its way: in front again after
    m.since = GetTickCount64();
    m.batch = batch_;
    moves_[h] = m;
    const auto p = pictures_.find(h);
    if (p != pictures_.end() && p->second.picture && p->second.picture->ok && m.since - p->second.taken < kFreshMs && FlyMove(h))
        return;
    RequestPicture(h, true); // PictureTaken: off then; or at once, without one, after kDownMs
    SetTimer(surface_.Hwnd(), kDownTimer, kDownMs, nullptr);
    SyncWatchTimer(m.since);
}

bool StageManager::FlyMove(HWND h)
{
    const auto m = moves_.find(h);
    if (m == moves_.end() || Flying(h) || !IsWindow(h) || IsIconic(h))
        return false;
    RECT frame{};
    std::wstring key;
    auto picture = CoverPicture(h, frame, key);
    if (!picture)
        return false;
    SetTransitions(h, false);
    Flight f;
    f.window = h;
    f.picture = picture;
    f.key = key;
    f.toStrip = false;
    f.move = f.hold = f.down = true;
    f.from = f.at = PlacePose(frame);
    f.place = PlacePose(m->second.to);
    f.to = m->second.to;
    f.activate = m->second.activate;
    f.batch = m->second.batch;
    f.since = GetTickCount64();
    SetLarge(f);
    flights_.insert(flights_.begin(), std::move(f)); // under those coming out of the strip
    Launch();
    return true;
}

void StageManager::MoveNow(HWND h)
{
    const auto it = moves_.find(h);
    if (it == moves_.end())
        return;
    const Move m = it->second;
    moves_.erase(it);
    const bool maximize = m.home && m.own.maximized;
    EnqueueAction({Action::Kind::Place, h, maximize ? m.own.normal : RECT{}, {}, {}, false, m.to, maximize});
    if (m.activate)
        EnqueueAction({Action::Kind::Activate, h});
}

// Its set is not wanted after all (another card picked, the desktop clicked) while it is still on its way: it
// turns round where it is.
bool StageManager::TurnBack(HWND h, const std::wstring& key)
{
    const auto f = std::ranges::find_if(flights_, [h](const Flight& x) { return x.window == h && !x.toStrip; });
    if (f == flights_.end() || f->up >= 0 || (!f->restored && !IsIconic(h)))
        return false; // up, or not down yet
    const auto moving = moves_.find(h);
    const Own* own = moving != moves_.end() && moving->second.home ? &moving->second.own : nullptr;
    Parked p;
    p.key = key;
    p.seq = ++seq_;
    p.since = GetTickCount64();
    p.frame = f->to;
    parked_[h] = p;
    restoring_.erase(h);
    if (f->restored) // told to come up already: down again after that
        EnqueueAction({Action::Kind::Down, h});
    if (f->move && !f->placed)
        PlaceParked(h, f->to, own);
    f->place = f->at;
    f->toStrip = true;
    f->move = f->hold = f->down = f->restored = f->activate = false;
    f->elapsed = 0;
    f->batch = 0;
    return true;
}

bool StageManager::Settling() const
{
    const ULONGLONG now = GetTickCount64();
    return !moves_.empty() || (!pending_.empty() && now <= pendingUntil_) || std::ranges::any_of(flights_, [](const Flight& f) { return !f.toStrip; }) ||
           std::ranges::any_of(restoring_, [now](const auto& r) { return IsWindow(r.first) && IsIconic(r.first) && now - r.second <= kSettleMs; });
}

bool StageManager::TilesOpen() const
{
    return std::ranges::any_of(tiles_, [this](const auto& t) {
        return !t.second.settled && !t.second.free && !parked_.contains(t.first) && IsWindowVisible(t.first) && !IsIconic(t.first) && InStage(t.first) &&
               OnMonitor(t.first, monitor_);
    });
}

void StageManager::TendTiles()
{
    const auto dead = [](const auto& kv) { return !IsWindow(kv.first); };
    std::erase_if(own_, dead);
    std::erase_if(least_, dead);
    std::erase_if(moves_, dead);
    if (!arrange_) {
        tiles_.clear();
        own_.clear();
    }
    std::erase_if(tiles_, dead);
    if (tiles_.empty() || carrying_ || dragWindow_ || Settling() || ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000))
        return;
    const ULONGLONG now = GetTickCount64();
    std::vector<HWND> live; // laid out and up on the stage
    bool again = false;     // one takes more room than it was given
    for (auto& [h, t] : tiles_) {
        if (parked_.contains(h) || !IsWindowVisible(h) || IsIconic(h) || !InStage(h) || !OnMonitor(h, monitor_))
            continue;
        live.push_back(h);
        if (t.free || now < t.look)
            continue;
        const RECT is = PlaceOf(h);
        if (IsZoomed(h)) {
            t.free = true;
        } else if (t.settled) {
            t.free = !StageNearRect(is, t.rect, kLaidPx);
        } else if (StageNearRect(is, t.rect, 2)) {
            t.settled = true;
        } else if (t.tries++ == 0) { // its frame is other than most windows', or it only took part of it: put right once
            EnqueueAction({Action::Kind::Place, h, {}, {}, {}, false, t.rect});
            t.look = now + kTileLookMs;
        } else {
            const LONG w = is.right - is.left, tall = is.bottom - is.top;
            SIZE least = least_.contains(h) ? least_[h] : SIZE{};
            bool more = false;
            // Only ever more, by more than a line of text: an app that sizes itself in steps does not go round in circles.
            const LONG most = 4 * kLeastPx;
            if (w > t.rect.right - t.rect.left + kLeastPx && (least.cx == 0 || w > least.cx + most))
                least.cx = w, more = true;
            if (tall > t.rect.bottom - t.rect.top + kLeastPx && (least.cy == 0 || tall > least.cy + most))
                least.cy = tall, more = true;
            if (more)
                least_[h] = least, again = true;
            t.rect = is;
            t.settled = true;
        }
        if (t.free)
            own_.erase(h);
    }
    if (std::ranges::any_of(live, [&](HWND h) { return now < tiles_[h].look; }))
        return;
    Set up;
    for (HWND h : live)
        up.push_back(KeyOf(h));
    std::vector<HWND> mine;
    bool lost = false;
    for (HWND h : live) {
        const Tile& t = tiles_[h];
        if (t.free)
            continue;
        mine.push_back(h);
        lost |= std::ranges::any_of(t.group, [&](const std::wstring& k) { return !HasKey(up, k); });
    }
    if (mine.empty() || (!lost && !again))
        return;
    ++batch_;
    if (mine.size() == 1) {
        if (lost)
            GoHome(mine.front());
        return;
    }
    const Tiles tiles = PlanTiles(mine);
    KeepTiles(tiles);
    Log(L"stage: %zu windows close up%s", mine.size(), again ? L" (one takes more room)" : L"");
    for (const auto& [h, to] : tiles)
        MoveTo(h, to, nullptr, false);
}

// ---- a card carried over the stage ---------------------------------------------------------------

void StageManager::PlanCarry()
{
    carryPlan_.clear();
    const RECT zone = Zone();
    if (!carrying_ || !arrange_ || dragHover_ >= 0 || PtInRect(&zone, carryAt_) || !StageHasWindows())
        return;
    Set whole = stage_;
    for (const std::wstring& k : carryKeys_)
        if (!HasKey(whole, k))
            whole.push_back(k);
    carryPlan_ = PlanTiles(WindowsOf(whole), WindowsOf(carryKeys_), carryAt_);
}

// Over the stage it is held at half the size of the place it would get, so that the place shows.
SIZE StageManager::CarriedSize(HWND h, float aspect) const
{
    const auto to = carryPlan_.find(h);
    if (to == carryPlan_.end())
        return SIZE{};
    float w = float(to->second.right - to->second.left) * kCarriedPart, tall = float(to->second.bottom - to->second.top) * kCarriedPart;
    if (aspect > 0.1f)
        w / tall > aspect ? w = tall* aspect : tall = w / aspect;
    return SIZE{std::max<LONG>(1, LONG(std::lround(w))), std::max<LONG>(1, LONG(std::lround(tall)))};
}

void StageManager::PaintPreview(Canvas& c)
{
    const bool on = !carryPlan_.empty();
    const float shown = previewShown_.Step(on, c.now);
    const float dt = previewLast_ > 0 ? float(std::clamp((c.now - previewLast_) / 1000.0, 0.0, 0.05)) : 0.f;
    previewLast_ = c.now;
    if (!on && shown <= 0.01f) {
        preview_.clear();
        previewLast_ = 0;
        return;
    }
    bool moving = previewShown_.moving;
    std::erase_if(preview_, [&](const auto& kv) { return on && !carryPlan_.contains(kv.first); });
    for (const auto& [h, to] : carryPlan_) {
        const D2D1_RECT_F goal = PlacePose(to).rect;
        const float target[4] = {goal.left, goal.top, goal.right, goal.bottom};
        auto [it, fresh] = preview_.try_emplace(h);
        Preview& p = it->second;
        if (fresh) { // out of where its window is; the card's, out of the middle of its place
            p.carried = parked_.contains(h);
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
    const D2D1_COLOR_F& a = c.theme.accent;
    for (const bool carried : {false, true})
        for (const auto& [h, p] : preview_) {
            if (p.carried != carried)
                continue;
            const D2D1_RECT_F r = D2D1::RectF(p.v[0], p.v[1], p.v[2], p.v[3]);
            if (carried) {
                c.Fill(r, 12, D2D1::ColorF(a.r, a.g, a.b, 0.20f * shown));
                c.Stroke(r, 12, D2D1::ColorF(a.r, a.g, a.b, 0.90f * shown), 2.5f);
            } else {
                c.Fill(r, 12, D2D1::ColorF(0, 0, 0, 0.16f * shown));
                c.Stroke(r, 12, D2D1::ColorF(1, 1, 1, 0.45f * shown), 1.5f);
            }
        }
    if (moving)
        c.Continue();
}

} // namespace wuyou
