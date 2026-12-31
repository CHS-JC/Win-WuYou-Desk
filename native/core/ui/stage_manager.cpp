#include "ui/edge_dock.h"
#include "ui/stage_manager.h"

#include "log.h"
#include "shell/games.h"
#include "shell/patient_call.h"
#include "shell/restores_as.h"
#include "shell/shell_taskbar.h"
#include "shell/stage_order.h"
#include "ui/draw_device.h"
#include "ui/window_place.h"

#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <ranges>
#include <unordered_map>
#include <utility>

namespace wuyou {

namespace {

constexpr size_t kFlightImages = 256ULL * 1024 * 1024; // a 4K screen of windows is 33 MB, twice as they slide
constexpr UINT WM_STAGE_PICTURE = WM_APP + 0x5C; // a window's picture was taken
constexpr ULONGLONG kYieldMs = 2500;             // YieldStrip: for the windows of a pick, slow ones too
constexpr float kCloseHitR = 14;                 // DIP

bool KeyMatchesWindow(const std::wstring& key, const std::wstring& suffix) { return key.size() > suffix.size() && key.ends_with(suffix); }

} // namespace

StageManager::StageManager(HINSTANCE instance, TaskModel& tasks, std::wstring displayId)
    : tasks_(tasks),
      surface_(instance, L"WuYou Work&Flow", false),
      flight_(instance, L"WuYou Stage Flight", false, 0, false, true),
      snapshots_(surface_.Hwnd(), WM_STAGE_PICTURE, &DrawDevice::Put),
      moreSnapshots_(surface_.Hwnd(), WM_STAGE_PICTURE, &DrawDevice::Put),
      fan_(instance),
      displayId_(std::move(displayId)),
      actionWorker_([this] { ActionWorker(); }),
      glide_(surface_.Hwnd(), kGlidedMessage)
{
    surface_.SetGlassless(true);
    flight_.SetGlassless(true);
    flight_.SetUnderGlass(true);
    flight_.SetImageRoom(kFlightImages);
    flight_.paint = [this](Canvas& c) { PaintFlights(c); };
    flight_.onPresented = [this] { FlightShown(); };
    catch_.twice = [this](POINT at) { TurnOnTitle(at); };
    flight_.message = [this](UINT m, WPARAM w, LPARAM, LRESULT&) {
        if (m == kReleaseMessage) {
            RunReleases();
            return true;
        }
        if (m == WM_TIMER && w == kSoonTimer) {
            KillTimer(flight_.Hwnd(), kSoonTimer);
            SeenSoon(nullptr);
            return true;
        }
        if (m == WM_TIMER && w == kPaceTimer) {
            KillTimer(flight_.Hwnd(), kPaceTimer);
            if (flights_.empty() && slides_.empty())
                Pace(false);
            return true;
        }
        if (m != WM_TIMER || w != kFlightTimer)
            return false;
        KillTimer(flight_.Hwnd(), kFlightTimer);
        if (flights_.empty() && slides_.empty()) {
            flight_.Hide(false); // idle for a while: its buffers go
            flight_.ForgetImages();
            PruneSurfaceCaches();
        }
        SyncWatchTimer(GetTickCount64());
        return true;
    };
    fan_.onPick = [this](HWND window, const RECT& picture, bool add) { PickFromFan(window, picture, add); };
    fan_.onDrag = [this](HWND window, const RECT& picture) { return CarryFromFan(window, picture); };
    fan_.onCarry = [this](UINT m, WPARAM w) { return CarryByFan(m, w); };
    surface_.paint = [this](Canvas& c) { Paint(c); };
    surface_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); };
    if (FAILED(CoCreateInstance(CLSID_VirtualDesktopManager, nullptr, CLSCTX_ALL, IID_PPV_ARGS(desktops_.put()))))
        desktops_ = nullptr;
}

StageManager::~StageManager()
{
    if (reserved_) {
        APPBARDATA abd{sizeof(abd)};
        abd.hWnd = surface_.Hwnd();
        reserving_ = true;
        AppBarMessage(ABM_REMOVE, abd);
    }
    // The windows outlive the state they draw, and tearing that down (the COM release) can pump a paint.
    surface_.paint = nullptr;
    surface_.message = nullptr;
    PatientFrames(nullptr, 0);
    flight_.paint = nullptr;
    flight_.message = nullptr;
    fan_.onPick = nullptr;
    fan_.onDrag = nullptr;
    fan_.onCarry = nullptr;
    std::unique_lock lk(actionLock_);
    actionStop_ = true;
    lk.unlock();
    actionCv_.notify_all();
    if (actionWorker_.joinable())
        actionWorker_.join();
}

// ---- the stage ---------------------------------------------------------------------------------

void StageManager::ReleaseExcludedUpWindows()
{
    if (up_.empty())
        return;
    const std::vector<TaskItem> snapshot = tasks_.Snapshot(true);
    std::unordered_set<HWND> excludedHwnds;
    for (const TaskItem& t : snapshot)
        if (StageAppExcluded(excluded_, t.key))
            excludedHwnds.insert(t.windows.begin(), t.windows.end());
    for (auto it = up_.begin(); it != up_.end();) {
        if (excludedHwnds.contains(it->first)) {
            SetTransitions(it->first, true);
            it = up_.erase(it);
        } else {
            ++it;
        }
    }
}

void StageManager::SetExcluded(std::vector<std::wstring> apps)
{
    const bool changed = apps != excluded_;
    if (changed)
        excluded_ = std::move(apps);
    if (suspended_)
        return;
    // Anything an excluded app already put away comes back and leaves the stage model. The sweep
    // also runs when the list did not change, since saved state may hold entries from before.
    bool touched = false;
    Set release;
    for (const auto& [h, p] : parked_)
        if (StageAppExcluded(excluded_, p.key) && !HasKey(release, p.key))
            release.push_back(p.key);
    if (!release.empty()) {
        Unpark(release, nullptr, false, nullptr, false);
        touched = true;
    }
    touched |= std::erase_if(stage_, [&](const std::wstring& key) { return StageAppExcluded(excluded_, key); }) > 0;
    for (Set& set : recent_)
        touched |= std::erase_if(set, [&](const std::wstring& key) { return StageAppExcluded(excluded_, key); }) > 0;
    touched |= std::erase_if(recent_, [](const Set& set) { return set.empty(); }) > 0;
    touched |= std::erase_if(pending_, [&](const std::wstring& key) { return StageAppExcluded(excluded_, key); }) > 0;
    const size_t beforeUp = up_.size();
    ReleaseExcludedUpWindows();
    touched |= up_.size() != beforeUp;
    if (!changed && !touched)
        return;
    openIntent_.Cancel();
    NotifyStateChanged();
    Update(tasks_.Snapshot(true));
    Rebuild();
}

void StageManager::SetSuspended(bool suspended)
{
    if (suspended == suspended_)
        return;
    if (suspended) {
        StageDisplaySavedState saved = enabled_ ? ExportState() : StageDisplaySavedState{};
        suspended_ = true;
        for (UINT_PTR id : {kWatchTimer, kDownTimer, kRaiseTimer, kHideTimer})
            KillTimer(surface_.Hwnd(), id);
        KillTimer(flight_.Hwnd(), kFlightTimer);
        watchMs_ = 0;
        raise_ = nullptr;
        raiseActivate_ = false;
        shown_ = inside_ = tracking_ = false;
        fan_.Close();
        peek_ = {};
        coveredAt_ = 0;
        desktopStow_ = {};
        CancelDrag();
        CancelCarry();
        RestoreAll();
        home_.clear();
        primed_ = primedShown_ = nullptr;
        primedPicture_ = nullptr;
        SeenSoon(nullptr);
        alone_ = {};
        tall_.clear();
        surface_.Hide(false);
        UpdateReserve();
        suspendedState_ = std::move(saved);
        return;
    }
    suspended_ = false;
    StageDisplaySavedState state = std::move(suspendedState_);
    suspendedState_ = {};
    if (!enabled_ || !monitor_)
        return;
    LoadState(state);
    Update(tasks_.Snapshot(true));
    SyncWatchTimer(GetTickCount64());
}

void StageManager::SetEnabled(bool on)
{
    if (on == enabled_ && applied_)
        return;
    const bool turned = std::exchange(applied_, true); // not as WuYou starts, or a screen comes
    enabled_ = on;
    laidArea_ = {};
    if (suspended_) {
        if (!on)
            RestoreAll();
        return;
    }
    openIntent_.Cancel();
    pressed_ = -1;
    fan_.Close();
    if (!on && (dragWindow_ || dragHover_ >= 0))
        CancelDrag();
    if (!on)
        CancelCarry();
    if (on) {
        stage_.clear();
        pending_.clear();
        watchMs_ = 0;
        Log(L"stage: on (%s, %s), %zu window(s) waiting from before", onRight_ ? L"right" : L"left", autoHide_ ? L"auto-hidden" : L"always shown",
            parked_.size());
        // Turned on by the user, it begins with a clean screen: every window goes to a card, once, and none takes the stage first.
        clearing_ = turned;
        Update(tasks_.Snapshot(true));
        TakeMinimized();
        if (std::exchange(clearing_, false)) {
            Stage(Set{}, false, nullptr, false);
            goneUntil_ = GetTickCount64() + kClearedMs;
        }
        TendMiddle();
        Rebuild(); // its place at the screen's edge, also with no card yet
        SyncWatchTimer(GetTickCount64());
    } else {
        above_.clear();
        KillTimer(surface_.Hwnd(), kWatchTimer);
        watchMs_ = 0;
        const size_t n = parked_.size();
        RestoreAll(true); // and it ends with one: what waits on cards stays minimized, the rest goes into the taskbar
        Log(L"stage: off, %zu window(s) of its cards minimized", n);
        UpdateReserve();
    }
}

void StageManager::SetOnRight(bool onRight)
{
    if (onRight == onRight_)
        return;
    onRight_ = onRight;
    // It comes out again on the other side.
    shown_ = false;
    fan_.Close();
    peek_ = {};
    surface_.Hide(false);
    Rebuild();
}

void StageManager::SetBarEdge(BarEdge edge)
{
    if (edge == barEdge_)
        return;
    barEdge_ = edge;
    coveredAt_ = 0;
    Rebuild();
}

void StageManager::SetAutoHide(bool autoHide)
{
    if (autoHide == autoHide_)
        return;
    autoHide_ = autoHide;
    peek_ = {};
    Log(L"stage: %s", autoHide ? L"auto-hidden" : L"always shown");
    UpdateReserve();
    if (Active())
        Watch();
}

void StageManager::SetScrollWrap(bool on)
{
    if (on == scrollWrap_)
        return;
    scrollWrap_ = on;
    scroll_.SetWrap(on);
    scroll_.Fit(scrollCount_, size_t(Capacity()));
    Rebuild(false);
}

void StageManager::SetMinimizeToStrip(bool on)
{
    if (on == minimizeToStrip_)
        return;
    minimizeToStrip_ = on;
    ReleaseUp();
    SyncWatchTimer(GetTickCount64());
    Log(L"stage: minimized windows %s", on ? L"go to the strip" : L"stay minimized");
}

void StageManager::SetMonitor(HMONITOR monitor, bool refresh)
{
    const bool changed = monitor != monitor_;
    if (!changed && !refresh)
        return;
    monitor_ = monitor;
    coveredAt_ = 0;
    fan_.Close();
    if (changed && Active() && monitor_)
        Update(tasks_.Snapshot(true));
    Rebuild();
    if (changed && Active() && monitor_)
        Watch();
}

void StageManager::ForgetWindowPicture(HWND window)
{
    if (auto it = pictures_.find(window); it != pictures_.end()) {
        if (it->second.gen)
            ForgetImages(L"stage|w|" + std::to_wstring(reinterpret_cast<uintptr_t>(window)) + L"|" + std::to_wstring(it->second.gen), true);
        pictures_.erase(it);
    }
}

void StageManager::ReleaseWindow(HWND window)
{
    if (!window)
        return;
    bool changed = false;
    if (up_.erase(window) > 0) {
        SetTransitions(window, true);
        changed = true;
    }
    if (parked_.erase(window) > 0) {
        SetTransitions(window, true);
        changed = true;
    }
    restoring_.erase(window);
    above_.erase(window);
    tiles_.erase(window);
    own_.erase(window);
    left_.erase(window);
    short_.erase(window);
    StopMove(window);
    glide_.Forget(window);
    asked_.erase(window);
    if (linked_ == window)
        EndLink(false);
    if (DropFlights([window](const Flight& f) { return f.window == window; }) > 0)
        changed = true;
    ForgetWindowPicture(window);
    home_.erase(window);
    if (dragWindow_ == window)
        CancelDrag();
    const std::wstring suffix = WindowKey(L"", window);
    auto matches = [&suffix](const std::wstring& key) { return KeyMatchesWindow(key, suffix); };
    changed |= std::erase_if(stage_, matches) > 0;
    changed |= std::erase_if(pending_, matches) > 0;
    for (Set& set : recent_)
        changed |= std::erase_if(set, matches) > 0;
    changed |= std::erase_if(recent_, [](const Set& set) { return set.empty(); }) > 0;
    if (!changed)
        return;
    Rebuild();
    NotifyStateChanged();
}

void StageManager::ReleaseMovedOffWindows()
{
    if (!monitor_)
        return;
    std::vector<HWND> moved;
    auto collect = [&](HWND h) {
        if (h != dragWindow_ && IsWindow(h) && IsWindowVisible(h) && !IsIconic(h) && !OnMonitor(h, monitor_) && std::ranges::find(moved, h) == moved.end())
            moved.push_back(h);
    };
    for (const auto& [h, frame] : up_)
        collect(h);
    for (const auto& [h, p] : parked_)
        collect(h);
    for (const TaskItem& t : items_)
        if (HasKey(stage_, t.key))
            for (HWND h : t.windows)
                collect(h);
    for (HWND h : moved)
        ReleaseWindow(h);
}

// A window closed leaves nothing behind: opened again, it is one like any other, not in the set it was in. Closed is one that
// is gone, and one its app keeps unseen (in the tray) once it stays so; some hide their window for a moment as they change it.
void StageManager::NoteClosed(const std::vector<TaskItem>& before)
{
    const ULONGLONG now = GetTickCount64();
    for (const TaskItem& t : before)
        for (HWND h : t.windows) {
            if (!IsWindow(h))
                std::erase(stage_, t.key);
            else if (!IsWindowVisible(h))
                unseen_.try_emplace(h, now);
        }
}

// Best while it is still unseen: it gets its own size back, where the set had given it another.
void StageManager::TendClosed()
{
    const ULONGLONG now = GetTickCount64();
    std::vector<HWND> closed;
    std::erase_if(unseen_, [&](const auto& u) {
        const auto& [h, since] = u;
        const bool window = IsWindow(h);
        if (window && now - since < kClosedMs) {
            if (!IsWindowVisible(h))
                return false;
            if (InStage(h))
                overSince_ = 1; // it only changed itself: the others make room for it again at once
            return true;
        }
        if (window)
            closed.push_back(h);
        return true;
    });
    for (HWND h : closed) {
        const auto own = own_.find(h);
        const Own was = own != own_.end() ? own->second : Own{};
        Log(L"stage: %p was closed, and is a window like any other the next time", h);
        if (alone_.window == h)
            alone_ = {};
        ReleaseWindow(h);
        if (!was.maximized && !IsRectEmpty(&was.frame))
            PlaceHidden(h, was.frame, was.border);
    }
}

void StageManager::ProcessOpenIntent()
{
    Set opened, openedApps;
    const std::vector<TaskItem> items = items_; // the virtual desktop check may let an Update replace items_
    for (const TaskItem& t : items) {
        if (!openIntent_.Matches(AppKeyOf(t.key), GetTickCount64()))
            continue;
        for (HWND h : t.windows) {
            BOOL here = TRUE;
            if (IsWindow(h) && IsWindowVisible(h) && OnMonitor(h, monitor_) && !Transient(h) &&
                (!desktops_ || FAILED(desktops_->IsWindowOnCurrentVirtualDesktop(h, &here)) || here)) {
                opened.push_back(t.key);
                if (!HasKey(openedApps, AppKeyOf(t.key)))
                    openedApps.push_back(AppKeyOf(t.key));
            }
        }
    }
    if (opened.empty())
        return;
    // Only these launches are done: another app added meanwhile still waits for its window.
    for (const std::wstring& app : openedApps)
        openIntent_.Done(app);
    pending_ = opened;
    pendingUntil_ = GetTickCount64() + kPendingMs;
    Stage(opened, true, nullptr, false, nullptr, true);
}

void StageManager::BuildTaskItems(const std::vector<TaskItem>& items, HWND root)
{
    // Window by window: each its own item, so that an app's windows can be on the stage and on
    // cards of their own. Excluded apps never enter the stage model at all.
    items_.clear();
    excludedWindows_.clear();
    dockedOut_.clear();
    std::erase_if(beside_, [](HWND h) { return !IsWindow(h); });
    size_t totalWindows = 0;
    for (const TaskItem& t : items)
        totalWindows += t.windows.size();
    items_.reserve(totalWindows);
    for (const TaskItem& t : items) {
        // Games too: their windows stay on the screen, whatever opens.
        if (StageAppExcluded(excluded_, t.key) || std::ranges::any_of(t.windows, IsGameWindow)) {
            // Never put away, but still a window the strip keeps out of the way of.
            excludedWindows_.insert(excludedWindows_.end(), t.windows.begin(), t.windows.end());
            continue;
        }
        const bool rootHere = std::ranges::find(t.windows, root) != t.windows.end();
        const TaskItem base{L"", t.name, t.pinned, t.pinIndex, {}, false, t.attention, t.badge, t.iconVersion, false};
        for (HWND h : t.windows) {
            if (EdgeDocked(h)) { // at the screen's edge: no part of the stage
                if (reinterpret_cast<INT_PTR>(GetPropW(h, detail::kDockedMark)) == detail::kDockedSeen)
                    dockedOut_.push_back(h);
                continue;
            }
            // (A dialog that asks for a file is another program's, though a window by itself: it takes no stage.)
            if (IsHigherIntegrity(h, t.key) || IsAuxiliaryUpdaterWindow(h) || GetPropW(h, detail::kPickForMark) || BoxBeside(h, t)) {
                excludedWindows_.push_back(h);
                continue;
            }
            TaskItem w = base;
            w.key = WindowKey(t.key, h);
            w.windows.push_back(h);
            // In front: the window itself, or the app's most recent one when what is in front is not one of them.
            w.active = t.active && (rootHere ? h == root : h == t.windows.front());
            items_.push_back(std::move(w));
        }
    }
}

void StageManager::Update(const std::vector<TaskItem>& items)
{
    if (!Active())
        return;
    HWND fg = GetForegroundWindow();
    HWND root = fg ? GetAncestor(fg, GA_ROOTOWNER) : nullptr;
    UpdateIconVersions(items);
    const std::vector<TaskItem> before = std::exchange(items_, {});
    BuildTaskItems(items, root);
    NoteClosed(before);
    TendClosed();
    TendAbove();
    restores::Forget();
    coveredAt_ = 0; // windows moved: look again
    // A window put away that came back some other way (the bar, Alt+Tab, a notification) keeps its place
    // in its set for a moment: in front, it brings the rest of its set back with it.
    std::wstring cameBack;
    if (root && !IsIconic(root))
        if (auto it = parked_.find(root); it != parked_.end())
            cameBack = it->second.key;
    Prune(cameBack);
    std::erase_if(stage_, [&](const std::wstring& k) { return std::ranges::any_of(parked_, [&](const auto& kv) { return kv.second.key == k; }); });
    ReleaseMovedOffWindows();
    ProcessOpenIntent();
    AdoptMinimized();
    if (!pending_.empty() && GetTickCount64() > pendingUntil_)
        pending_.clear();
    auto active = std::ranges::find_if(items_, [](const TaskItem& t) { return t.active; });
    // A window in front, on this screen, of an app not on the stage: its set takes the stage. Not
    // while a set picked in the strip is on its way to the front.
    const bool leaving = clearing_ || (root && GetTickCount64() < goneUntil_ && parked_.contains(root)); // put away just now, not down yet
    if (!leaving && active != items_.end() && root && root != dragWindow_ && !IsIconic(root) && OnMonitor(root, monitor_) && !Transient(root)) {
        if (pending_.empty() || HasKey(pending_, active->key)) {
            pending_.clear();
            if (!HasKey(stage_, active->key)) {
                // A window of an app on the stage, new or back by itself: it lies over that, and nothing goes or makes room for
                // it, as anywhere in Windows (a picture opened in a chat had the chat put away). A window waiting in the strip
                // with one of another app, or of an app that is not here: its set takes the stage.
                const Set own = SetOf(active->key);
                const bool guest = guest_.window == root && GetTickCount64() < guest_.until && arrange_ && StageHasWindows();
                const bool mixed = std::ranges::any_of(own, [&](const std::wstring& k) { return AppKeyOf(k) != AppKeyOf(active->key); });
                const HWND base = guest || mixed ? nullptr : BaseOf(*active, root);
                const bool join = guest || base;
                const Set keys = guest ? Set{active->key} : own;
                // The rest of its set flies out of its card, as if the card had been clicked.
                const std::unordered_map<HWND, Pose> from = CardPoses(keys, root);
                if (onWindowClaimed)
                    onWindowClaimed(root);
                // Let go there by the user, it gets a place beside the others.
                const bool lay = guest && std::ranges::any_of(WindowsOf(stage_), [&](HWND h) { return Sizable(h); });
                if (base) {
                    Log(L"stage: %p lies over %p, whose app opened it", root, base);
                    for (const TaskItem& t : items_)
                        if (HasKey(keys, t.key))
                            for (HWND h : t.windows)
                                if (h != base)
                                    above_[h] = base, tiles_.erase(h);
                }
                if (guest)
                    dropped_ = {root}, droppedAt_ = guest_.at;
                Stage(keys, join, root, false, &from, lay);
                if (guest) {
                    dropped_.clear();
                    guest_ = {};
                }
                if (!Moving(root) && !Flying(root))
                    MoveBeside(root); // a window taking the stage over the strip moves beside it
            }
        }
    }
    if (!cameBack.empty() && std::ranges::none_of(parked_, [&](const auto& kv) { return kv.second.key == cameBack; }))
        RemoveKeysFromRecent(Set{cameBack}); // up on its own, not in front: no longer waiting
    AdoptMinimized(); // the stage's windows as they are now, ready to be minimized
    if (arrange_)
        for (const TaskItem& t : items_)
            for (HWND h : t.windows)
                glide_.Learn(h); // the least size each takes, known before it is laid out
    TendStrays();
    TendTiles();
    Rebuild();
}

// A card picked: its windows take the stage (add: join it), the set as the user made it, `front` of them in front.
void StageManager::Pick(const Set& picked, bool add, HWND front, const std::unordered_map<HWND, Pose>* fly, bool again)
{
    const Set keys = picked; // of an entry the calls below may take away
    const bool made = add && !again && StageHasWindows(); // brought together with the windows there: laid out with them
    if (keys.empty())
        return;
    if (front && std::ranges::none_of(keys, [&](const std::wstring& k) { return k == WindowKey(AppKeyOf(k), front); }))
        front = nullptr; // not one of those coming: the most recent of them goes in front
    pending_ = keys;
    pendingUntil_ = GetTickCount64() + kPendingMs;
    HoldStageDesktopStow(desktopStow_);
    if (!add || !shown_)
        yields_ = GetTickCount64() + kYieldMs + ULONGLONG(inMs_);
    hover_ = pressed_ = -1;
    // Where the cards' pictures are now (in the strip, or carried out of it): they fly from there.
    std::unordered_map<HWND, Pose> from = CardPoses(keys, nullptr);
    if (fly)
        for (const auto& [h, pose] : *fly)
            from[h] = pose;
    // A card not out (the strip tucked away, the bar's click): from the screen's edge on the strip's side.
    for (const auto& [h, p] : parked_)
        if (std::wstring key; HasKey(keys, p.key) && !from.contains(h)) {
            const auto picture = PictureOf(h, p.key, key);
            if (!picture || !picture->ok)
                continue;
            Pose edge = EdgePose();
            const WindowPicture& w = *picture;
            const float k = std::min(kBoxW / float(std::max(1, w.width)), kBoxH / float(std::max(1, w.height)));
            const float hw = float(w.width) * k / 2, hh = float(w.height) * k / 2;
            edge.rect = D2D1::RectF(edge.cx - hw, edge.cy - hh, edge.cx + hw, edge.cy + hh);
            from[h] = edge;
        }
    pendingUntil_ += ULONGLONG(inMs_);
    Stage(keys, add, front, !again, &from, made);
    Rebuild();
}

void StageManager::OpenInCurrentGroup(const std::wstring& app, const std::function<void()>& launch)
{
    if (!Active() || app.empty() || StageAppExcluded(excluded_, app))
        return; // excluded apps are left where they are (their own open command still works)
    Update(tasks_.Snapshot(true)); // the menu's snapshot may already be out of date
    Set keys;
    HWND front = nullptr;
    const std::vector<TaskItem> items = items_; // the virtual desktop check may let an Update replace items_
    for (const TaskItem& t : items)
        if (AppKeyOf(t.key) == app)
            for (HWND h : t.windows) {
                BOOL here = TRUE;
                if (!IsWindow(h) || !IsWindowVisible(h) || !OnMonitor(h, monitor_) || Transient(h) ||
                    (desktops_ && SUCCEEDED(desktops_->IsWindowOnCurrentVirtualDesktop(h, &here)) && !here))
                    continue;
                keys.push_back(t.key);
                if (!front)
                    front = h;
            }
    if (!keys.empty())
        Pick(keys, true, front);
    else {
        openIntent_.Arm(app, GetTickCount64());
        launch ? launch() : tasks_.Launch(app);
    }
}

void StageManager::ToggleGroup(HWND window)
{
    if (!Active())
        return;
    Update(tasks_.Snapshot(true));
    std::wstring key;
    for (const TaskItem& t : items_)
        if (HasKey(stage_, t.key) && std::ranges::find(t.windows, window) != t.windows.end())
            key = t.key;
    if (key.empty())
        return; // the desktop, a bar, an app Work&Flow leaves alone
    if (Ground(WindowsOf(stage_)).size() > 1) {
        Log(L"stage: %s alone on the stage (shortcut)", key.c_str());
        Pick(Set{key}, false, window);
    } else if (!recent_.empty()) {
        Log(L"stage: the set put away last comes beside %s (shortcut)", key.c_str());
        Pick(Set(recent_.front()), true);
    }
}

// Minimized on the stage (setting stageMinimize): a window on the stage that is down now (it was up
// at the last look) leaves the stage and waits at the top of the strip, put away as if WuYou had
// (a pick there brings it back, where it was).
void StageManager::Minimized(HWND window)
{
    if (!minimizeToStrip_ || !Active() || !OnMonitor(window, monitor_))
        return;
    // The stage put it away itself: it waits in its set, and is no part of the stage. (Told so, it stood on the stage
    // unseen, and joined whatever set came next: windows taken apart were together again.)
    if (parked_.contains(window) || std::ranges::any_of(flights_, [window](const Flight& f) { return f.window == window && f.toStrip && !f.cover; }))
        return;
    if (!InStage(window)) {
        auto it = std::ranges::find_if(items_, [window](const TaskItem& t) { return std::ranges::find(t.windows, window) != t.windows.end(); });
        if (it == items_.end())
            return;
        stage_.push_back(it->key);
    }
    if (AdoptMinimized())
        Rebuild();
    if (!parked_.contains(window)) { // not down yet: at once when it is
        downSoon_ = GetTickCount64() + kSettleMs;
        SyncWatchTimer(GetTickCount64());
    }
}

std::vector<HWND> StageManager::ParkedInOrder() const
{
    std::vector<std::pair<uint64_t, HWND>> bySeq;
    bySeq.reserve(parked_.size());
    for (const auto& [h, p] : parked_)
        bySeq.emplace_back(p.seq, h);
    std::ranges::sort(bySeq);
    std::vector<HWND> out;
    out.reserve(bySeq.size());
    for (const auto& [seq, h] : bySeq)
        out.push_back(h);
    return out;
}

void StageManager::NotifyStateChanged()
{
    if (onStateChanged)
        onStateChanged();
}

StageDisplaySavedState StageManager::ExportState() const
{
    if (suspended_)
        return suspendedState_;
    StageDisplaySavedState state;
    for (HWND h : ParkedInOrder())
        state.parked.push_back({reinterpret_cast<uintptr_t>(h), parked_.at(h).key});
    state.sets = recent_;
    return state;
}

void StageManager::LoadState(const StageDisplaySavedState& state)
{
    for (const StageSavedWindow& w : state.parked) {
        HWND h = reinterpret_cast<HWND>(w.hwnd);
        if (!IsWindow(h) || !IsWindowVisible(h) || !IsIconic(h) || StageAppExcluded(excluded_, w.key))
            continue;
        std::wstring key = w.key;
        if (key.find(L'|') == std::wstring::npos)
            key = WindowKey(key, h); // kept by an earlier version, by app
        parked_[h] = Parked{std::move(key), ++seq_, 0, true, {}};
    }
    for (const Set& raw : state.sets) {
        Set set;
        for (const std::wstring& key : raw) {
            for (const auto& [h, p] : parked_) {
                const bool matchesKey = p.key == key || (key.find(L'|') == std::wstring::npos && AppKeyOf(p.key) == key);
                const bool seen = HasKey(set, p.key) || std::ranges::any_of(recent_, [&](const Set& prev) { return HasKey(prev, p.key); });
                if (matchesKey && !seen)
                    set.push_back(p.key);
            }
        }
        if (!set.empty()) // grouped windows stay together on one card across restarts
            recent_.push_back(std::move(set));
    }
    for (const auto& [h, p] : parked_)
        if (std::ranges::none_of(recent_, [&](const Set& set) { return HasKey(set, p.key); }))
            recent_.push_back(Set{p.key});
    for (Set& set : recent_)
        std::erase_if(set, [&](const std::wstring& k) { return std::ranges::none_of(parked_, [&](const auto& kv) { return kv.second.key == k; }); });
    std::erase_if(recent_, [](const Set& set) { return set.empty(); });
}

bool StageManager::OnTimerMessage(WPARAM w)
{
    if (w == kWatchTimer) {
        POINT p{};
        const ULONGLONG now = GetTickCount64();
        if (watchMs_ == kWatchHandMs && now - watchedAt_ < kWatchIdleMs && GetCursorPos(&p) && !EdgeAt(p, false).atEdge) {
            SyncWatchTimer(now); // only whether the pointer has come to the edge
            return true;
        }
        Watch();
        return true;
    }
    if (w == kHeldTimer) {
        LetMinimize();
        return true;
    }
    if (w == kKeptTimer) {
        ThinPictures();
        return true;
    }
    if (w == kSlideTimer) {
        StartSlides();
        return true;
    }
    if (w == kDownTimer) {
        KillTimer(surface_.Hwnd(), kDownTimer);
        std::vector<HWND> late;
        for (const auto& [h, p] : parked_)
            if (!p.down && GetTickCount64() - p.since >= kDownMs - 20)
                late.push_back(h);
        for (HWND h : late)
            PutDown(h, false); // no picture in time: it waits without one
        if (std::ranges::any_of(parked_, [](const auto& kv) { return !kv.second.down; }))
            SetTimer(surface_.Hwnd(), kDownTimer, kDownMs / 4, nullptr);
        SyncWatchTimer(GetTickCount64());
        return true;
    }
    if (w == kHideTimer) {
        KillTimer(surface_.Hwnd(), kHideTimer);
        if (shown_ && entries_.empty() && leaving_.empty()) {
            Hide(); // slides away, then comes back here
        } else if (!shown_) {
            surface_.Hide(false);
            PruneSurfaceCaches();
        }
        SyncWatchTimer(GetTickCount64());
        return true;
    }
    if (w == kRaiseTimer) {
        KillTimer(surface_.Hwnd(), kRaiseTimer);
        if (Active() && std::ranges::any_of(flights_, [](const Flight& f) { return !f.toStrip; })) {
            SetTimer(surface_.Hwnd(), kRaiseTimer, kRaiseMs / 3, nullptr); // once the last of them has landed
            return true;
        }
        if (raise_ && IsWindow(raise_) && IsWindowVisible(raise_) && !IsIconic(raise_)) {
            if (raiseActivate_)
                TaskModel::ActivateWindowDirect(raise_);
            else
                SetWindowPos(raise_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
            RaiseSet(raise_);
        }
        raise_ = nullptr;
        raiseActivate_ = false;
        return true;
    }
    return false;
}

bool StageManager::Message(UINT m, WPARAM w, LPARAM l, LRESULT& result)
{
    (void)result;
    const BusyScope busy;
    if (m == ReserveNotice() && ReserveNotice()) {
        if (w == ABN_POSCHANGED && reserved_ && !reserving_) { // another bar came, went or moved: its place asked for again
            reservedWant_ = RECT{};
            Rebuild();
        }
        return true;
    }
    if (m == kReserveMessage) {
        UpdateReserve();
        return true;
    }
    POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    switch (m) {
    case WM_STAGE_PICTURE: PictureTaken(); return true;
    case kGlidedMessage: GlideDone(); return true;
    case kZoomedMessage: TendAlone(); return true;
    case WM_TIMER: return OnTimerMessage(w);
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        // Wheel messages carry screen pixels, unlike the other Surface mouse messages.
        const POINT content = surface_.ScreenToContent(pt);
        if (!shown_ || EntryAt(content) < 0)
            return false;
        pressed_ = -1;
        if (scroll_.Wheel(GET_WHEEL_DELTA_WPARAM(w), m == WM_MOUSEHWHEEL, scrollCount_, size_t(Capacity())))
            hover_ = -1, Rebuild(false); // an explicit scroll changes the anchor; model-only rebuilds keep it
        surface_.Invalidate();
        SyncWatchTimer(GetTickCount64());
        return true;
    }
    case WM_MOUSEMOVE: {
        if (CarryInput(m, w, pt)) {
            SyncWatchTimer(GetTickCount64());
            return true;
        }
        if (!tracking_) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, surface_.Hwnd(), 0};
            tracking_ = TrackMouseEvent(&tme) != FALSE;
        }
        if (!inside_)
            Foresee();
        inside_ = true;
        int i = shown_ ? EntryAt(pt) : -1;
        if (i != hover_) {
            hover_ = i;
            Warm(i);
            surface_.Invalidate();
        }
        CloseInput(m, pt);
        HoverIcon(pt);
        SyncWatchTimer(GetTickCount64());
        return true;
    }
    case WM_MOUSELEAVE:
        if (GetCapture() == surface_.Hwnd())
            return true; // a card pressed (or carried): it is still the strip's
        tracking_ = false, inside_ = false;
        hover_ = pressed_ = closeHot_ = closePressed_ = -1;
        iconHot_.clear();
        surface_.Invalidate();
        SyncWatchTimer(GetTickCount64());
        return true;
    case WM_LBUTTONDOWN:
        if (CloseInput(m, pt)) {
            SyncWatchTimer(GetTickCount64());
            return true;
        }
        Foresee();
        pressed_ = shown_ ? EntryAt(pt) : -1;
        iconPressed_ = pressed_ >= 0 ? IconAt(pt) : Set{};
        fanAgain_ = fan_.Visible() ? fanIcon_ : Set{};
        fan_.Close();
        if (pressed_ >= 0) {
            pressAt_ = pt;
            buttonAt_ = GetTickCount64();
            SetCapture(surface_.Hwnd()); // dragged out of the strip, the card follows the pointer
        }
        surface_.Invalidate();
        SyncWatchTimer(GetTickCount64());
        return true;
    case WM_LBUTTONUP: {
        if (CarryInput(m, w, pt) || CloseInput(m, pt)) {
            SyncWatchTimer(GetTickCount64());
            return true;
        }
        if (GetCapture() == surface_.Hwnd())
            ReleaseCapture();
        const Set icon = std::exchange(iconPressed_, {});
        int i = EntryAt(pt);
        bool same = shown_ && i >= 0 && i == pressed_;
        pressed_ = -1;
        surface_.Invalidate();
        if (same) {
            const Set keys = LeadSet(entries_[size_t(i)]);
            if (!icon.empty() && !(w & MK_SHIFT) && icon == IconAt(pt) && (icon == std::exchange(fanAgain_, {}) || OpenFan(icon, pt))) {
                SyncWatchTimer(GetTickCount64());
                return true;
            }
            Log(L"stage: %s picked in the strip%s", keys.front().c_str(), (w & MK_SHIFT) ? L" (added)" : L"");
            Pick(keys, (w & MK_SHIFT) != 0, icon.empty() ? nullptr : WindowOfKey(icon.front()));
            POINT screen{};
            if (!(w & MK_SHIFT) && GetCursorPos(&screen))
                SpendStagePeek(peek_, screen); // the card has gone to the stage: the strip need not wait for the pointer to go
        }
        SyncWatchTimer(GetTickCount64());
        return true;
    }
    case WM_CAPTURECHANGED:
        if (carrying_) {
            POINT screen{};
            GetCursorPos(&screen);
            DropCarry(screen, true); // taken away (another window, a menu): back into the strip
        }
        return true;
    default: return false;
    }
}

// ---- drag-to-merge -----------------------------------------------------------------------------

void StageManager::SetDragMerge(bool on)
{
    dragMerge_ = on;
    if (!dragMerge_ && (dragWindow_ || dragHover_ >= 0))
        CancelDrag();
}

int StageManager::EntryAt(POINT pt) const
{
    std::vector<D2D1_RECT_F> boxes;
    boxes.reserve(entries_.size());
    for (const Entry& e : entries_)
        boxes.push_back(Box(e));
    const float s = surface_.Scale();
    return StageEntryAt(boxes, float(pt.x) / s, float(pt.y) / s);
}

bool StageManager::MoveSize(HWND window, bool start)
{
    if (start) {
        BeginGrab(window);
        BeginLink(window);
        BeginDrag(window);
        return false;
    }
    if (glide_.Drop(window) && (GetAsyncKeyState(VK_ESCAPE) & 0x8000) && IsWindow(window) && !IsZoomed(window))
        ShowWindowAsync(window, SW_SHOWMAXIMIZED); // thought better of
    const bool joined = FinishDrag(window); // into the strip, or its set
    if (window == linked_)
        EndLink(!joined);
    if (joined)
        TendTiles();
    return joined;
}

// Hold of the edge of a maximized window: apps that draw their own title bar let the user have that.
void StageManager::BeginGrab(HWND window)
{
    CURSORINFO ci{sizeof(ci)};
    RECT is{};
    if (!Active() || !InStage(window) || !TileUp(window) || !IsZoomed(window) || GetPropW(window, detail::kDockedMark) || Flying(window) || Moving(window) ||
        !(GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) & 0x8000) || !GetCursorInfo(&ci) || !UpFrame(window, is))
        return;
    const auto shows = [&](PCWSTR id) { return ci.hCursor && ci.hCursor == LoadCursorW(nullptr, id); };
    const bool both = shows(IDC_SIZENWSE) || shows(IDC_SIZENESW), wide = both || shows(IDC_SIZEWE), tall = both || shows(IDC_SIZENS);
    if (!wide && !tall)
        return;
    const POINT p = ci.ptScreenPos;
    glide_.Grab(window, is, p, !wide ? 0 : p.x < (is.left + is.right) / 2 ? -1 : 1, !tall ? 0 : p.y < (is.top + is.bottom) / 2 ? -1 : 1);
}

void StageManager::LetGo(HWND window)
{
    if (window == dragWindow_)
        CancelDrag();
    if (window == linked_)
        EndLink(false);
}

void StageManager::SetAdjust(bool on)
{
    adjust_ = on;
    if (!on)
        EndLink(false);
}

void StageManager::BeginDrag(HWND window)
{
    CURSORINFO ci{sizeof(ci)};
    const PCWSTR resize[] = {IDC_SIZEWE, IDC_SIZENS, IDC_SIZENWSE, IDC_SIZENESW};
    if (!Active() || !dragMerge_ || !IsWindow(window) || !IsWindowVisible(window) || IsIconic(window) || Transient(window) ||
        (GetCursorInfo(&ci) && ci.hCursor && std::ranges::any_of(resize, [&](PCWSTR id) { return ci.hCursor == LoadCursorW(nullptr, id); })))
        return;
    auto it = std::ranges::find_if(items_, [window](const TaskItem& t) { return std::ranges::find(t.windows, window) != t.windows.end(); });
    if (it == items_.end() || StageAppExcluded(excluded_, it->key))
        return;
    GetWindowRect(window, &dragStart_);
    dragWindow_ = window;
    buttonAt_ = GetTickCount64();
    dragKey_ = it->key;
    coveredAt_ = 0;
    Watch();
}

void StageManager::StepDrag(POINT screen)
{
    if (!dragWindow_)
        return;
    if (!Active() || !dragMerge_ || !IsWindow(dragWindow_) || !IsWindowVisible(dragWindow_) || IsIconic(dragWindow_) || StageAppExcluded(excluded_, dragKey_)) {
        CancelDrag();
        return;
    }
    const bool strip = shown_ && surface_.Visible() && !entries_.empty();
    const int hit = strip ? EntryAt(surface_.ScreenToContent(screen)) : -1;
    // Over the strip off its cards: let go, the window leaves the set (the strip lights up for it).
    const RECT zone = Zone();
    const bool out = strip && hit < 0 && PtInRect(&zone, screen) && CanLeave(dragKey_);
    if (hit == dragHover_ && out == dragOut_)
        return;
    if ((hit >= 0 && dragHover_ < 0) || (out && !dragOut_))
        Foresee(); // its picture, ready to fly
    dragHover_ = hit;
    dragOut_ = out;
    surface_.Invalidate();
}

bool StageManager::FinishDrag(HWND window)
{
    if (window != dragWindow_)
        return false;
    const std::wstring key = dragKey_;
    const RECT startRect = dragStart_;
    const bool out = dragOut_;
    CancelDrag();
    RECT nowRect{};
    POINT pt{};
    if (!Active() || !dragMerge_ || !IsWindow(window) || !IsWindowVisible(window) || IsIconic(window) || !GetWindowRect(window, &nowRect) ||
        EqualRect(&nowRect, &startRect) || (GetAsyncKeyState(VK_ESCAPE) & 0x8000) || !shown_ || !surface_.Visible() || !GetCursorPos(&pt))
        return false;
    AdoptMinimized(); // one of the set just minimized is not taken along
    const int hit = EntryAt(surface_.ScreenToContent(pt));
    if (hit < 0) {
        const RECT zone = Zone();
        if (!out || !PtInRect(&zone, pt) || !CanLeave(key))
            return false;
        LeaveStage(window, key, startRect, nowRect);
        return true;
    }
    if (size_t(hit) >= entries_.size())
        return false;
    const Set card = LeadSet(entries_[size_t(hit)]);
    if (CanLeave(key)) { // the stage keeps its other windows: the window goes into the card
        JoinCard(window, key, card, startRect, nowRect);
        return true;
    }
    // The stage's only window: it and the card's set take the stage together.
    parked_.erase(window);
    Prune();
    Set nextStage = stage_;
    std::vector<Set> nextRecent = recent_;
    if (!StageMergeGroups(nextStage, nextRecent, excluded_, key, card))
        return false;
    std::unordered_map<HWND, Pose> from;
    for (HWND w : entries_[size_t(hit)].windows)
        if (Pose pose; StripPose(w, pose))
            from[w] = pose;
    if (onWindowClaimed)
        onWindowClaimed(window);
    if (!arrange_ || !OnMonitor(window, monitor_))
        MoveBeside(window, true);
    std::erase(stage_, key);
    pending_ = nextStage;
    pendingUntil_ = GetTickCount64() + kPendingMs + ULONGLONG(inMs_);
    HoldStageDesktopStow(desktopStow_);
    hover_ = pressed_ = -1;
    Stage(nextStage, false, window, true, &from, true);
    // Its own place is the one it was taken from, not the strip's edge it was let go over.
    if (auto own = own_.find(window); own != own_.end() && !own->second.maximized && nowRect.right - nowRect.left == startRect.right - startRect.left &&
                                      nowRect.bottom - nowRect.top == startRect.bottom - startRect.top)
        OffsetRect(&own->second.frame, startRect.left - nowRect.left, startRect.top - nowRect.top);
    if (!flights_.empty()) {
        raise_ = window;
        raiseActivate_ = true;
        SetTimer(surface_.Hwnd(), kRaiseTimer, UINT(inMs_) + 160, nullptr);
    }
    AdoptMinimized();
    Rebuild();
    return true;
}

void StageManager::CancelDrag()
{
    dragWindow_ = nullptr;
    dragKey_.clear();
    coveredAt_ = 0;
    const bool overCard = std::exchange(dragHover_, -1) >= 0, overStrip = std::exchange(dragOut_, false);
    if (overCard || overStrip)
        surface_.Invalidate();
}

// Every window of the stage right behind `front`: one brought back without being activated comes up wherever it lay.
void StageManager::RaiseSet(HWND front)
{
    if (!Active() || !InStage(front))
        return;
    std::vector<HWND> others;
    for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT))
        if (h != front && TileUp(h))
            others.push_back(h);
    stage_order::Behind(front, others);
    stage_order::SinkDesktop();
}

HWND StageManager::FrontOf(const Set& keys, HWND skip) const
{
    for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
        if (h == skip || !IsWindowVisible(h) || IsIconic(h))
            continue;
        for (const TaskItem& t : items_)
            if (HasKey(keys, t.key) && std::ranges::find(t.windows, h) != t.windows.end())
                return h;
    }
    return nullptr;
}

// The window lets go over the strip: the rest of the set stays on the stage, its window in front
// activated; the window goes to the strip as any window replaced does, on a card of its own, its picture
// flying from where it was let go. Moved, not resized, it comes back to where it was taken from (Unpark).
void StageManager::LeaveStage(HWND window, const std::wstring& key, const RECT& startRect, const RECT& nowRect)
{
    Set rest;
    for (const std::wstring& k : stage_)
        if (k != key)
            rest.push_back(k);
    if (rest.empty())
        return;
    Log(L"stage: %s dragged out of its set to the strip", key.c_str());
    pending_ = rest;
    pendingUntil_ = GetTickCount64() + kPendingMs;
    hover_ = pressed_ = -1;
    Stage(rest, false, FrontOf(rest, window), true);
    KeepHome(window, startRect, nowRect);
    AdoptMinimized();
    Rebuild();
}

// The window lets go over a card: it leaves the stage as in LeaveStage, but into that card's set, its
// picture flying into the card; picked, the card brings it back with the rest of the set. The card keeps
// its place in the strip, so it does not move away under the pointer.
void StageManager::JoinCard(HWND window, const std::wstring& key, Set card, const RECT& startRect, const RECT& nowRect)
{
    Set rest;
    for (const std::wstring& k : stage_)
        if (k != key)
            rest.push_back(k);
    if (rest.empty() || card.empty())
        return;
    Log(L"stage: %s dragged into the set of %s", key.c_str(), card.front().c_str());
    pending_ = rest;
    pendingUntil_ = GetTickCount64() + kPendingMs;
    hover_ = pressed_ = -1;
    Stage(rest, false, FrontOf(rest, window), true);
    // Sent to the strip on a card of its own (Stage): into the card it was let go over instead.
    RemoveKeysFromRecent(Set{key});
    const auto into =
        std::ranges::find_if(recent_, [&](const Set& set) { return std::ranges::any_of(card, [&](const std::wstring& k) { return HasKey(set, k); }); });
    if (into != recent_.end())
        into->push_back(key);
    else
        recent_.insert(recent_.begin(), Set{key});
    KeepHome(window, startRect, nowRect);
    NotifyStateChanged();
    AdoptMinimized();
    Rebuild();
}

void StageManager::KeepHome(HWND window, const RECT& startRect, const RECT& nowRect)
{
    const bool moved = nowRect.right - nowRect.left == startRect.right - startRect.left && nowRect.bottom - nowRect.top == startRect.bottom - startRect.top;
    if (auto p = parked_.find(window); moved && p != parked_.end()) {
        RECT home = p->second.frame;
        OffsetRect(&home, startRect.left - nowRect.left, startRect.top - nowRect.top);
        home_[window] = home;
    }
}

void StageManager::MergeCards(const Set& from, const Set& into)
{
    const auto holds = [](const Set& set, const Set& keys) { return std::ranges::any_of(keys, [&](const std::wstring& k) { return HasKey(set, k); }); };
    const auto source = std::ranges::find_if(recent_, [&](const Set& set) { return holds(set, from); });
    const auto target = std::ranges::find_if(recent_, [&](const Set& set) { return holds(set, into); });
    if (source == recent_.end() || target == recent_.end() || source == target)
        return;
    Log(L"stage: the set of %s joins the set of %s", from.front().c_str(), into.front().c_str());
    const size_t t = size_t(target - recent_.begin());
    Set moved = std::move(*source);
    for (std::wstring& k : moved)
        if (!HasKey(recent_[t], k))
            recent_[t].push_back(std::move(k));
    recent_.erase(source);
    NotifyStateChanged();
    Rebuild();
}

// ---- a card carried out of the strip -------------------------------------------------------------

bool StageManager::CarryInput(UINT m, WPARAM w, POINT pt)
{
    POINT screen{};
    GetCursorPos(&screen);
    const bool escape = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
    if (m == WM_MOUSEMOVE) {
        if (!carrying_) {
            // Pressed on a card and moved past a few DIP: it comes out of the strip with the pointer.
            const float s = surface_.Scale();
            if (pressed_ < 0 || !(w & MK_LBUTTON) || GetCapture() != surface_.Hwnd() || closePressed_ >= 0 ||
                std::hypot(float(pt.x - pressAt_.x), float(pt.y - pressAt_.y)) < 8 * s)
                return false;
            BeginCarry();
            if (!carrying_)
                return false;
        }
        if (escape) {
            DropCarry(screen, true);
            ReleaseCapture();
            return true;
        }
        carryAt_ = screen;
        // Over another card: it lights up, the two become one set when let go.
        const RECT zone = Zone();
        const bool strip = PtInRect(&zone, screen) && surface_.Visible();
        int onto = strip ? EntryAt(surface_.ScreenToContent(screen)) : -1;
        const bool own = onto >= 0 && (size_t(onto) >= entries_.size() || HasKey(entries_[size_t(onto)].keys, carryKeys_.front()));
        const bool alone = strip && onto < 0 && carryKeys_.size() < SetOf(carryKeys_.front()).size(); // one of a set: by itself there
        if (own)
            onto = -1;
        if (onto != dragHover_ || alone != dragOut_) {
            dragHover_ = onto;
            dragOut_ = alone;
            surface_.Invalidate();
        }
        PlanCarry();
        flight_.Invalidate();
        return true;
    }
    if (m == WM_LBUTTONUP && carrying_) {
        DropCarry(screen, escape);
        pressed_ = -1;
        ReleaseCapture();
        return true;
    }
    return false;
}

void StageManager::BeginCarry()
{
    if (pressed_ < 0 || size_t(pressed_) >= entries_.size() || entries_[size_t(pressed_)].windows.empty())
        return;
    const Entry& e = entries_[size_t(pressed_)];
    carrying_ = true;
    buttonAt_ = GetTickCount64();
    carryKeys_ = carryFrom_ = e.keys;
    carryWindows_ = e.windows;
    carryDepth_ = 0;
    plucked_ = {};
    carrySeen_.reset();
    // By an icon, that window; a card of one app's windows, the front one (with the set it is in).
    const Set lead = iconPressed_.empty() ? LeadSet(e) : iconPressed_;
    if (lead.size() < e.keys.size())
        carryWindows_ = Pluck(lead);
    iconHot_.clear();
    iconPressed_.clear();
    GetCursorPos(&carryAt_);
    // Held where it was pressed: the pointer keeps its place on the picture.
    const MONITORINFO mi = MonitorInfo();
    const float s = PopupScale(mi.rcWork);
    const D2D1_POINT_2F at{float(carryAt_.x - mi.rcMonitor.left) / s, float(carryAt_.y - mi.rcMonitor.top) / s};
    Pose front;
    const bool onCard = StripPose(carryWindows_.front(), front);
    carryGrab_ = onCard ? D2D1::Point2F(at.x - front.cx, at.y - front.cy) : D2D1::Point2F(0, 0);
    const float fw = std::max(1.f, front.rect.right - front.rect.left), fh = std::max(1.f, front.rect.bottom - front.rect.top);
    carryGrabFrac_ = onCard ? D2D1::Point2F(std::clamp((at.x - (front.rect.left + front.rect.right) / 2) / fw, -0.5f, 0.5f),
                                            std::clamp((at.y - (front.rect.top + front.rect.bottom) / 2) / fh, -0.5f, 0.5f)) :
                              D2D1::Point2F(0, 0);
    HoldCarry();
}

void StageManager::HoldCarry()
{
    // Each window as it would join the stage: its own size (maximized: the one it comes back to), its place
    // beside the front one's.
    carryInfo_.clear();
    RECT frontFrame{};
    for (HWND h : carryWindows_) {
        CarryWindow info;
        const auto parked = parked_.find(h);
        RECT frame = parked != parked_.end() ? parked->second.frame : RECT{};
        WINDOWPLACEMENT wp{sizeof(wp)};
        if (GetWindowPlacement(h, &wp) && (IsZoomed(h) || restores::Maximized(h, wp))) {
            info.maximized = true;
            const RECT own = NormalOf(h, wp);
            info.size = SIZE{own.right - own.left, own.bottom - own.top};
        } else {
            info.size = SIZE{frame.right - frame.left, frame.bottom - frame.top};
        }
        std::wstring key;
        if (auto p = parked != parked_.end() ? PictureOf(h, parked->second.key, key) : nullptr; p && p->ok && p->height > 0)
            info.aspect = float(p->width) / float(p->height);
        if (carryInfo_.empty())
            frontFrame = frame;
        info.offset =
            POINT{(frame.left + frame.right - frontFrame.left - frontFrame.right) / 2, (frame.top + frame.bottom - frontFrame.top - frontFrame.bottom) / 2};
        carryInfo_.push_back(info);
    }
    hover_ = closeHot_ = -1;
    Log(L"stage: %s carried out of the strip", carryKeys_.front().c_str());
    Launch();
    surface_.Invalidate();
}

RECT StageManager::StageArea() const
{
    RECT area = WorkArea();
    const RECT zone = Zone();
    if (onRight_)
        area.right = std::max(area.left + 1, std::min(area.right, zone.left));
    else
        area.left = std::min(area.right - 1, std::max(area.left, zone.right));
    return area;
}

bool StageManager::StageHasWindows() const
{
    return std::ranges::any_of(items_, [this](const TaskItem& t) {
        return HasKey(stage_, t.key) &&
               std::ranges::any_of(t.windows, [this](HWND h) { return IsWindowVisible(h) && !IsIconic(h) && !parked_.contains(h) && OnMonitor(h, monitor_); });
    });
}

std::vector<RECT> StageManager::CarryTargets() const
{
    std::vector<RECT> targets;
    if (carryInfo_.empty())
        return targets;
    const RECT area = StageArea();
    if (!carryPlan_.empty()) {
        // Laid out beside the stage's windows: smaller under the pointer, so that the places show (PaintPreview).
        const LONG step = LONG(std::lround(26 * PopupScale(WorkArea())));
        LONG j = 0;
        for (size_t i = 0; i < carryInfo_.size(); ++i, ++j) {
            const SIZE size = CarriedSize(carryWindows_[i], carryInfo_[i].aspect);
            const POINT middle{carryAt_.x - LONG(carryGrabFrac_.x * float(size.cx)) + j * step,
                               carryAt_.y - LONG(carryGrabFrac_.y * float(size.cy)) - j * step};
            targets.push_back(size.cx > 0 ? StageDropRect(size, false, 0, middle, RECT{-1000000, -1000000, 1000000, 1000000}) : RECT{});
        }
        return targets;
    }
    const CarryWindow& front = carryInfo_.front();
    // The pointer holds the front window where it held its card.
    RECT first = StageDropRect(front.size, front.maximized, front.aspect, POINT{}, RECT{-1000000, -1000000, 1000000, 1000000});
    const LONG w = first.right - first.left, h = first.bottom - first.top;
    const POINT middle{carryAt_.x - LONG(carryGrabFrac_.x * float(w)), carryAt_.y - LONG(carryGrabFrac_.y * float(h))};
    for (const CarryWindow& c : carryInfo_)
        targets.push_back(StageDropRect(c.size, c.maximized, c.aspect, POINT{middle.x + c.offset.x, middle.y + c.offset.y}, area));
    return targets;
}

void StageManager::DropCarry(POINT screen, bool cancel)
{
    if (!carrying_)
        return;
    carryAt_ = screen;
    const std::vector<RECT> targets = CarryTargets();
    const std::vector<HWND> carried = carryWindows_;
    // Where its pictures are as it is let go: they fly from there, to the windows' places or back.
    std::unordered_map<HWND, Pose> at;
    for (size_t j = 0; j < carryWindows_.size(); ++j) {
        const HWND h = carryWindows_[j];
        auto parked = parked_.find(h);
        std::wstring key;
        auto p = parked != parked_.end() ? PictureOf(h, parked->second.key, key) : nullptr;
        if (p && p->ok && p->width > 0 && p->height > 0)
            at[h] = CarryPose(j, *p);
    }
    const Set keys = std::move(carryKeys_);
    const bool plucked = keys != carryFrom_;
    carryKeys_.clear();
    carryFrom_.clear();
    const bool alone = std::exchange(dragOut_, false);
    carryWindows_.clear();
    carryInfo_.clear();
    carryPlan_.clear();
    carrying_ = false;
    const int onto = std::exchange(dragHover_, -1);
    const RECT zone = Zone();
    const bool waiting =
        std::ranges::any_of(keys, [&](const std::wstring& k) { return std::ranges::any_of(parked_, [&](const auto& kv) { return kv.second.key == k; }); });
    if (!cancel && Active() && waiting && !PtInRect(&zone, screen)) {
        // Beside windows on the stage, it joins them where it is let go (macOS), as an ordinary window of its own
        // size, so both stay in view; on an empty stage it comes back where it was, as a click brings it.
        // Laid out (stageArrange), it goes beside them on the side it is let go on.
        const bool beside = StageHasWindows();
        if (beside && arrange_)
            dropped_ = WindowsOf(keys), droppedAt_ = screen;
        else if (beside)
            for (size_t j = 0; j < carried.size() && j < targets.size(); ++j)
                if (auto p = parked_.find(carried[j]); p != parked_.end() && IsIconic(carried[j]) && !IsRectEmpty(&targets[j])) {
                    p->second.frame = targets[j];
                    home_.erase(carried[j]);
                    EnqueueAction({Action::Kind::Place, carried[j], {}, {}, {}, false, targets[j]});
                }
        fan_.Leave(); // the keyboard goes to it
        Log(L"stage: %s dragged onto the stage%s", keys.front().c_str(), beside ? L", beside its windows" : L"");
        Pick(keys, true, carried.empty() ? nullptr : carried.front(), &at);
        dropped_.clear();
    } else {
        // Let go over another card: one set now, its pictures fall into that card (StripPose follows it).
        if (!cancel && Active() && plucked)
            DropPlucked(keys, onto, alone);
        else if (!cancel && Active() && onto >= 0 && size_t(onto) < entries_.size() && entries_[size_t(onto)].keys != keys)
            MergeCards(keys, LeadSet(entries_[size_t(onto)]));
        for (const auto& [h, pose] : at) {
            std::wstring key;
            auto picture = PictureOf(h, parked_[h].key, key);
            if (!picture || !picture->ok)
                continue;
            DropFlights([&](const Flight& f) { return f.window == h; });
            Flight f;
            f.window = h;
            f.picture = picture;
            f.key = key;
            f.toStrip = true;
            f.back = true;
            f.place = pose;
            flights_.push_back(std::move(f));
        }
    }
    flight_.Invalidate();
    surface_.Invalidate();
}

void StageManager::CancelCarry()
{
    if (!carrying_)
        return;
    carrying_ = false;
    dragHover_ = -1;
    dragOut_ = false;
    carryKeys_.clear();
    carryFrom_.clear();
    carryWindows_.clear();
    carryInfo_.clear();
    carryPlan_.clear();
    fan_.Close();
    if (GetCapture() == surface_.Hwnd())
        ReleaseCapture();
    flight_.Invalidate();
    surface_.Invalidate();
}

// ---- close buttons -----------------------------------------------------------------------------

void StageManager::SetCloseButton(bool on)
{
    if (on == closeButton_)
        return;
    closeButton_ = on;
    closeHot_ = closePressed_ = -1;
    surface_.Invalidate();
}

int StageManager::CloseAt(POINT pt) const
{
    if (!closeButton_ || hover_ < 0 || hover_ >= int(entries_.size()))
        return -1;
    const float s = surface_.Scale();
    const D2D1_POINT_2F at = entries_[size_t(hover_)].closeAt;
    return std::hypot(float(pt.x) / s - at.x, float(pt.y) / s - at.y) <= kCloseHitR ? hover_ : -1;
}

// The pointer over a close button: true when the message is the button's.
bool StageManager::CloseInput(UINT m, POINT pt)
{
    const int at = CloseAt(pt);
    if (m == WM_MOUSEMOVE) {
        if (at != closeHot_) {
            closeHot_ = at;
            surface_.Invalidate();
        }
        return at >= 0;
    }
    if (m == WM_LBUTTONDOWN && at >= 0) {
        closePressed_ = at;
        pressed_ = -1;
        surface_.Invalidate();
        return true;
    }
    if (m == WM_LBUTTONUP && closePressed_ >= 0) {
        const bool same = at == closePressed_;
        closePressed_ = -1;
        surface_.Invalidate();
        if (same)
            CloseEntry(at);
        return true;
    }
    return false;
}

void StageManager::CloseEntry(int index)
{
    if (index < 0 || index >= int(entries_.size()))
        return;
    const Set keys = LeadSet(entries_[size_t(index)]); // the one that is seen, not all of the app's
    int closed = 0;
    for (const TaskItem& t : items_)
        if (std::ranges::find(keys, t.key) != keys.end())
            for (HWND h : t.windows)
                closed += TaskModel::CloseWindow(h) ? 1 : 0;
    Log(L"stage: %s closed from the strip (%d window(s))", keys.empty() ? L"" : keys.front().c_str(), closed);
    hover_ = closeHot_ = -1;
}

} // namespace wuyou
