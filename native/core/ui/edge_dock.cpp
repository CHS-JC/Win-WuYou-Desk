#include "ui/edge_dock.h"

#include "log.h"
#include "settings.h"
#include "shell/displays.h"
#include "shell/games.h"
#include "shell/process_integrity.h"
#include "stage_excluded.h"
#include "ui/popup_theme.h"
#include "ui/stage_arrange.h"
#include "ui/stage_watch.h"
#include "ui/window_place.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <iterator>
#include <utility>

namespace wuyou {

namespace {

constexpr wchar_t kClass[] = L"WuYou.EdgeDock";
constexpr wchar_t kMark[] = L"WuYou.EdgeDock"; // on a docked window; kOnTop: over all others, while it is seen
constexpr INT_PTR kIn = 1, kOnTop = 2;
constexpr UINT WM_GLIDED = WM_APP + 1, WM_LEFT = WM_APP + 2, WM_DROPPED = WM_APP + 3;
constexpr UINT_PTR kTimer = 1;
constexpr UINT kIdleMs = 50, kBusyMs = 15;
constexpr double kInMs = 340, kAwayMs = 260;
constexpr ULONGLONG kEdgeMs = 160, kSeamMs = 260, kOverMs = 700; // resting on the edge: beside another screen, over a docked window
constexpr ULONGLONG kFrontMs = 60, kPassedMs = 400; // in front this long: called so (Windows passes the keys on as windows go)
constexpr ULONGLONG kPullMs = 60, kPullSeamMs = 300; // held at the edge this long, it is docked when let go
constexpr ULONGLONG kWantedMs = 3000;
constexpr ULONGLONG kIntroMs = 1500, kTuckMs = 450, kLostMs = 1500;
constexpr ULONGLONG kTabHeldMs = 450, kTurnMs = 700; // dragged onto a tab this long; one brought by its tab stays this long at least
constexpr float kLeaveDip = 96; // dragged this far from the edge: an ordinary window again
constexpr UINT kPutFlags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS;

void Transitions(HWND h, bool on)
{
    const BOOL off = on ? FALSE : TRUE;
    DwmSetWindowAttribute(h, DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof(off));
}

bool Cloaked(HWND h)
{
    DWORD cloaked = 0;
    return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked;
}

DWORD PidOf(HWND h)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    return pid;
}

// The frame as it looks to the window rectangle, and back: its invisible borders.
RECT WindowRectFor(HWND h, const RECT& frame)
{
    RECT window{}, is{};
    if (IsIconic(h) || !GetWindowRect(h, &window) || !FrameOf(h, is))
        return frame;
    return RECT{frame.left + window.left - is.left, frame.top + window.top - is.top, frame.right + window.right - is.right,
                frame.bottom + window.bottom - is.bottom};
}

void MoveAtOnce(HWND h, const RECT& frame, HWND after)
{
    const RECT to = WindowRectFor(h, frame);
    SetWindowPos(h, after, to.left, to.top, to.right - to.left, to.bottom - to.top, SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
}

std::vector<RECT> Screens()
{
    std::vector<RECT> all;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR, HDC, LPRECT r, LPARAM to) -> BOOL {
            reinterpret_cast<std::vector<RECT>*>(to)->push_back(*r);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&all));
    return all;
}

MONITORINFO Info(HMONITOR monitor)
{
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(monitor, &mi);
    return mi;
}

HWND FrontRoot()
{
    const HWND front = GetForegroundWindow();
    return front ? GetAncestor(front, GA_ROOTOWNER) : nullptr;
}

bool AnyButton() { return ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0; }

// The user has hold of its title bar or its border.
bool Held(HWND h)
{
    GUITHREADINFO gui{sizeof(gui)};
    return GetGUIThreadInfo(GetWindowThreadProcessId(h, nullptr), &gui) && (gui.flags & GUI_INMOVESIZE) != 0;
}

// The pointer is at a border: what the user has hold of is sized, not moved.
bool SizingPointer()
{
    CURSORINFO ci{sizeof(ci)};
    const PCWSTR sizing[] = {IDC_SIZEWE, IDC_SIZENS, IDC_SIZENWSE, IDC_SIZENESW};
    return GetCursorInfo(&ci) && ci.hCursor && std::ranges::any_of(sizing, [&](PCWSTR id) { return ci.hCursor == LoadCursorW(nullptr, id); });
}

// The app's window as such, not a sign-in box or a player that cannot be sized.
bool Fits(HWND h)
{
    RECT place{};
    if (!IsWindowVisible(h) || IsGameWindow(h) || !PlaceOf(h, place))
        return false;
    const float scale = float(GetDpiForWindow(h)) / 96.f;
    return (GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME) || (place.right - place.left >= 480 * scale && place.bottom - place.top >= 480 * scale);
}

LONGLONG AreaOf(HWND h)
{
    RECT r{};
    return PlaceOf(h, r) ? LONGLONG(r.right - r.left) * (r.bottom - r.top) : 0;
}

std::wstring SizesPath()
{
    const std::wstring path = SettingsPath();
    return path.substr(0, path.find_last_of(L'\\')) + L"\\edge-dock.txt";
}

// Left outside by a WuYou that ended without giving them back.
void Sweep()
{
    EnumWindows(
        [](HWND h, LPARAM) -> BOOL {
            const INT_PTR mark = reinterpret_cast<INT_PTR>(GetPropW(h, kMark));
            if (!mark)
                return TRUE;
            RemovePropW(h, kMark);
            RECT frame{};
            if (!IsIconic(h) && FrameOf(h, frame) && !MonitorFromRect(&frame, MONITOR_DEFAULTTONULL)) {
                const RECT work = Info(MonitorFromRect(&frame, MONITOR_DEFAULTTONEAREST)).rcWork;
                const LONG w = std::min(frame.right - frame.left, work.right - work.left), t = std::min(frame.bottom - frame.top, work.bottom - work.top);
                const LONG x = (work.left + work.right - w) / 2, y = (work.top + work.bottom - t) / 2;
                MoveAtOnce(h, RECT{x, y, x + w, y + t}, HWND_NOTOPMOST);
                Log(L"edge dock: %p brought back onto the screen", h);
            } else if (mark == kOnTop) {
                SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, kPutFlags);
            }
            return TRUE;
        },
        0);
}

} // namespace

bool EdgeDocked(HWND window) { return GetPropW(window, kMark) != nullptr; }

EdgeDock::EdgeDock(HINSTANCE instance) : instance_(instance)
{
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = Proc;
    wc.hInstance = instance;
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);
    host_ = CreateWindowExW(0, kClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, nullptr);
    if (host_)
        SetWindowLongPtrW(host_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    Sweep();
    Load();
}

EdgeDock::~EdgeDock()
{
    RestoreAll();
    if (host_)
        DestroyWindow(host_);
}

LRESULT CALLBACK EdgeDock::Proc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    auto* self = reinterpret_cast<EdgeDock*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (self && (msg == WM_TIMER || msg == WM_GLIDED)) {
        self->Watch();
        return 0;
    }
    if (self && msg == WM_DROPPED) {
        self->DockDragged();
        return 0;
    }
    if (self && msg == WM_LEFT) {
        std::vector<std::wstring> gone;
        for (const auto& d : self->docked_)
            if (d->leave)
                gone.push_back(d->key);
        for (const std::wstring& key : gone) // the settings change, and with them the apps docked
            if (self->undocked)
                self->undocked(key);
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}

void EdgeDock::Load()
{
    const std::wstring text = ReadTextFile(SizesPath());
    for (size_t at = 0; at < text.size() && sizes_.size() < 256;) {
        const size_t end = std::min(text.find(L'\n', at), text.size());
        const std::wstring line = text.substr(at, end - at);
        at = end + 1;
        EdgeDockSize size;
        int key = 0;
        if (swscanf_s(line.c_str(), L"%ld %ld %ld %n", &size.width, &size.height, &size.top, &key) == 3 && key > 0 && size.width > 0 && size.height > 0 &&
            size_t(key) < line.size())
            sizes_[line.substr(size_t(key))] = size;
    }
}

void EdgeDock::Save() const
{
    std::wstring text;
    for (const auto& [key, size] : sizes_)
        text += std::to_wstring(size.width) + L' ' + std::to_wstring(size.height) + L' ' + std::to_wstring(size.top) + L' ' + key + L'\n';
    if (!WriteTextFile(SizesPath(), text))
        Log(L"edge dock: could not write the sizes");
}

bool EdgeDock::SetApps(std::vector<std::wstring> apps)
{
    if (apps == apps_)
        return false;
    // One that is new: its window is to be docked, though it stood there as an ordinary one.
    std::erase_if(refused_, [&](HWND h) {
        const auto it = windows_.find(h);
        return it == windows_.end() || !StageAppExcluded(apps_, it->second);
    });
    apps_ = std::move(apps);
    return true;
}

HMONITOR EdgeDock::Monitor(const Docked& d) const { return MonitorFromPoint(d.at, MONITOR_DEFAULTTONEAREST); }

RECT EdgeDock::Free(HMONITOR monitor) const
{
    const RECT free = freeArea ? freeArea(monitor) : RECT{};
    return IsRectEmpty(&free) ? Info(monitor).rcWork : free;
}

RECT EdgeDock::Out(const Docked& d) const
{
    const HMONITOR monitor = Monitor(d);
    const RECT free = Free(monitor);
    return EdgeDockOut(d.size, free, !onRight || onRight(monitor), PopupScale(free));
}

EdgeDockAway EdgeDock::Away(const Docked& d) const
{
    const HMONITOR monitor = Monitor(d);
    const RECT screen = Info(monitor).rcMonitor;
    const std::vector<RECT> screens = Screens();
    return EdgeDockOutside(Out(d), screen, screens, !onRight || onRight(monitor), PopupScale(screen));
}

void EdgeDock::Update(const std::vector<TaskItem>& items)
{
    std::unordered_set<HWND> still;
    windows_.clear();
    for (const TaskItem& t : items)
        for (HWND h : t.windows)
            windows_.emplace(h, t.key);
    std::erase_if(refused_, [&](HWND h) { return !windows_.contains(h); });
    for (const auto& d : docked_)
        if (const bool was = std::exchange(d->here, windows_.contains(d->window)); d->here && !was && !IsIconic(d->window) && IsWindow(d->window))
            Go(*d, true); // back from the tray, wherever the app put it
    for (size_t i = 0; i < docked_.size();) {
        Docked& d = *docked_[i];
        const bool alive = IsWindow(d.window);
        if (alive && StageAppExcluded(apps_, d.key)) {
            ++i;
            continue;
        }
        if (alive)
            Undock(d, d.leave);
        else
            glide_->Forget(d.window), slide_->Stop(d.window);
        docked_.erase(docked_.begin() + ptrdiff_t(i));
    }
    for (const TaskItem& t : items) {
        if (t.windows.empty() || !StageAppExcluded(apps_, t.key))
            continue;
        const auto docked = std::ranges::find_if(docked_, [&](const auto& d) { return d->key == t.key; });
        const bool wanted = wanted_.window && std::ranges::find(t.windows, wanted_.window) != t.windows.end();
        HWND best = wanted ? wanted_.window : nullptr;
        if (wanted && docked != docked_.end()) { // this one now, in the place of the other
            Undock(**docked, false);
            docked_.erase(docked);
        } else if (docked != docked_.end()) {
            best = (*docked)->window;
        }
        // Its app is started: its window is docked. One more window of an app that has some is an ordinary one, also
        // after the one docked was closed.
        if (!best && std::ranges::none_of(t.windows, [&](HWND h) { return refused_.contains(h); }))
            for (HWND h : t.windows)
                if (Fits(h) && (!best || AreaOf(h) > AreaOf(best)))
                    best = h;
        if (!best)
            continue;
        for (HWND h : t.windows)
            if (h != best && Fits(h))
                refused_.insert(h);
        if (!EdgeDocked(best))
            Dock(t, best);
        if (wanted)
            wanted_ = {};
    }
    if (wanted_.window && GetTickCount64() - wanted_.since > kWantedMs)
        wanted_ = {};
    SyncTimer();
}

void EdgeDock::Dock(const TaskItem& item, HWND window)
{
    if (WindowHasHigherIntegrity(window) || !SetPropW(window, kMark, reinterpret_cast<HANDLE>(kIn))) {
        refused_.insert(window);
        Log(L"edge dock: %s cannot be docked (it runs with higher rights)", item.key.c_str());
        return;
    }
    if (!glide_)
        glide_ = std::make_unique<StageGlide>(host_, WM_GLIDED);
    if (!slide_)
        slide_ = std::make_unique<DockSlide>(host_, WM_GLIDED);
    if (taken)
        taken(window);
    auto docked = std::make_unique<Docked>();
    Docked& d = *docked;
    d.window = window;
    d.key = item.key;
    d.here = true;
    d.wasTop = (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    refused_.erase(window);
    PlaceOf(window, d.before);
    d.at = POINT{(d.before.left + d.before.right) / 2, (d.before.top + d.before.bottom) / 2};
    if (wanted_.window == window)
        d.before = wanted_.before, d.from = wanted_.at, d.at = wanted_.pointer;
    const HMONITOR monitor = Monitor(d);
    const RECT free = Free(monitor);
    const auto known = sizes_.find(EdgeDockEntry(item.key));
    d.size = known != sizes_.end() ? known->second : EdgeDockFirstSize(d.before, free, PopupScale(free));
    docked_.push_back(std::move(docked));
    Log(L"edge dock: %s docked (%p)", item.key.c_str(), window);
    const ULONGLONG now = GetTickCount64();
    if (IsIconic(window)) {
        d.tuckAt = now;
        return;
    }
    d.showUntil = now + kIntroMs; // the user sees where it goes
    Go(d, true);
}

// leave: where it is (the user put it there), as large as it was.
void EdgeDock::Undock(Docked& d, bool leave)
{
    const HWND h = d.window;
    RemovePropW(h, kMark);
    Transitions(h, true);
    glide_->Stop(h);
    slide_->Stop(h);
    glide_->Reveal(h, true);
    refused_.insert(h);
    Log(L"edge dock: %s undocked", d.key.c_str());
    if (IsIconic(h))
        return;
    const HWND after = d.wasTop ? HWND_TOPMOST : HWND_NOTOPMOST;
    RECT is{};
    if (IsZoomed(h)) {
        SetWindowPos(h, after, 0, 0, 0, 0, kPutFlags);
    } else if (leave && FrameOf(h, is)) {
        const SIZE was{d.before.right - d.before.left, d.before.bottom - d.before.top};
        MoveAtOnce(h, EdgeDockFreed(is, was, Info(MonitorFromRect(&is, MONITOR_DEFAULTTONEAREST)).rcWork), after);
    } else if ((staged && staged()) || !Away(d).slide) {
        MoveAtOnce(h, d.before, after);
    } else {
        SetWindowPos(h, after, 0, 0, 0, 0, kPutFlags);
        slide_->Go({h, {}, d.before, Away(d).frame, kInMs, true});
    }
}

void EdgeDock::RestoreAll()
{
    if (timerMs_)
        KillTimer(host_, kTimer);
    timerMs_ = 0;
    drag_ = wanted_ = {};
    hint_.reset();
    tabs_.reset();
    slide_.reset(); // the windows are where they were going
    if (glide_)
        glide_->StopAll();
    for (const auto& d : docked_) {
        if (!IsWindow(d->window))
            continue;
        RemovePropW(d->window, kMark);
        Transitions(d->window, true);
        if (!IsIconic(d->window) && !IsZoomed(d->window)) // under the others: the user did not call it
            MoveAtOnce(d->window, d->before, d->wasTop ? HWND_TOPMOST : d->out ? HWND_NOTOPMOST : HWND_BOTTOM);
    }
    docked_.clear();
    apps_.clear();
    glide_.reset();
}

void EdgeDock::SyncDisplays()
{
    for (const auto& d : docked_) {
        d->fitted = false;
        if (!IsIconic(d->window) && d->way != Way::Unfold)
            Go(*d, d->out);
    }
}

void EdgeDock::SyncTimer()
{
    const bool busy = drag_.window || std::ranges::any_of(docked_, [](const auto& d) { return d->here && (d->out || d->way != Way::None); });
    const UINT want = docked_.empty() && !drag_.window ? 0 : busy ? kBusyMs : kIdleMs;
    if (want == timerMs_)
        return;
    timerMs_ = want;
    if (want)
        SetTimer(host_, kTimer, want, nullptr);
    else
        KillTimer(host_, kTimer);
}

// A menu, a picker or a tip of the app that is no window of its own to the user.
bool EdgeDock::OwnPopup(const Docked& d, HWND root) const { return root && !windows_.contains(root) && PidOf(root) == PidOf(d.window); }

bool EdgeDock::InUse(const Docked& d) const { return front_ && (front_ == d.window || (d.out && OwnPopup(d, front_))); }

bool EdgeDock::PointerOn(const Docked& d, POINT p) const
{
    RECT r = d.way == Way::None ? d.rest : Out(d);
    const HMONITOR monitor = Monitor(d);
    const RECT screen = Info(monitor).rcMonitor;
    const LONG by = std::lround(12 * PopupScale(screen));
    InflateRect(&r, by, by);
    (!onRight || onRight(monitor) ? r.right : r.left) = !onRight || onRight(monitor) ? screen.right : screen.left; // the gap at the edge, too
    if (PtInRect(&r, p) || (tabs_ && d.out && tabs_->Over(p)))
        return true;
    const HWND at = WindowFromPoint(p);
    const HWND root = at ? GetAncestor(at, GA_ROOTOWNER) : nullptr;
    return root == d.window || OwnPopup(d, root);
}

void EdgeDock::Go(Docked& d, bool out)
{
    const HWND h = d.window;
    const ULONGLONG now = GetTickCount64();
    d.out = out;
    d.sent = d.sent && !out;
    d.since = now;
    d.stay.leftAt = 0;
    if (out) {
        d.usedAt = now;
        if (!d.wasTop && SetPropW(h, kMark, reinterpret_cast<HANDLE>(kOnTop)))
            SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, kPutFlags); // over the others, and none of them loses the keys to it
    }
    if (IsIconic(h)) {
        Transitions(h, false);
        d.way = Way::Unfold;
        d.asked = Out(d);
        glide_->Unfold(h, Out(d));
        return;
    }
    const EdgeDockAway away = Away(d);
    const RECT to = out ? Out(d) : away.frame;
    if (out)
        d.asked = to;
    Transitions(h, false);
    const RECT from = std::exchange(d.from, RECT{});
    if (away.slide) {
        d.way = Way::Slide;
        glide_->Stop(h);
        glide_->Reveal(h, true);
        slide_->Go({h, from, to, away.frame, out ? kInMs : kAwayMs, out});
    } else {
        d.way = Way::Cover;
        slide_->Stop(h);
        glide_->Under(h, to, {});
    }
}

void EdgeDock::Arrive(Docked& d, ULONGLONG now)
{
    const HWND h = d.window;
    const bool lost = now > d.since && now - d.since > kLostMs; // told to go in this very round: since is later than now
    if (d.way == Way::Slide) {
        if (slide_->Failed(h)) { // no live picture of it: it goes itself
            d.since = now;
            glide_->To(h, d.out ? d.asked : Away(d).frame, d.out ? kInMs : kAwayMs, {});
            return;
        }
        if ((slide_->Moving(h) || glide_->Moving(h)) && !lost)
            return;
        slide_->Stop(h);
        Transitions(h, true);
    } else {
        if ((glide_->SizedFor(h) < 0 || IsIconic(h)) && !lost)
            return;
        if (d.way == Way::Unfold) { // up again, still unseen: from there to where it goes, its borders known now
            if (IsIconic(h)) {
                d.way = Way::None; // it does not come up: as it is, until it is called
                d.out = false;
                glide_->Reveal(h, true);
                return;
            }
            d.way = Way::Cover;
            d.since = now;
            glide_->Under(h, d.out ? Out(d) : Away(d).frame, {});
            return;
        }
        glide_->Reveal(h, !d.out);
        Transitions(h, true);
    }
    d.way = Way::None;
    FrameOf(h, d.rest);
    if (d.out) {
        // An app that takes another size than asked: that one, at the edge all the same.
        if (const EdgeDockSize is{d.rest.right - d.rest.left, d.rest.bottom - d.rest.top, d.size.top};
            !IsZoomed(h) && !std::exchange(d.fitted, true) && (std::abs(is.width - d.size.width) > 2 || std::abs(is.height - d.size.height) > 2)) {
            d.size.width = is.width;
            if (const RECT to = Out(d); !StageNearRect(to, d.rest, 2))
                Go(d, true);
        }
        return;
    }
    if (!d.wasTop) {
        SetPropW(h, kMark, reinterpret_cast<HANDLE>(kIn));
        SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, kPutFlags); // the last one Windows would give the keys
    }
    if (const auto release = std::exchange(d.release, nullptr)) {
        Transitions(h, false);
        d.tuckAt = now;
        release();
    }
}

void EdgeDock::Settle(Docked& d)
{
    RECT is{};
    if (!FrameOf(d.window, is))
        return;
    const HMONITOR monitor = Monitor(d);
    const RECT free = Free(monitor);
    const LONG from = !onRight || onRight(monitor) ? free.right - is.right : is.left - free.left;
    const bool moved = std::abs(is.left - d.rest.left) > 2 && std::abs(is.right - d.rest.right) > 2; // else: sized by one border
    if (MonitorFromRect(&is, MONITOR_DEFAULTTONEAREST) != monitor || (moved && from > kLeaveDip * PopupScale(free))) {
        d.leave = true;
        d.rest = is;
        PostMessageW(host_, WM_LEFT, 0, 0);
        return;
    }
    d.size = {is.right - is.left, is.bottom - is.top, is.top - free.top};
    sizes_[EdgeDockEntry(d.key)] = d.size;
    Save();
    Go(d, true);
}

bool EdgeDock::Drag(HWND window, bool start)
{
    if (start) {
        drag_ = {};
        const auto it = windows_.find(window);
        if (it == windows_.end() || !dock || !staged || !staged() || EdgeDocked(window) || SizingPointer() || !Fits(window) || WindowHasHigherIntegrity(window))
            return false;
        drag_.window = window;
        drag_.key = it->second;
        FrameOf(window, drag_.before);
        drag_.at = drag_.before;
        SyncTimer();
        return false;
    }
    if (!drag_.window || drag_.window != window)
        return false;
    const ULONGLONG now = GetTickCount64();
    const RECT at = drag_.at;
    StepDrag(now);
    const Dragged was = std::exchange(drag_, {});
    if (hint_)
        hint_->Hide();
    SyncTimer();
    if (was.pull != EdgeDockPull::In || now - was.since < (was.seam ? kPullSeamMs : kPullMs) || (GetAsyncKeyState(VK_ESCAPE) & 0x8000))
        return false;
    wanted_ = was;
    wanted_.at = at; // as last seen: Windows may have given it half the screen by now
    wanted_.since = now;
    PostMessageW(host_, WM_DROPPED, 0, 0);
    return true;
}

void EdgeDock::DockDragged()
{
    if (!wanted_.window || !dock)
        return;
    Log(L"edge dock: %s let go at the edge", wanted_.key.c_str());
    dock(std::wstring(wanted_.key));
}

void EdgeDock::StepDrag(ULONGLONG now)
{
    POINT p{};
    RECT is{};
    if (!IsWindow(drag_.window) || !GetCursorPos(&p) || !FrameOf(drag_.window, is)) {
        drag_ = {};
        if (hint_)
            hint_->Hide();
        return;
    }
    const HMONITOR monitor = MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
    const RECT screen = Info(monitor).rcMonitor, free = Free(monitor);
    const bool right = !onRight || onRight(monitor);
    const float scale = PopupScale(free);
    drag_.seam = MonitorFromPoint(POINT{right ? screen.right : screen.left - 1, p.y}, MONITOR_DEFAULTTONULL) != nullptr;
    EdgeDockPull pull = EdgeDockPull::None;
    if (!EqualRect(&is, &drag_.before) && !EdgeDockSized(drag_.before, is) && !FullScreenInFront(monitor))
        pull = EdgeDockDragged(p, is, screen, free, right, drag_.seam, scale);
    if ((pull == EdgeDockPull::In) != (drag_.pull == EdgeDockPull::In))
        drag_.since = now;
    drag_.pull = pull;
    drag_.pointer = p;
    if (AnyButton())
        drag_.at = is;
    if (pull == EdgeDockPull::None) {
        if (hint_)
            hint_->Hide();
        return;
    }
    if (!hint_)
        hint_ = std::make_unique<EdgeDockHint>(instance_);
    const auto known = sizes_.find(EdgeDockEntry(drag_.key));
    const EdgeDockSize size = known != sizes_.end() ? known->second : EdgeDockFirstSize(drag_.before, free, scale);
    hint_->Show(EdgeDockOut(size, free, right, scale), screen, right, pull == EdgeDockPull::In);
}

bool EdgeDock::Minimize(HWND window, std::function<void()> release)
{
    const auto it = std::ranges::find_if(docked_, [&](const auto& d) { return d->window == window; });
    if (it == docked_.end() || !(*it)->here || IsIconic(window) || IsZoomed(window))
        return false;
    Docked& d = **it;
    if (!d.out) { // in front, though not seen (Windows gave it the keys): the click calls it
        Go(d, true);
        passed_ = false;
        d.frontAt = 0;
        SyncTimer();
        return true;
    }
    d.release = std::move(release);
    Go(d, false);
    d.sent = true;
    SyncTimer();
    return true;
}

// The window the pointer calls at that screen's edge: an index of `there`, or -1.
int EdgeDock::Called(HMONITOR monitor, POINT p, std::vector<Docked*>& there, ULONGLONG now)
{
    int part = -1;
    ULONGLONG dwell = kEdgeMs;
    if (monitor) {
        for (const auto& d : docked_)
            if (d->here && !d->leave && !Cloaked(d->window) && Monitor(*d) == monitor)
                there.push_back(d.get());
        const MONITORINFO mi = Info(monitor);
        const bool right = !onRight || onRight(monitor);
        const bool beside = MonitorFromPoint(POINT{right ? mi.rcMonitor.right : mi.rcMonitor.left - 1, p.y}, MONITOR_DEFAULTTONULL) != nullptr;
        const float scale = PopupScale(mi.rcWork);
        const StageEdgeResult edge = EvaluateStageEdge(mi.rcMonitor, mi.rcWork, p, right, beside, scale, false, false, kEdgeMs, kSeamMs, 3);
        dwell = edge.dwellMs;
        if (edge.atEdge && EdgeDockCalls(p.y, mi.rcWork, scale)) {
            std::vector<EdgeDockTurn> turns;
            for (const Docked* d : there)
                turns.push_back({d->out, d->usedAt});
            part = EdgeDockLatest(turns);
        }
        if (part >= 0 && std::ranges::any_of(there, [&](const Docked* d) { return d->out && PointerOn(*d, p); }))
            dwell = kOverMs;
    }
    return call_.Step(part, AnyButton(), dwell, now) && !FullScreenInFront(monitor) ? part : -1;
}

// Another one docked at that edge takes the place of the one that is out.
void EdgeDock::Switch(HWND to)
{
    const auto next = std::ranges::find_if(docked_, [&](const auto& d) { return d->window == to; });
    if (next == docked_.end() || !(*next)->here || (*next)->out || (*next)->leave || (*next)->way == Way::Unfold)
        return;
    const HMONITOR monitor = Monitor(**next);
    bool keys = false;
    for (const auto& d : docked_)
        if (d->window != to && d->out && !d->release && Monitor(*d) == monitor) {
            keys |= InUse(*d);
            Go(*d, false);
            d->sent = true;
        }
    Go(**next, true); // over the one that goes
    (*next)->showUntil = GetTickCount64() + kTurnMs;
    if (keys && focus)
        focus(to);
    SyncTimer();
}

// The icons of all that are docked there, while the pointer is on the one that is out.
void EdgeDock::SyncTabs(POINT p, ULONGLONG now)
{
    const Docked* shown = nullptr;
    for (const auto& d : docked_)
        if (d->here && d->out && !d->leave && !d->held && !d->release && !IsZoomed(d->window) && (!shown || d->usedAt > shown->usedAt) && PointerOn(*d, p))
            shown = d.get();
    std::vector<EdgeDockTabs::Tab> tabs;
    if (shown)
        for (const auto& d : docked_)
            if (d->here && !d->leave && !Cloaked(d->window) && Monitor(*d) == Monitor(*shown))
                tabs.push_back({d->window, d->key});
    if (tabs.size() < 2) {
        if (tabs_)
            tabs_->Hide();
        tabHeld_ = nullptr;
        return;
    }
    if (!tabs_) {
        tabs_ = std::make_unique<EdgeDockTabs>(instance_);
        tabs_->icon = icon;
        tabs_->pick = [this](HWND window) { Switch(window); };
    }
    const HMONITOR monitor = Monitor(*shown);
    tabs_->Show(tabs, shown->window, Out(*shown), Free(monitor), !onRight || onRight(monitor));
    // Something dragged onto a tab, to be dropped on its window: that one comes.
    const HWND at = AnyButton() ? tabs_->At(p) : nullptr;
    if (at != std::exchange(tabHeld_, at))
        tabSince_ = now;
    if (at && at != shown->window && now - tabSince_ >= kTabHeldMs)
        Switch(at);
}

void EdgeDock::Step(Docked& d, bool called, ULONGLONG now)
{
    const HWND h = d.window;
    if (!IsWindowVisible(h) || Cloaked(h))
        return; // in the tray, or on another desktop
    if (IsIconic(h) && d.way != Way::Unfold) {
        // Minimized: up again outside the screen, so that it slides in when it is called. Not with all the others
        // (Win+D brings those back together).
        if (d.way != Way::None || d.out) {
            glide_->Stop(h);
            d.way = Way::None;
            d.out = false;
            d.sent = true;
            wchar_t cls[16]{};
            const HWND front = GetForegroundWindow();
            const bool desktop = front && GetClassNameW(front, cls, int(std::size(cls))) && (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW"));
            d.tuckAt = desktop ? 0 : now + kTuckMs;
        }
        if (d.tuckAt && now >= d.tuckAt) {
            d.tuckAt = 0;
            Go(d, false);
        }
        return;
    }
    if (d.way != Way::None) {
        Arrive(d, now);
        if (d.way == Way::Unfold)
            return;
    }
    if (d.out)
        d.tuckAt = 0;
    d.sent = d.sent && front_ == h;
    const bool used = InUse(d) && !d.sent && (d.out || now - d.frontAt >= (passed_ ? kPassedMs : kFrontMs));
    if (IsZoomed(h) && used) {
        d.out = true; // as large as it gets, until another window is in front
        d.rest = Info(Monitor(d)).rcMonitor;
        return;
    }
    if (d.out && d.way == Way::None && !d.leave) {
        RECT is{};
        if (Held(h)) {
            d.held = true;
            return;
        }
        if (d.held || (!AnyButton() && FrameOf(h, is) && !StageNearRect(is, d.rest, 2) && !IsZoomed(h))) {
            if (!std::exchange(d.held, false) && StageNearRect(is, d.asked, 2))
                d.rest = is; // a slow app: there only now
            else
                Settle(d);
            return;
        }
        if (const RECT to = Out(d); !EqualRect(&to, &d.asked)) // the bars leave another area now
            Go(d, true);
    }
    if (d.leave || d.release)
        return;
    if (used != d.out || d.out) {
        POINT p{};
        GetCursorPos(&p);
        const bool stays = d.out ? d.stay.Step(used, called || now < d.showUntil || (!IsZoomed(h) && PointerOn(d, p)), now) : used;
        if (stays != d.out)
            Go(d, stays);
    }
}

void EdgeDock::Watch()
{
    const ULONGLONG now = GetTickCount64();
    if (drag_.window)
        StepDrag(now);
    if (const HWND front = FrontRoot(); front != front_) {
        const HWND before = std::exchange(front_, front);
        const auto it = std::ranges::find_if(docked_, [&](const auto& d) { return d->window == front && !d->out; });
        passed_ = false;
        if (it != docked_.end()) {
            (*it)->frontAt = now;
            // The window in front went, and Windows gave the keys to this one: nobody called it. The desktop has them, then;
            // should that not work it comes after all, as nothing is to be typed into a window unseen.
            passed_ = before && PidOf(before) != GetCurrentProcessId() && (!IsWindow(before) || !IsWindowVisible(before) || IsIconic(before));
            if (passed_)
                if (const HWND desktop = FindWindowW(L"Progman", nullptr))
                    SetForegroundWindow(desktop);
        }
    }
    POINT p{};
    std::vector<Docked*> there;
    const int called = GetCursorPos(&p) ? Called(MonitorFromPoint(p, MONITOR_DEFAULTTONULL), p, there, now) : -1;
    const Docked* call = called >= 0 ? there[size_t(called)] : nullptr;
    if (call && !call->out && call->way != Way::Unfold)
        Go(*there[size_t(called)], true);
    for (const auto& d : docked_)
        if (d->here && IsWindow(d->window))
            Step(*d, d.get() == call, now);
    SyncTabs(p, now);
    SyncTimer();
}

} // namespace wuyou
