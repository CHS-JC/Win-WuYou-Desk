// Work&Flow window lifecycle: staging, minimizing/adopting, picture capture, cache pruning, and beside-strip placement.
#include "ui/stage_manager.h"
#include "shell/stage_veil.h"
#include "ui/stage_empty.h"

#include "clock.h"
#include "log.h"
#include "performance.h"
#include "shell/displays.h"
#include "shell/process_integrity.h"
#include "shell/restores_as.h"
#include "shell/task_rules.h"
#include "win32_path.h"

#include <dwmapi.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <functional>
#include <ranges>
#include <unordered_map>
#include <unordered_set>

namespace wuyou {

namespace {

constexpr ULONGLONG kTogetherMs = 250; // minimized one after the other so quickly: all at once
constexpr ULONGLONG kSameMs = 250;        // an older picture may show something else than the window does by now
constexpr UINT kSoonBarMs = 2500;         // AreaSoon: what the windows show is kept at hand so long
constexpr ULONGLONG kSoonOldMs = 350;     // AreaSoon: a picture so old is taken anew
constexpr ULONGLONG kPictureEachMs = 350; // PictureStage: from one window to the next

void PruneStringSet(std::unordered_set<std::wstring>& issued, const std::unordered_set<std::wstring>& live,
                    const std::function<void(const std::wstring&)>& forget)
{
    for (auto it = issued.begin(); it != issued.end();) {
        if (live.contains(*it)) {
            ++it;
        } else {
            forget(*it);
            it = issued.erase(it);
        }
    }
}

} // namespace

bool StageManager::IsAuxiliaryUpdaterWindow(HWND w)
{
    if (!w)
        return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    const std::wstring exe = ProcessImagePath(pid);
    return !exe.empty() && IsStageUpdaterStem(FileStem(NormalizePathLower(exe)));
}

// A window that belongs to the work of another one: that stays as it is, and this over it (IsStageBox, IsFileJobWindow). Once
// told, always, whatever becomes of the other; and none that has a place on the stage or a card already.
bool StageManager::BoxBeside(HWND h, const TaskItem& app)
{
    if (beside_.contains(h))
        return true;
    const std::wstring key = WindowKey(app.key, h);
    if (HasKey(stage_, key) || parked_.contains(h) || std::ranges::any_of(recent_, [&](const Set& set) { return HasKey(set, key); }))
        return false;
    const LONG_PTR style = GetWindowLongPtrW(h, GWL_STYLE);
    const bool own = std::ranges::any_of(app.windows, [h](HWND other) { return other != h && (GetWindowLongPtrW(other, GWL_STYLE) & WS_THICKFRAME); });
    bool is = IsStageBox(style, own);
    if (!is) {
        wchar_t cls[64] = {};
        GetClassNameW(h, cls, 64);
        if (wcscmp(cls, L"OperationStatusWindow") == 0 || wcscmp(cls, L"#32770") == 0) {
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            is = IsFileJobWindow(cls, FileStem(NormalizePathLower(ProcessImagePath(pid))), style);
        }
    }
    if (is) {
        beside_.insert(h);
        Log(L"stage: %p belongs to the work of another window, which stays as it is", h);
    }
    return is;
}

void StageManager::CollectEntryIconKeys(const std::vector<std::wstring>& keys, int iconPx, size_t maxIcons, std::unordered_set<std::wstring>& out)
{
    const std::wstring pxSuffix = L"|" + std::to_wstring(iconPx);
    size_t count = 0;
    std::unordered_set<std::wstring> seen;
    for (const std::wstring& k : keys) {
        const std::wstring app = AppKeyOf(k);
        if (!seen.insert(app).second)
            continue;
        out.insert(L"stage|" + app + pxSuffix);
        if (++count >= maxIcons)
            break;
    }
}

int StageManager::NearestWindowDepth(const std::unordered_map<HWND, int>& depth, const std::unordered_map<HWND, Parked>& parked, const Set& set)
{
    int best = INT_MAX;
    for (const auto& [h, p] : parked) {
        if (HasKey(set, p.key)) {
            if (auto d = depth.find(h); d != depth.end())
                best = std::min(best, d->second);
        }
    }
    return best;
}

// Not a window to stage: a layer over everything (a screenshot's selection, an overlay), topmost
// without a title bar, or one covering the whole screen. It neither takes the stage, nor is put
// away, nor is moved beside the strip; covering the screen, it sends the strip away instead.
bool StageManager::Transient(HWND h)
{
    const LONG_PTR style = GetWindowLongPtrW(h, GWL_STYLE), ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if ((ex & WS_EX_TOPMOST) && (style & WS_CAPTION) != WS_CAPTION)
        return true;
    MONITORINFO mi{sizeof(mi)};
    RECT r{};
    return !IsZoomed(h) && GetWindowRect(h, &r) && GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi) && r.left <= mi.rcMonitor.left &&
           r.top <= mi.rcMonitor.top && r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom;
}

void StageManager::SetTransitions(HWND h, bool on)
{
    BOOL off = on ? FALSE : TRUE;
    DwmSetWindowAttribute(h, DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof(off));
}

// Each window has a key of its own (its app's card stacks them): its app's key and itself ('|' is in neither an
// app's path nor its AUMID).
std::wstring StageManager::WindowKey(const std::wstring& app, HWND h)
{
    wchar_t hex[24];
    swprintf_s(hex, L"|%llx", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(h)));
    return app + hex;
}

std::wstring StageManager::AppKeyOf(const std::wstring& key)
{
    const size_t bar = key.rfind(L'|');
    return bar == std::wstring::npos ? key : key.substr(0, bar);
}

bool StageManager::HasKey(const Set& set, const std::wstring& key) { return std::ranges::find(set, key) != set.end(); }

void StageManager::ActionWorker()
{
    for (;;) {
        Action a;
        {
            std::unique_lock lk(actionLock_);
            actionCv_.wait(lk, [this] { return actionStop_ || !actions_.empty(); });
            if (actionStop_)
                return;
            a = actions_.front();
            actions_.pop_front();
        }
        if (!IsWindow(a.window))
            continue;
        if (a.kind == Action::Kind::Activate || a.kind == Action::Kind::ShowQuietly) {
            const bool down = glide_.GoingDown(a.window); // not yet, and then it would be the last word
            if (IsIconic(a.window) || down)
                glide_.Told(a.window, true);
            if (down || a.kind == Action::Kind::ShowQuietly || (IsIconic(a.window) && restores::Ordinary(a.window)))
                ShowQuietly(a.window);
            if (a.kind == Action::Kind::Activate)
                TaskModel::ActivateWindowDirect(a.window);
            continue;
        }
        if (a.kind == Action::Kind::ShowUnseen) {
            if ((IsIconic(a.window) || glide_.GoingDown(a.window)) && stage_veil::On(a.window)) {
                glide_.Told(a.window, true);
                glide_.WasVeiled(a.window);
                ShowQuietly(a.window);
            }
            continue;
        }
        if (a.kind == Action::Kind::Place) {
            IsIconic(a.window) && !glide_.ComingUp(a.window) ? PlaceDown(a.window, a) : PlaceUp(a.window, a);
            continue;
        }
        if (a.kind == Action::Kind::Down) {
            glide_.Told(a.window, false);
            if (!IsIconic(a.window))
                restores::AsOrdinary(a.window, false);
            ShowWindowAsync(a.window, SW_SHOWMINNOACTIVE);
            continue;
        }
        WINDOWPLACEMENT wp{sizeof(wp)};
        if (!IsIconic(a.window) || glide_.ComingUp(a.window) || !IsWindowEnabled(a.window) || IsZoomed(a.window) || !GetWindowPlacement(a.window, &wp) ||
            restores::Maximized(a.window, wp))
            continue;
        if (a.kind == Action::Kind::Shift) {
            OffsetRect(&wp.rcNormalPosition, a.to.left - a.frame.left, a.to.top - a.frame.top);
            wp.showCmd = SW_SHOWMINNOACTIVE;
            wp.flags = 0;
            SetWindowPlacement(a.window, &wp);
            continue;
        }
        RECT frame = a.frame;
        if (IsRectEmpty(&frame)) {
            frame = wp.rcNormalPosition;
            if (!(GetWindowLongPtrW(a.window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) {
                MONITORINFO mi{sizeof(mi)};
                if (GetMonitorInfoW(MonitorFromRect(&a.workArea, MONITOR_DEFAULTTONEAREST), &mi))
                    OffsetRect(&frame, mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top);
            }
        }
        RECT to = frame;
        if (!StageBesideRect(to, a.zone, a.workArea, a.onRight))
            continue;
        wp.rcNormalPosition.left += to.left - frame.left;
        wp.rcNormalPosition.right += to.right - frame.right;
        wp.showCmd = SW_SHOWMINNOACTIVE;
        wp.flags = 0;
        SetWindowPlacement(a.window, &wp);
    }
}

// A window down comes back as an ordinary window with its frame at `to` (screen px): its placement is of the
// whole window, the invisible resize borders on its sides and bottom included, in its work area's coordinates.
RECT StageManager::PlacementOf(HWND window, const RECT& to, const RECT& border)
{
    RECT r{to.left + border.left, to.top + border.top, to.right + border.right, to.bottom + border.bottom};
    MONITORINFO mi{sizeof(mi)};
    if (!(GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) && GetMonitorInfoW(MonitorFromRect(&to, MONITOR_DEFAULTTONEAREST), &mi))
        OffsetRect(&r, mi.rcMonitor.left - mi.rcWork.left, mi.rcMonitor.top - mi.rcWork.top);
    return r;
}

void StageManager::PlaceDown(HWND window, const Action& a)
{
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!IsIconic(window) || !IsWindowEnabled(window) || !GetWindowPlacement(window, &wp))
        return;
    wp.rcNormalPosition = a.maximize ? a.frame : PlacementOf(window, a.to, a.border);
    wp.showCmd = SW_SHOWMINNOACTIVE;
    wp.flags = a.maximize ? WPF_RESTORETOMAXIMIZED : 0;
    SetWindowPlacement(window, &wp);
    restores::AsOrdinary(window, !a.maximize);
}

void StageManager::PlaceUp(HWND window, const Action& a)
{
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!IsWindowEnabled(window) || !GetWindowPlacement(window, &wp))
        return;
    if (a.maximize || IsZoomed(window)) {
        wp.rcNormalPosition = a.maximize ? a.frame : PlacementOf(window, a.to, a.border);
        wp.showCmd = a.maximize ? SW_SHOWMAXIMIZED : SW_SHOWNOACTIVATE;
        wp.flags = WPF_ASYNCWINDOWPLACEMENT;
        SetWindowPlacement(window, &wp);
        return;
    }
    const RECT to{a.to.left + a.border.left, a.to.top + a.border.top, a.to.right + a.border.right, a.to.bottom + a.border.bottom};
    SetWindowPos(window, nullptr, to.left, to.top, to.right - to.left, to.bottom - to.top,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
}

void StageManager::SendHome(HWND window, const Own& own) const
{
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!GetWindowPlacement(window, &wp))
        return;
    wp.rcNormalPosition = own.maximized ? own.normal : PlacementOf(window, own.frame, OrdinaryBorderOf(window));
    wp.showCmd = own.maximized ? SW_SHOWMAXIMIZED : SW_SHOWNOACTIVATE;
    wp.flags = WPF_ASYNCWINDOWPLACEMENT;
    SetWindowPlacement(window, &wp);
}

StageManager::Set StageManager::SetOf(const std::wstring& key) const
{
    for (const Set& set : recent_)
        if (HasKey(set, key))
            return set;
    return Set{key};
}

std::unordered_map<HWND, StageManager::Pose> StageManager::CardPoses(const Set& keys, HWND skip)
{
    std::unordered_map<HWND, Pose> poses;
    for (const auto& [h, p] : parked_)
        if (Pose pose; h != skip && HasKey(keys, p.key) && StripPose(h, pose, true))
            poses[h] = pose;
    return poses;
}

void StageManager::RemoveKeysFromRecent(const Set& keys)
{
    for (const std::wstring& k : keys)
        for (Set& old : recent_)
            std::erase(old, k);
    std::erase_if(recent_, [](const Set& set) { return set.empty(); });
}

void StageManager::ParkReplacedWindows(const Set& keys, Set& left, Set& others)
{
    for (const TaskItem& t : items_) {
        if (HasKey(keys, t.key))
            continue;
        bool any = false;
        for (HWND h : t.windows) {
            any |= !parked_.contains(h) && TurnBack(h, t.key);
        }
        // Least recent first: the most recent window gets the latest number and shows in front.
        // A window filling the screen (a game, a video) is left alone: minimized, a full-screen
        // game comes back to its screen mode first, and flashes up before it goes.
        for (auto h = t.windows.rbegin(); h != t.windows.rend(); ++h) {
            if (ShouldParkStageWindow(parked_.contains(*h), IsWindowVisible(*h) != FALSE, IsIconic(*h) != FALSE, OnMonitor(*h, monitor_), Transient(*h),
                                      FillsScreen(*h), IsWindowEnabled(*h) != FALSE, IsAuxiliaryUpdaterWindow(*h))) {
                Park(*h, t.key);
                any = true;
            }
        }
        if (any)
            (HasKey(stage_, t.key) ? left : others).push_back(t.key);
    }
    // The most recently used first: the windows nearest the top of the screen's stack.
    std::unordered_map<HWND, int> depth;
    int n = 0;
    for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT))
        depth[h] = n++;
    auto byDepth = [&](const std::wstring& a, const std::wstring& b) {
        return NearestWindowDepth(depth, parked_, Set{a}) < NearestWindowDepth(depth, parked_, Set{b});
    };
    std::ranges::stable_sort(left, byDepth);
    std::ranges::stable_sort(others, byDepth);
    // Re-number `left` back-to-front so the group's frontmost window keeps the highest `seq`
    // in `BuildStripEntries` and `Unpark`.
    if (!left.empty()) {
        struct RankedWindow {
            int depth;
            uint64_t seq;
            HWND hwnd;
        };
        std::vector<RankedWindow> grouped;
        for (const auto& [h, p] : parked_) {
            if (HasKey(left, p.key)) {
                const auto it = depth.find(h);
                grouped.push_back({it == depth.end() ? INT_MAX : it->second, p.seq, h});
            }
        }
        std::ranges::sort(grouped, [](const RankedWindow& a, const RankedWindow& b) { return a.depth != b.depth ? a.depth > b.depth : a.seq < b.seq; });
        for (const RankedWindow& w : grouped)
            parked_.at(w.hwnd).seq = ++seq_;
    }
}

// `keys` take the stage (or join it: add). Their windows that were put away come back, `front` in
// front; then every other app's windows on this screen go to the strip: windows that were together
// on the stage move together as one group at the top, and any other visible windows go on cards of
// their own.
void StageManager::Stage(const Set& keys, bool add, HWND front, bool activate, const std::unordered_map<HWND, Pose>* fly, bool made)
{
    if (!add)
        AdoptMinimized(); // one the user has just minimized waits on a card of its own, not lost with the set it was in
    // Where the windows go that are on the stage together now: those waiting come back there at once.
    Set whole = add ? stage_ : Set{};
    for (const std::wstring& k : keys)
        if (!HasKey(whole, k))
            whole.push_back(k);
    if (made) // brought together with the others by the user: beside them
        std::erase_if(above_, [&](const auto& kv) { return HasKey(keys, KeyOf(kv.first)); });
    const Tiles tiles = LayOut(whole, made);
    KeepTiles(tiles);
    const auto waits = [this](HWND h) { // for its picture, to go down: it never went, and moves as one on the stage
        const auto p = parked_.find(h);
        return p == parked_.end() || !p->second.down || std::ranges::any_of(flights_, [h](const Flight& f) { return f.window == h && f.down; });
    };
    for (const auto& [h, spot] : tiles)
        if (!waits(h))
            PlaceParked(h, spot.to, nullptr);
    const std::vector<HWND> all = tiles.empty() ? Ground(WindowsOf(whole)) : std::vector<HWND>{};
    const HWND alone = all.size() == 1 ? all.front() : nullptr; // no set any more: at the size it had
    if (alone && parked_.contains(alone) && IsIconic(alone))
        GoHome(alone), ComeToMiddle(alone);
    Unpark(keys, front, activate, fly);
    if (!add) {
        openIntent_.Cancel(); // a different stage supersedes an app launch still waiting for a window
        Set left, others;     // the stage's windows that were up; the rest
        ParkReplacedWindows(keys, left, others);
        const std::vector<Set> added = StageApplyReplacedGroups(recent_, stage_, keys, left, others);
        if (!keys.empty() || !added.empty())
            Log(L"stage: %s on the stage, %zu set(s) to the strip", keys.empty() ? L"the desktop" : keys.front().c_str(), added.size());
    } else {
        if (!keys.empty())
            Log(L"stage: %s joins the stage", keys.front().c_str());
        for (const std::wstring& k : keys)
            if (!HasKey(stage_, k))
                stage_.push_back(k);
        RemoveKeysFromRecent(keys);
    }
    for (const auto& [h, spot] : tiles)
        MoveTo(h, spot.to);
    if (alone)
        GoHome(alone);
    NotifyStateChanged();
}

// The window's picture is taken first (a minimized window has none); it goes down once it has, or
// after kDownMs whatever happened.
void StageManager::Park(HWND window, const std::wstring& key)
{
    restoring_.erase(window);
    asked_.erase(window);
    Parked p;
    p.key = key;
    p.seq = ++seq_;
    p.since = GetTickCount64();
    p.down = false;
    if (const Slide* s = SlideOf(window); s && s->going && !s->by) {
        // On its way to another size, itself maybe beside the screens: it comes back where it was going, and its picture
        // flies on from where it is.
        p.frame = s->to;
        p.seen = SlideRect(*s);
        LeaveMove(window);
    } else {
        StopMove(window);
        if (!UpFrame(window, p.frame))
            p.frame = PlaceOf(window);
    }
    parked_[window] = p;
    SetTransitions(window, false); // it goes at once: its picture flies instead
    if (!IsRectEmpty(&p.seen) && HasPicture(window)) {
        PutDown(window, true); // there is no taking another one now
        return;
    }
    if (auto fresh = pictures_.find(window); fresh != pictures_.end() && fresh->second.picture && fresh->second.picture->ok &&
                                             GetTickCount64() - fresh->second.taken < kFreshMs && PictureFits(window, p.frame)) {
        PutDown(window, true);
        return;
    }
    RequestPicture(window, true);
    SetTimer(surface_.Hwnd(), kDownTimer, kDownMs, nullptr);
}

// The pointer is on the taskbar's button that sends it away, or brings it back: all that takes a while is done before it is
// pressed, so the windows set off in the same frame as the bar.
void StageManager::AreaSoon()
{
    if (!Active() || carrying_ || dragWindow_ || linked_ || !slides_.empty() || !flights_.empty())
        return;
    Foresee(kSoonOldMs);
    std::vector<HWND> go;
    for (const HWND h : WindowsOf(stage_))
        if (TileUp(h))
            go.push_back(h);
    LiveSoon(go, kSoonBarMs);
    if (!go.empty() && !flight_.Visible())
        Launch(false); // unseen, but there: the first frame of a layer over the whole screen is slow
}

// The stage's windows are pictured while the pointer is on the strip: picked there, they go at once.
void StageManager::Foresee(ULONGLONG age)
{
    const ULONGLONG now = GetTickCount64();
    for (const TaskItem& t : items_) {
        if (!HasKey(stage_, t.key))
            continue;
        for (HWND h : t.windows) {
            if (parked_.contains(h) || !IsWindowVisible(h) || IsIconic(h) || !OnMonitor(h, monitor_))
                continue;
            if (auto p = pictures_.find(h); p != pictures_.end()) {
                const bool hasPicture = p->second.picture && p->second.picture->ok;
                const ULONGLONG minAge = hasPicture ? age : StagePictureRetryMs(p->second.misses);
                const RECT is = PlaceOf(h);
                if (now - p->second.taken < minAge && (!hasPicture || Moving(h) || PictureFits(h, is) || now - p->second.taken < 500))
                    continue;
            }
            pictures_[h].taken = now; // asked for: not again meanwhile
            RequestPicture(h);
        }
    }
}

WindowSnapshots& StageManager::SnapshotsOf(HWND window)
{
    if (snapshotsOf_.size() > 256)
        std::erase_if(snapshotsOf_, [](const auto& kv) { return !IsWindow(kv.first); });
    return snapshotsOf_.try_emplace(window, snapshotsOf_.size() % 2 != 0).first->second ? moreSnapshots_ : snapshots_;
}

void StageManager::RequestPicture(HWND window, bool urgent, uint64_t id)
{
    if ((glide_.Veiled(window) || glide_.Away(window)) && id != kUnseenLook)
        return; // unseen: only who asked for just that takes what comes of it
    const float s = PopupScale(WorkArea());
    SnapshotsOf(window).Request(window, int(kBoxW * kPictureScale * s), int(kBoxH * kPictureScale * s), kPictureRadius * kPictureScale * s, kLargeMax, urgent,
                                id);
}

bool StageManager::PictureFits(HWND window, const RECT& frame) const
{
    const auto it = pictures_.find(window);
    if (it == pictures_.end() || it->second.full.cx <= 0)
        return true; // not known
    const LONG w = frame.right - frame.left, h = frame.bottom - frame.top;
    return std::abs(it->second.full.cx - w) <= std::max<LONG>(8, w / 50) && std::abs(it->second.full.cy - h) <= std::max<LONG>(8, h / 50);
}

void StageManager::SetLarge(Flight& f, const RECT& frame)
{
    auto it = pictures_.find(f.window);
    if (it == pictures_.end() || !it->second.large || !it->second.large->ok || !f.key.starts_with(L"stage|w|"))
        return;
    f.large = it->second.large;
    f.largeKey = f.key + L"|L";
    const Picture& p = it->second;
    if (IsRectEmpty(&frame) || PictureFits(f.window, frame))
        return;
    const float scale = float(p.large->width) / float(p.full.cx);
    const int w = int(std::lround(float(frame.right - frame.left) * scale)), h = int(std::lround(float(frame.bottom - frame.top) * scale));
    const RECT work = ZoomArea();
    const bool fills = frame.left <= work.left && frame.top <= work.top && frame.right >= work.right && frame.bottom >= work.bottom;
    if (w <= 0 || h <= 0)
        return;
    WindowPicture made; // its px are on the graphics card alone
    made.image.width = w + 2 * kPicturePad, made.image.height = h + 2 * kPicturePad;
    made.width = w, made.height = h, made.corner = fills ? 0.f : p.large->corner, made.ok = true;
    f.other = p.large;
    f.had = p.full;
    f.large = std::make_shared<const WindowPicture>(std::move(made));
    f.largeKey = f.key + L"|O" + std::to_wstring(w) + L"x" + std::to_wstring(h);
    Log(L"stage: %p pictured at %ldx%ld, its place is %dx%d", f.window, p.full.cx, p.full.cy, int(frame.right - frame.left), int(frame.bottom - frame.top));
}

void StageManager::PutDown(HWND window, bool fly)
{
    auto it = parked_.find(window);
    if (it == parked_.end() || it->second.down)
        return;
    it->second.down = true;
    it->second.since = GetTickCount64();
    std::wstring key;
    auto picture = fly ? PictureOf(window, it->second.key, key) : nullptr;
    if (!picture || !picture->ok || !key.starts_with(L"stage|w|")) {
        SetTransitions(window, true); // no picture to fly: Windows' own animation
        glide_.Told(window, false);
        ShowWindowAsync(window, SW_SHOWMINNOACTIVE);
        return;
    }
    DropFlights([&](const Flight& f) { return f.window == window; });
    Flight f;
    f.window = window;
    f.picture = picture;
    f.key = key;
    f.toStrip = true;
    const RECT from = IsRectEmpty(&it->second.seen) ? it->second.frame : std::exchange(it->second.seen, RECT{});
    f.place = PlacePose(from);
    // One after the other: those set off with it before their pictures have moved.
    const auto before = std::ranges::count_if(flights_, [](const Flight& x) { return x.toStrip && !x.cover && !x.back && x.elapsed <= 0; });
    f.elapsed = -kStageStaggerMs * (outMs_ / kStageOutMs) * double(std::min<std::ptrdiff_t>(before, kStageStaggerMost));
    // Minimized once its picture is on the screen (FlightShown): the layer's first frame can come late,
    // and a window gone before it showed the desktop for a moment.
    f.hold = f.down = true;
    f.bare = IsZoomed(window) != FALSE;
    SetLarge(f, from);
    flights_.push_back(std::move(f));
    Launch();
    surface_.Invalidate();
}

void StageManager::GoDown(Flight& f)
{
    f.down = false;
    if (f.release) {
        // The user's own minimize goes on, from the message loop: it may send to the app and wait, and a
        // window event then would come in the middle of a pass over the flights.
        releases_.push_back(std::exchange(f.release, nullptr));
        f.letAt = ClockMs();
        if (!PostMessageW(flight_.Hwnd(), kReleaseMessage, 0, 0))
            RunReleases();
        return;
    }
    if (IsWindow(f.window) && !IsIconic(f.window)) {
        glide_.Told(f.window, false);
        ShowWindowAsync(f.window, SW_SHOWMINNOACTIVE);
    }
}

// No picture of it as it is (just sized, just come, minimized from the keyboard): one is taken first, it goes a moment later.
bool StageManager::CoverMinimize(HWND window, std::function<void()> release)
{
    if (!minimizeToStrip_ || !Active() || !release || !IsWindow(window) || IsIconic(window) || !IsWindowVisible(window) ||
        !(up_.contains(window) || InStage(window)) || parked_.contains(window) || (Flying(window) && !Landed(window)))
        return false;
    if (heldMinimize_.window == window && !heldMinimize_.zoom)
        return true; // clicked again
    LetMinimize();
    if (Cover(window, release))
        return true;
    if (glide_.Veiled(window) || glide_.Away(window) || SlideOf(window) || IsHungAppWindow(window))
        return false; // on its way to another size: its picture flies on from where it is (WentDown)
    heldMinimize_ = {window, std::move(release)};
    RequestPicture(window, true);
    SetTimer(surface_.Hwnd(), kHeldTimer, kHeldMs, nullptr);
    return true;
}

void StageManager::LetMinimize()
{
    Held held = std::exchange(heldMinimize_, {});
    KillTimer(surface_.Hwnd(), kHeldTimer);
    if (held.zoom)
        return LetZoom(std::move(held));
    if (!held.window || !IsWindow(held.window) || IsIconic(held.window) || (Active() && Cover(held.window, held.release)))
        return;
    downSoon_ = GetTickCount64() + kSettleMs;
    SyncWatchTimer(GetTickCount64());
    held.release();
}

bool StageManager::Cover(HWND window, std::function<void()>& release)
{
    RECT frame{};
    std::wstring cacheKey;
    auto picture = CoverPicture(window, frame, cacheKey);
    auto seen = glide_.Away(window) || SlideOf(window) || !UpFrame(window, frame) ? std::nullopt : Seen(window, frame);
    if (!picture && !seen) {
        Log(L"stage: %p minimized with no picture of it as it is", window);
        return false;
    }
    DropFlights([window](const Flight& f) { return f.window == window; }); // come back a moment ago, its picture still fading
    // Drawn ahead (PrimeCover) where it is: the layer shows it as it comes up, no frame to wait for.
    const bool primed = primed_ == window && primedPicture_ == picture && EqualRect(&primedFrame_, &frame);
    if (!picture)
        picture = SeenStandIn(*seen), cacheKey = seen->key + L"|0";
    double old = 0;
    if (const auto p = pictures_.find(window); !seen && p != pictures_.end())
        old = double(GetTickCount64() - p->second.seen);
    const bool soft = !seen && old > kSameMs;
    if (primedShown_ == window && !soft)
        primedShown_ = nullptr; // its own cover, as this flight's first frame draws it: seen at once
    primed_ = nullptr;
    primedPicture_ = nullptr;
    StopMove(window);
    restoring_.erase(window); // just picked or not: it goes now
    up_[window] = frame;      // where it comes back to
    SetTransitions(window, false);
    Flight f;
    f.window = window;
    f.picture = picture;
    f.key = cacheKey;
    f.toStrip = true;
    f.place = PlacePose(frame);
    f.hold = f.down = f.cover = true;
    f.bare = IsZoomed(window) != FALSE;
    f.release = std::move(release);
    f.since = GetTickCount64();
    if (seen) {
        f.place = PlacePose(seen->at);
        f.large = SeenPicture(*seen);
        f.largeKey = seen->key;
        f.seen = std::move(seen);
    } else {
        SetLarge(f, frame);
        f.soft = soft;
    }
    const bool asIs = f.seen.has_value();
    flights_.push_back(std::move(f));
    Launch();
    Log(L"stage: %p covered for its minimize%s, %s", window, primed ? L" (drawn ahead)" : L"",
        asIs ? L"as it is seen" : (L"its picture " + std::to_wstring(int(old)) + L" ms old").c_str());
    return true;
}

bool StageManager::BringBack(HWND window)
{
    const auto p = Active() ? parked_.find(window) : parked_.end();
    if (p == parked_.end())
        return false;
    const std::wstring key = p->second.key;
    const auto set = std::ranges::find_if(recent_, [&](const Set& s) { return HasKey(s, key); });
    Log(L"stage: %s brought back by the bar", key.c_str());
    Pick(set != recent_.end() ? Set(*set) : Set{key}, false, window);
    return true;
}

size_t StageManager::DropFlights(const std::function<bool(const Flight&)>& which)
{
    for (Flight& f : flights_)
        if (which(f)) {
            if (f.release)
                GoDown(f);
            if (f.unseen)
                glide_.Reveal(f.window, true);
        }
    return std::erase_if(flights_, which);
}

void StageManager::RunReleases()
{
    for (std::function<void()>& release : std::exchange(releases_, {}))
        release();
    areaTold_ = ClockMs(); // that may have been part of it
}

void StageManager::PrimeCover(HWND window)
{
    if (window && (!minimizeToStrip_ || !Active() || carrying_ || !IsWindow(window) || IsIconic(window) || parked_.contains(window) || Flying(window) ||
                   !(up_.contains(window) || InStage(window))))
        window = nullptr;
    if (window || primed_ || primedSeen_)
        SeenSoon(window);
    RECT frame{};
    std::wstring cacheKey;
    auto picture = window ? CoverPicture(window, frame, cacheKey) : nullptr;
    if (!picture && primedSeen_ && UpFrame(window, frame)) {
        if (window == primed_ && EqualRect(&frame, &primedFrame_) && primedKey_.ends_with(L"|0"))
            picture = primedPicture_, cacheKey = primedKey_;
        else if (primedSeen_->size.cx > 0)
            picture = SeenStandIn(*primedSeen_), cacheKey = primedSeen_->key + L"|0";
    }
    if (!picture && !primedSeen_)
        window = nullptr;
    if (window == primed_ && picture == primedPicture_ && EqualRect(&frame, &primedFrame_) && (!window || flight_.Visible())) {
        if (primedSeen_ && flightUnseen_ && flights_.empty() && slides_.empty() && !carrying_)
            flight_.Invalidate(); // it may show something else by now
        return;
    }
    if (window && window != primed_)
        PaceAhead();
    primed_ = window;
    primedPicture_ = std::move(picture);
    primedKey_ = std::move(cacheKey);
    primedFrame_ = frame;
    if (!flights_.empty() || !slides_.empty() || carrying_)
        return; // the layer is busy and seen: a cover drawn on it now would show
    if (window && !flight_.Visible())
        Launch(false);
    else if (flight_.Visible())
        flight_.Invalidate();
}

std::shared_ptr<const WindowPicture> StageManager::CoverPicture(HWND window, RECT& frame, std::wstring& cacheKey)
{
    if (glide_.Away(window) || SlideOf(window))
        return nullptr; // where it is now says nothing
    if (!UpFrame(window, frame))
        return nullptr;
    std::wstring key;
    for (const TaskItem& t : items_)
        if (std::ranges::find(t.windows, window) != t.windows.end())
            key = t.key;
    auto picture = key.empty() ? nullptr : PictureOf(window, key, cacheKey);
    if (!picture || !picture->ok || picture->width <= 0 || picture->height <= 0 || !cacheKey.starts_with(L"stage|w|"))
        return nullptr;
    // Of another shape or size (resized since it was taken): it would not cover the window.
    if (!PictureFits(window, frame))
        return nullptr;
    const float aspect = float(frame.right - frame.left) / float(std::max<LONG>(1, frame.bottom - frame.top));
    if (std::abs(float(picture->width) / float(picture->height) - aspect) > 0.03f * aspect)
        return nullptr;
    return picture;
}

void StageManager::FlightShown()
{
    if (revealOnPresent_ && flightsPainted_) {
        Reveal(); // seen from DWM's next frame on: the windows go down with the frame after
        return;
    }
    // Down once its picture is on the screen (Surface::Seen): Present() returning is not that yet, a large layer's first
    // frame can take the graphics card and Windows a while, and a window gone before showed the desktop where it was.
    for (Flight& f : flights_)
        if (f.down && f.drawn && flight_.Seen(f.shown))
            GoDown(f);
    SlidesShown();
}

// The stage's windows get their own minimize animation back (the option off, Work&Flow off, exit):
// also those just back from the strip and not looked at yet.
void StageManager::ReleaseUp()
{
    for (const auto& [h, frame] : up_)
        if (IsWindow(h) && !parked_.contains(h) && !Flying(h))
            SetTransitions(h, true);
    for (const TaskItem& t : items_)
        for (HWND h : t.windows)
            if (!up_.contains(h) && !parked_.contains(h) && !Flying(h) && IsWindow(h) && OnMonitor(h, monitor_))
                SetTransitions(h, true);
    up_.clear();
    restoring_.clear();
}

void StageManager::SyncUpTransitions(const std::unordered_map<HWND, RECT>& up)
{
    // A window up on the stage keeps Windows' own animations (maximize, restore, snap, close): its minimize is
    // covered by its picture first, which turns them off just then (CoverMinimize; the bar's click too). Only
    // one still under a picture flying back stays without, until the picture has gone.
    for (const auto& [h, frame] : up)
        if (Flying(h))
            SetTransitions(h, false);
        else if (!up_.contains(h))
            SetTransitions(h, true);
    for (const auto& [h, frame] : up_)
        if (!up.contains(h) && !parked_.contains(h) && IsWindow(h))
            SetTransitions(h, true);
}

void StageManager::FlyAdopted(const std::vector<HWND>& flyIn)
{
    for (HWND h : flyIn) {
        // Covered for its minimize (CoverMinimize): the picture on its place flies on from there.
        if (auto cover = std::ranges::find_if(flights_, [h](const Flight& f) { return f.window == h && f.cover; }); cover != flights_.end()) {
            if (cover->release)
                GoDown(*cover);
            cover->cover = cover->hold = false;
            continue;
        }
        std::wstring key;
        auto picture = PictureOf(h, parked_[h].key, key);
        if (!picture || !picture->ok || picture->width <= 0)
            continue;
        DropFlights([&](const Flight& f) { return f.window == h; });
        RECT from = parked_[h].frame;
        if (const Slide* s = SlideOf(h); s && s->going)
            from = SlideRect(*s); // on its way to another size: from where it is seen
        StopMove(h);
        Flight f;
        f.window = h;
        f.picture = picture;
        f.key = key;
        f.toStrip = true;
        if (WINDOWPLACEMENT wp{sizeof(wp)}; GetWindowPlacement(h, &wp))
            f.bare = IsZoomed(h) || restores::Maximized(h, wp);
        f.place = PlacePose(from);
        if (key.starts_with(L"stage|w|")) {
            SetLarge(f, from);
        } else { // no picture of it at all: its app's card, out of the middle of where the window was
            const float s = PopupScale(WorkArea()), w = float(picture->width) / s * 0.8f, tall = float(picture->height) / s * 0.8f;
            f.place.rect = D2D1::RectF(f.place.cx - w, f.place.cy - tall, f.place.cx + w, f.place.cy + tall);
        }
        flights_.push_back(std::move(f));
    }
}

bool StageManager::CollectAdoptedForTask(const TaskItem& t, ULONGLONG now, std::unordered_map<HWND, RECT>& up, std::vector<HWND>& flyIn)
{
    bool anyUp = false;
    std::vector<HWND> down;
    for (HWND h : t.windows) {
        const bool iconic = IsIconic(h);
        const auto action =
            DecideStageAdopt(parked_.contains(h), IsWindowVisible(h) != FALSE, iconic, OnMonitor(h, monitor_), up_.contains(h), IsRestoring(h, now));
        if (action == StageAdoptAction::Up) {
            anyUp = true;
            const auto seen = up_.find(h);
            RECT r{};
            if (Moving(h)) // beside the screens, maybe (ui/stage_follow.cpp): where it goes counts
                r = PlaceOf(h);
            else if (UpFrame(h, r))
                NoteBorder(h);
            else // minimized this very moment, or on its way up: that is no place to come back to
                r = seen != up_.end() ? seen->second : PlaceOf(h);
            up[h] = r;
        } else if (action == StageAdoptAction::Adopt) {
            down.push_back(h);
        }
    }
    if (anyUp || down.empty())
        return false;
    for (HWND h : down) {
        Parked p{t.key, ++seq_, now, true, {}};
        if (auto seen = up_.find(h); seen != up_.end())
            p.frame = seen->second;
        else
            p.frame = PlaceOf(h);
        parked_[h] = p;
        SetTransitions(h, false); // picked in the strip, its picture flies back: no zoom of its own
        flyIn.push_back(h);
    }
    return true;
}

bool StageManager::AdoptMinimized()
{
    if (!minimizeToStrip_ || !Active()) {
        for (const auto& [h, frame] : up_)
            if (IsWindow(h) && !parked_.contains(h))
                SetTransitions(h, true);
        up_.clear();
        restoring_.clear();
        return false;
    }
    std::unordered_map<HWND, RECT> up;
    Set gone;
    std::vector<HWND> flyIn;
    const ULONGLONG now = GetTickCount64();
    PruneRestoring(now);
    for (const TaskItem& t : items_)
        if (HasKey(stage_, t.key) && CollectAdoptedForTask(t, now, up, flyIn))
            gone.push_back(t.key);
    SyncUpTransitions(up);
    up_ = std::move(up);
    if (gone.empty())
        return false;
    for (const std::wstring& k : gone)
        std::erase(stage_, k);
    RemoveKeysFromRecent(gone);
    // A card of its own. Down all at once (Win+D, Win+M, "show the desktop"), what was together stays on one card, and comes
    // back together: no one minimizes two by hand that quickly.
    if (now - wentAt_ < kTogetherMs && !recent_.empty() && recent_.front() == went_)
        recent_.erase(recent_.begin());
    else
        went_.clear();
    went_.insert(went_.end(), gone.begin(), gone.end());
    recent_.insert(recent_.begin(), went_);
    wentAt_ = now;
    FlyAdopted(flyIn);
    const bool hasPicture = std::ranges::any_of(flyIn, [&](HWND h) { return Flying(h); });
    if (hasPicture)
        Launch();
    Log(L"stage: %s minimized to the strip (%s)", gone.front().c_str(), hasPicture ? L"picture" : L"placeholder");
    NotifyStateChanged();
    return true;
}

// A window that has come, or was sized, has its picture before anyone minimizes it: without one it only vanished.
void StageManager::PictureStage()
{
    const ULONGLONG now = GetTickCount64();
    if (!minimizeToStrip_ || now - picturedAt_ < kPictureEachMs || !flights_.empty() || !slides_.empty() || carrying_ || dragWindow_ || linked_)
        return;
    for (const auto& [h, frame] : up_) {
        if (parked_.contains(h) || !IsWindowVisible(h) || IsIconic(h) || Moving(h) || IsHungAppWindow(h) || glide_.Veiled(h))
            continue;
        const auto it = pictures_.find(h);
        const bool has = it != pictures_.end() && it->second.picture && it->second.picture->ok;
        if (has && PictureFits(h, PlaceOf(h)))
            continue;
        if (it != pictures_.end() && now - it->second.taken < std::max<ULONGLONG>(kPictureEachMs, has ? 0 : StagePictureRetryMs(it->second.misses)))
            continue;
        pictures_[h].taken = picturedAt_ = now;
        RequestPicture(h);
        return;
    }
}

// The window in front, if on the stage: its picture kept fresh (every few seconds, and as the pointer
// nears its title bar, where it is minimized), since a minimized window has none to take.
void StageManager::KeepPicture()
{
    if (!minimizeToStrip_)
        return;
    HWND fg = GetForegroundWindow();
    HWND root = fg ? GetAncestor(fg, GA_ROOTOWNER) : nullptr;
    auto seen = root ? up_.find(root) : up_.end();
    const ULONGLONG now = GetTickCount64();
    if (root != front_) {
        front_ = root;
        frontSince_ = now;
    }
    if (seen == up_.end() || IsIconic(root) || Moving(root) || glide_.Away(root))
        return; // on its way: neither where it is now nor what it looks like counts
    RECT r{};
    if (!UpFrame(root, r))
        return;
    seen->second = r; // where it comes back to
    POINT p{};
    GetCursorPos(&p);
    const float s = PopupScale(WorkArea());
    // Near the caption buttons (where a minimize comes from) the picture is kept fresh; elsewhere
    // seldom: PrintWindow makes the app draw itself whole, costly for a browser (#50).
    const bool titleBar = PtInRect(&r, p) && p.y < r.top + LONG(56 * s) && p.x > r.right - LONG(180 * s);
    const auto it = pictures_.find(root);
    const bool hasPicture = it != pictures_.end() && it->second.picture && it->second.picture->ok;
    const int misses = it == pictures_.end() ? 0 : it->second.misses;
    const ULONGLONG age = it == pictures_.end() || it->second.taken == 0 ? ULLONG_MAX : now - it->second.taken;
    if (titleBar && tiles_.contains(root))
        Foresee(); // it may be closed or put away: the others grow then, their pictures ready
    // One of another size (it was laid out beside others, or was sized since) is as good as none: no 1.5 s in front first.
    const bool fits = hasPicture && PictureFits(root, r);
    if (hasPicture && !fits && Flying(root))
        return;
    if (!ShouldTakeStagePicture(fits, titleBar, misses, now - frontSince_, age))
        return;
    pictures_[root].taken = now; // asked for: not again meanwhile
    RequestPicture(root);
}

void StageManager::UpdateIconVersions(const std::vector<TaskItem>& items)
{
    std::unordered_set<std::wstring> active;
    for (const TaskItem& t : items) {
        active.insert(t.key);
        auto [it, inserted] = iconVersions_.emplace(t.key, t.iconVersion);
        if (inserted || it->second == t.iconVersion)
            continue;
        it->second = t.iconVersion;
        const std::wstring prefix = L"stage|" + t.key + L"|";
        const std::wstring altPrefix = L"stage|i|" + t.key + L"|";
        for (auto ki = issuedIconKeys_.begin(); ki != issuedIconKeys_.end();) {
            if (ki->starts_with(prefix) || ki->starts_with(altPrefix)) {
                surface_.ForgetImage(*ki);
                ki = issuedIconKeys_.erase(ki);
            } else {
                ++ki;
            }
        }
    }
    std::erase_if(iconVersions_, [&](const auto& kv) { return !active.contains(kv.first); });
}

void StageManager::RecordActiveIconKeys()
{
    const int iconPx = IconPx(surface_.Scale());
    for (const auto* list : {&entries_, &leaving_})
        for (const Entry& e : *list)
            CollectEntryIconKeys(e.keys, iconPx, kStack, issuedIconKeys_);
}

void StageManager::PruneSurfaceCaches()
{
    std::unordered_set<std::wstring> liveWindows;
    for (const auto& [h, p] : pictures_)
        if (p.gen != 0)
            liveWindows.insert(L"stage|w|" + std::to_wstring(reinterpret_cast<uintptr_t>(h)) + L"|" + std::to_wstring(p.gen));
    for (const Flight& f : flights_)
        if (f.key.starts_with(L"stage|w|"))
            liveWindows.insert(f.key);
    PruneStringSet(issuedWindowKeys_, liveWindows, [this](const std::wstring& key) { ForgetImages(key, true); });

    std::unordered_set<std::wstring> liveApps;
    for (const auto& [h, p] : parked_)
        liveApps.insert(AppKeyOf(p.key));
    for (const Set& set : recent_)
        for (const std::wstring& k : set)
            liveApps.insert(AppKeyOf(k));
    for (const auto* list : {&entries_, &leaving_})
        for (const Entry& e : *list)
            for (const std::wstring& k : e.keys)
                liveApps.insert(AppKeyOf(k));
    for (const Flight& f : flights_)
        if (f.key.starts_with(L"stage|p|"))
            liveApps.insert(f.key.substr(8));
    for (auto it = placeholders_.begin(); it != placeholders_.end();) {
        if (liveApps.contains(it->first)) {
            ++it;
        } else {
            ForgetImages(L"stage|p|" + it->first, false);
            issuedPlaceholderApps_.erase(it->first);
            it = placeholders_.erase(it);
        }
    }
    PruneStringSet(issuedPlaceholderApps_, liveApps, [this](const std::wstring& app) { ForgetImages(L"stage|p|" + app, false); });

    std::unordered_set<std::wstring> liveIcons;
    const int iconPx = IconPx(surface_.Scale());
    if (Active()) {
        for (const auto* list : {&entries_, &leaving_})
            for (const Entry& e : *list)
                CollectEntryIconKeys(e.keys, iconPx, kStack, liveIcons);
    }
    PruneStringSet(issuedIconKeys_, liveIcons, [this](const std::wstring& key) { surface_.ForgetImage(key); });
}

// Windows that went (closed, hidden to the tray) or came back some other way are no longer waiting.
void StageManager::Prune(const std::wstring& keep)
{
    const ULONGLONG now = GetTickCount64();
    std::erase_if(parked_, [&](const auto& kv) {
        HWND h = kv.first;
        if (!IsWindow(h))
            return true;
        if (!IsWindowVisible(h)) {
            SetTransitions(h, true);
            return true;
        }
        // Minimizing is asynchronous (and waits for the picture): a window just put away may not be down yet.
        if (kv.second.down && !IsIconic(h) && now - kv.second.since > kSettleMs) {
            SetTransitions(h, true); // came back some other way
            return true;
        }
        return false;
    });
    std::erase_if(home_, [&](const auto& kv) { return !parked_.contains(kv.first); }); // came back some other way: where it is
    for (Set& set : recent_)
        std::erase_if(set,
                      [&](const std::wstring& k) { return k != keep && std::ranges::none_of(parked_, [&](const auto& kv) { return kv.second.key == k; }); });
    std::erase_if(recent_, [](const Set& set) { return set.empty(); });
    // Pictures of windows no longer waiting are old by the time they wait again; but not those of the
    // stage's (on their way back from the strip, or up): minimized, they go back with them.
    std::unordered_set<HWND> staged;
    if (minimizeToStrip_)
        for (const TaskItem& t : items_)
            if (HasKey(stage_, t.key))
                staged.insert(t.windows.begin(), t.windows.end());
    std::erase_if(pictures_, [&](const auto& kv) {
        if (parked_.contains(kv.first) || (clearing_ && IsWindow(kv.first)) ||
            (IsWindow(kv.first) && now - kv.second.taken < (GetPropW(kv.first, detail::kDockedMark) ? kFreshDockedMs : kFreshMs)) || up_.contains(kv.first) ||
            Flying(kv.first) || (staged.contains(kv.first) && IsWindow(kv.first)))
            return false;
        ForgetImages(L"stage|w|" + std::to_wstring(reinterpret_cast<uintptr_t>(kv.first)) + L"|" + std::to_wstring(kv.second.gen), true);
        return true;
    });
    PruneSurfaceCaches();
    NotifyStateChanged();
}

// ---- beside the strip --------------------------------------------------------------------------

// A window over the strip's place moves beside it as it takes the stage: up, at once; minimized,
// its place to come back to (its picture lands there). Maximized windows stay as they are, under
// the strip, and so do minimized ones that come back maximized (IsZoomed is false while they are down):
// moved, the picture would land beside the strip and the window then come up over all of the screen.
void StageManager::MoveBeside(HWND window, bool allowCrossMonitor)
{
    if (!window || !IsWindow(window) || !IsWindowEnabled(window) || IsZoomed(window) || (!allowCrossMonitor && !OnMonitor(window, monitor_)))
        return;
    const bool down = IsIconic(window) != FALSE;
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (down ? (GetWindowPlacement(window, &wp) && restores::Maximized(window, wp)) : Transient(window))
        return;
    auto parked = parked_.find(window);
    RECT frame{};
    if (down) {
        if (parked == parked_.end() || !Active() || autoHide_ || IsRectEmpty(&rect_))
            return;
        frame = parked->second.frame;
        if (IsRectEmpty(&frame)) {
            wp = WINDOWPLACEMENT{sizeof(wp)};
            if (GetWindowPlacement(window, &wp)) {
                frame = wp.rcNormalPosition;
                if (!(GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) {
                    const MONITORINFO mi = MonitorInfo();
                    OffsetRect(&frame, mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top);
                }
                RECT to = frame;
                if (StageBesideRect(to, Band(), WorkArea(), onRight_)) {
                    parked->second.frame = to;
                    EnqueueAction({Action::Kind::MoveBeside, window, frame, Band(), WorkArea(), onRight_});
                } else {
                    parked->second.frame = frame;
                }
                return;
            }
            EnqueueAction({Action::Kind::MoveBeside, window, {}, Band(), WorkArea(), onRight_});
            return;
        }
    } else if (!UpFrame(window, frame)) {
        return;
    }
    RECT to = frame;
    bool moved = false;
    if (allowCrossMonitor && !down && !OnMonitor(window, monitor_)) {
        const RECT wa = WorkArea();
        const LONG w = std::min(to.right - to.left, wa.right - wa.left);
        const LONG h = std::min(to.bottom - to.top, wa.bottom - wa.top);
        to.left = std::clamp(to.left, wa.left, wa.right - w);
        to.top = std::clamp(to.top, wa.top, wa.bottom - h);
        to.right = to.left + w;
        to.bottom = to.top + h;
        moved = true;
    }
    if (Beside(to))
        moved = true;
    if (!moved)
        return;
    if (parked != parked_.end())
        parked->second.frame = to;
    if (down) {
        EnqueueAction({Action::Kind::MoveBeside, window, frame, Band(), WorkArea(), onRight_});
    } else {
        const RECT b = BorderOf(window), r{to.left + b.left, to.top + b.top, to.right + b.right, to.bottom + b.bottom};
        SetWindowPos(window, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
    }
    Log(L"stage: %p moved beside the strip", window);
}

// ---- restoring & picture results ---------------------------------------------------------------

// Back without taking the foreground. Never a synchronous call into another app's window: one that
// hangs must not hang the bar. A window minimized from maximized comes back maximized:
// SW_SHOWNOACTIVATE alone restores its normal size, a maximized app back at half the screen (#19).
void StageManager::ShowQuietly(HWND h)
{
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (IsZoomed(h) || (GetWindowPlacement(h, &wp) && restores::Maximized(h, wp))) {
        ShowWindowAsync(h, SW_SHOWMAXIMIZED);
        return;
    }
    ShowWindowAsync(h, SW_SHOWNOACTIVATE);
}

// The windows of `keys` that were put away come back, least recent first; `front` (by default the
// most recent of them) last, and in front, activated if asked (a pick in the strip).
void StageManager::Unpark(const Set& keys, HWND front, bool activate, const std::unordered_map<HWND, Pose>* fly, bool moveBeside)
{
    std::vector<std::pair<uint64_t, HWND>> mine;
    for (const auto& [h, p] : parked_)
        if (HasKey(keys, p.key))
            mine.emplace_back(p.seq, h);
    std::ranges::sort(mine);
    if (!front && !mine.empty())
        front = mine.back().second;
    // One of them comes back maximized: the bar goes with the flight, not after it lands.
    if (onCoverSoon && std::ranges::any_of(mine, [this](const auto& m) {
            WINDOWPLACEMENT wp{sizeof(wp)};
            if (const auto t = tiles_.find(m.second); t != tiles_.end() && !t->second.free)
                return false; // laid out beside the others
            return IsZoomed(m.second) || (GetWindowPlacement(m.second, &wp) && restores::Maximized(m.second, wp));
        }))
        onCoverSoon(monitor_);
    // Dragged to the strip: back to where they were taken from (before the flights aim at their places).
    for (const auto& [seq, h] : mine)
        if (auto home = home_.find(h); home != home_.end()) {
            Parked& p = parked_[h];
            if (IsIconic(h) && !EqualRect(&p.frame, &home->second)) {
                EnqueueAction({Action::Kind::Shift, h, p.frame, {}, {}, false, home->second});
                p.frame = home->second;
            }
            home_.erase(home);
        }
    // Kept out of the strip's band: they come back beside it.
    if (moveBeside)
        for (const auto& [seq, h] : mine)
            MoveBeside(h);
    // Picked in the strip: the pictures fly back to the windows' places, the windows come up as they land.
    // A window whose picture still waits on it to go down (PutDown) was never minimized: it stays as it is.
    std::unordered_set<HWND> up;
    for (const Flight& f : flights_)
        if (f.down)
            up.insert(f.window);
    bool flying = false;
    const unsigned batch = ++batch_;
    std::vector<HWND> unseen; // told to go down on their way to another size, and called back before they did
    for (const auto& [seq, h] : mine) {
        const bool away = !IsIconic(h) && !SlideOf(h) && (glide_.Away(h) || glide_.Veiled(h));
        const auto on = std::ranges::find_if(flights_, [h](const Flight& f) { return f.window == h; });
        const bool sinks = !IsIconic(h) && glide_.GoingDown(h); // told to, and not down yet
        if (!IsIconic(h) && !sinks && IsWindowVisible(h) && on == flights_.end()) {
            if (away)
                glide_.Reveal(h, true);
            continue; // Windows or its app brought it back a moment ago: it is seen already
        }
        const Pose* from = nullptr;
        if (fly)
            if (auto it = fly->find(h); it != fly->end())
                from = &it->second;
        // Still on its way into the strip: it turns round where it is.
        Pose turned;
        float begun = 0;
        if (auto f = std::ranges::find_if(flights_, [h](const Flight& x) { return x.window == h && x.toStrip && !x.hold && x.drawn; });
            f != flights_.end() && from) {
            turned = f->at;
            begun = f->scale;
            from = &turned;
        }
        if (away && on != flights_.end() && on->toStrip) { // its picture is all there is to see of it: from where that is
            turned = on->drawn ? on->at : on->place;
            begun = on->drawn ? on->scale : 0;
            from = &turned;
        }
        std::wstring key;
        auto picture = from && (away || !up.contains(h)) ? PictureOf(h, parked_[h].key, key) : nullptr;
        DropFlights([&](const Flight& f) { return f.window == h; });
        if (!picture || !picture->ok || !IsWindow(h)) {
            if (away)
                glide_.Reveal(h, true);
            continue;
        }
        if (away) {
            unseen.push_back(h);
            glide_.Land(h, true); // to its place under it
        }
        Flight f{h, picture, key, {}, {}, false, *from, PlacePose(parked_[h].frame), 0, 0, false, activate && h == front};
        f.batch = batch;
        f.at = f.from;
        f.to = parked_[h].frame;
        f.begun = begun;
        if (key.starts_with(L"stage|w|"))
            SetLarge(f, f.to);
        else
            MakeStand(f);
        const Picture& pic = pictures_[h]; // kept smaller than the window (kLargeOld): it would be seen to get sharp as it lands
        f.look = f.stand || !f.large || pic.old || (pic.large && pic.full.cx > pic.large->width + 2);
        flights_.push_back(std::move(f));
        flying = true;
    }
    // The front one first, the others after it, one by one.
    int nth = 0;
    for (const auto& [seq, h] : std::views::reverse(mine))
        for (Flight& f : flights_)
            if (f.window == h && f.batch == batch) {
                f.elapsed = -kStageStaggerMs * (inMs_ / kStageInMs) * std::min(h == front ? 0 : ++nth, kStageStaggerMost);
                // (One that comes back maximized fills what Windows gives it.)
                WINDOWPLACEMENT wp{sizeof(wp)};
                const bool fills = IsZoomed(h) || (GetWindowPlacement(h, &wp) && restores::Maximized(h, wp) && !tiles_.contains(h));
                f.bare = fills;
                glide_.Expect(h, fills || IsRectEmpty(&f.to) ? std::nullopt : std::optional(f.to));
                if (f.unseen = IsIconic(h) || glide_.GoingDown(h); f.unseen) // up at once, unseen: drawn by the time its picture lands
                    EnqueueAction({Action::Kind::ShowUnseen, h});
                f.unseen |= std::ranges::find(unseen, h) != unseen.end();
            }
    // The front one last: drawn over the others, as its window comes up over theirs.
    std::ranges::stable_partition(flights_, [&](const Flight& f) { return f.batch != batch || f.window != front; });
    if (flying)
        Launch();
    const ULONGLONG now = GetTickCount64();
    for (const auto& [seq, h] : mine) {
        parked_.erase(h);
        if (Flying(h))
            restoring_[h] = now; // wait out the flight until StepFlight triggers restore
        else
            UnparkDirect(h, h != front && !up.contains(h), now);
    }
    if (!front)
        return;
    parked_.erase(front);
    if (!Flying(front) && (activate || IsIconic(front)))
        EnqueueAction({activate ? Action::Kind::Activate : Action::Kind::ShowQuietly, front});
    if (!mine.empty()) {
        // The others come back asynchronously: `front` goes on top again once they have.
        raise_ = front;
        raiseActivate_ = false;
        SetTimer(surface_.Hwnd(), kRaiseTimer, kRaiseMs, nullptr);
    }
}

void StageManager::RestoreAll(bool down)
{
    LetMinimize();
    suspendedState_ = {};
    openIntent_.Cancel();
    std::unique_lock lk(actionLock_);
    actions_.clear();
    lk.unlock();
    // Windows laid out beside each other go back to the places they had.
    EndLink(false);
    glide_.StopAll();
    StopSlides();
    std::unordered_map<HWND, Own> homes;
    for (const auto& [h, t] : tiles_)
        if (const auto own = own_.find(h); !t.free && own != own_.end() && IsWindow(h))
            homes[h] = own->second;
    if (down)
        ToMiddle(homes);
    tiles_.clear();
    own_.clear();
    left_.clear();
    alone_ = {};
    if (!down)
        for (const auto& [h, own] : homes)
            if (!parked_.contains(h) && (!IsIconic(h) || Flying(h)))
                SendHome(h, own);
    ReleaseUp();
    if (down)
        AllDown(homes);
    items_.clear();
    excludedWindows_.clear();
    higherIntegrityLogged_.clear();
    shrinkAfterFlight_ = false;
    ++batch_;
    // Pictures on their way back: their windows come up now.
    for (Flight& f : flights_)
        if (!down && !f.toStrip && !f.restored && IsWindow(f.window)) {
            SetTransitions(f.window, true);
            ShowQuietly(f.window);
        }
    DropFlights([](const Flight&) { return true; });
    flight_.Hide(false);
    for (HWND h : ParkedInOrder()) {
        if (!IsWindow(h))
            continue;
        SetTransitions(h, true);
        const auto own = homes.find(h);
        if (down)
            SendDown(h, own != homes.end() ? &own->second : nullptr);
        else if (own != homes.end())
            SendHome(h, own->second);
        else if (IsIconic(h))
            ShowQuietly(h);
    }
    parked_.clear();
    recent_.clear();
    stage_.clear();
    pending_.clear();
    if (down)
        KeepPictures();
    else
        ForgetPictures(true);
    NotifyStateChanged();
    Rebuild();
}

void StageManager::ForgetPictures(bool keepFlying)
{
    const auto kept = [&](HWND h) { return keepFlying && Flying(h); };
    for (const auto& [h, p] : pictures_)
        if (p.gen && !kept(h))
            ForgetImages(L"stage|w|" + std::to_wstring(reinterpret_cast<uintptr_t>(h)) + L"|" + std::to_wstring(p.gen), true);
    std::erase_if(pictures_, [&](const auto& kv) { return !kept(kv.first); });
    for (const auto& [app, ph] : placeholders_)
        ForgetImages(L"stage|p|" + app, false);
    placeholders_.clear();
}

bool StageManager::IsHigherIntegrity(HWND window, const std::wstring& appKey)
{
    if (!WindowHasHigherIntegrity(window))
        return false;
    if (higherIntegrityLogged_.insert(window).second)
        Log(L"stage: skip %s (%p): higher integrity level (UIPI)", appKey.c_str(), window);
    return true;
}

void StageManager::UnparkDirect(HWND h, bool showQuietly, ULONGLONG now)
{
    if (!minimizeToStrip_ || !HasPicture(h))
        SetTransitions(h, true);
    if (IsIconic(h) || glide_.GoingDown(h))
        restoring_[h] = now, showQuietly = true;
    if (showQuietly && IsWindow(h))
        EnqueueAction({Action::Kind::ShowQuietly, h});
}

bool StageManager::IsRestoring(HWND window, ULONGLONG now) const
{
    const auto it = restoring_.find(window);
    const bool hasEntry = it != restoring_.end();
    const uint64_t ageMs = hasEntry && now >= it->second ? now - it->second : 0;
    return glide_.ComingUp(window) || ShouldWaitStageRestore(hasEntry, ageMs, kSettleMs, FlyingFromStrip(window));
}

void StageManager::PruneRestoring(ULONGLONG now)
{
    // Still down long after it was told to come up (a busy app): told once more, before it is taken for one the user
    // put away and goes back into the strip.
    for (auto& [h, since] : restoring_)
        if (IsWindow(h) && IsIconic(h) && !FlyingFromStrip(h) && now - since > kSettleMs && asked_.insert(h).second) {
            Log(L"stage: %p did not come up, told again", h);
            since = now;
            EnqueueAction({Action::Kind::ShowQuietly, h});
        }
    std::erase_if(asked_, [this](HWND h) { return !IsWindow(h) || !IsIconic(h) || !restoring_.contains(h); });
    std::erase_if(restoring_, [this, now](const auto& kv) {
        const bool turning = glide_.ComingUp(kv.first) || glide_.GoingDown(kv.first);
        return !IsWindow(kv.first) || !IsWindowVisible(kv.first) || (!IsIconic(kv.first) && !turning) ||
               (!FlyingFromStrip(kv.first) && now - kv.second > kSettleMs);
    });
}

void StageManager::ApplyShrinkResult(const WindowSnapshots::Result& r)
{
    auto it = pictures_.find(r.window);
    if (it == pictures_.end())
        return;
    if (it->second.gen == r.shrinkGen && r.large.ok && Flying(r.window))
        shrinkAfterFlight_ = true;
    if (it->second.gen == r.shrinkGen && r.large.ok && !Flying(r.window)) {
        it->second.large = std::make_shared<const WindowPicture>(r.large);
        it->second.shrinkingGen = 0;
        flight_.ForgetImage(L"stage|w|" + std::to_wstring(reinterpret_cast<uintptr_t>(r.window)) + L"|" + std::to_wstring(it->second.gen) + L"|L");
    } else if (it->second.shrinkingGen == r.shrinkGen) {
        it->second.shrinkingGen = 0;
    }
}

void StageManager::ScheduleOldLargeShrinks()
{
    shrinkAfterFlight_ = false;
    std::vector<std::pair<ULONGLONG, HWND>> full;
    for (const auto& [h, q] : pictures_)
        if (q.large && std::max(q.large->width, q.large->height) > kLargeOld)
            full.emplace_back(q.taken, h);
    std::ranges::sort(full, std::greater<>());
    static const size_t kept = [] {
        MEMORYSTATUSEX ms{sizeof(ms)};
        return GlobalMemoryStatusEx(&ms) && ms.ullTotalPhys >= (12ull << 30) ? kLargeKept + 2 : kLargeKept;
    }();
    for (size_t i = Lean() ? kLargeKept / 2 : kept; i < full.size(); ++i) {
        Picture& q = pictures_[full[i].second];
        if (!q.large || q.shrinkingGen == q.gen)
            continue;
        if (Flying(full[i].second)) {
            shrinkAfterFlight_ = true;
            continue;
        }
        q.shrinkingGen = q.gen;
        SnapshotsOf(full[i].second).RequestShrink(full[i].second, q.gen, q.large, kLargeOld);
    }
}

void StageManager::PictureTaken()
{
    std::vector<WindowSnapshots::Result> taken = snapshots_.Take();
    std::ranges::move(moreSnapshots_.Take(), std::back_inserter(taken));
    for (WindowSnapshots::Result& r : taken) {
        if (r.shrinkGen != 0) {
            if (!TakeKept(r))
                ApplyShrinkResult(r);
            continue;
        }
        if (!Active() || !IsWindow(r.window))
            continue;
        if (heldMinimize_.window == r.window && !r.picture.ok)
            LetMinimize();
        if (r.requestId == kUnseenLook &&
            (!r.picture.ok || !r.large.ok ||
             (StageEmptyPicture(r.large.image.Data(), r.large.image.width, r.large.image.height, size_t(r.large.image.width) * 4)))) {
            Log(L"stage: no picture of %p while it is unseen", r.window);
            continue; // it is seen as it lands
        }
        if (r.requestId != kSeenLook && Empty(r))
            continue;
        if (parked_.contains(r.window))
            Log(L"stage: picture of %p %s", r.window,
                r.picture.ok ? (std::to_wstring(r.picture.width) + L"x" + std::to_wstring(r.picture.height)).c_str() : L"(none)");
        if (!r.picture.ok) {
            // None taken (or a blank one): an earlier picture flies, if there is one; otherwise back off retries.
            auto old = pictures_.find(r.window);
            const bool hadPicture = old != pictures_.end() && old->second.picture && old->second.picture->ok;
            if (!hadPicture) {
                Picture& p = pictures_[r.window];
                ++p.misses;
                p.taken = GetTickCount64();
            }
            PutDown(r.window, hadPicture);
            continue;
        }
        Picture& p = pictures_[r.window];
        if (p.gen)
            ForgetImages(L"stage|w|" + std::to_wstring(reinterpret_cast<uintptr_t>(r.window)) + L"|" + std::to_wstring(p.gen), true);
        p.picture = std::make_shared<const WindowPicture>(std::move(r.picture));
        p.full = r.large.ok ? SIZE{r.large.width, r.large.height} : SIZE{}; // (kLargeMax: larger than any screen it is used on)
        p.large = r.large.ok ? std::make_shared<const WindowPicture>(std::move(r.large)) : nullptr;
        p.gen = ++pictureGen_;
        p.shrinkingGen = 0;
        p.taken = p.seen = GetTickCount64();
        p.misses = 0;
        p.old = false;
        if (r.requestId == kSeenLook)
            SeenKept(r.window, p.picture, p.gen);
        if (minimizeToStrip_ && Active() && up_.contains(r.window))
            SetTransitions(r.window, false);
        ScheduleOldLargeShrinks();
        PutDown(r.window, true);
        if (heldMinimize_.window == r.window)
            LetMinimize();
    }
    surface_.Invalidate();
}

} // namespace wuyou
