#include "ui/edge_dock.h"

#include "log.h"
#include "performance.h"
#include "screen_state.h"
#include "settings.h"
#include "shell/displays.h"
#include "shell/games.h"
#include "shell/let_forward.h"
#include "shell/opened_from.h"
#include "shell/process_integrity.h"
#include "shell/screen_air.h"
#include "shell/shell_taskbar.h"
#include "shell/stage_aside.h"
#include "shell/task_model.h"
#include "shell/window_border.h"
#include "stage_excluded.h"
#include "ui/popup_theme.h"
#include "ui/stage_arrange.h"
#include "ui/window_place.h"
#include "win32_path.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <iterator>
#include <utility>

namespace wuyou {

namespace {

constexpr wchar_t kClass[] = L"WuYou.EdgeDock";
constexpr const wchar_t* kMark = detail::kDockedMark; // on a docked window; kOnTop: over all others, while it is seen
constexpr wchar_t kStays[] = L"WuYou.DockedSince"; // on it, too, also once WuYou has ended: docked again as it starts anew
constexpr INT_PTR kIn = detail::kDockedAway, kOnTop = detail::kDockedSeen;
constexpr INT_PTR kStood = 1, kFree = 2; // of kStays; kFree: it has been an ordinary one meanwhile, put where the user wants it
constexpr UINT WM_GLIDED = WM_APP + 1, WM_LEFT = WM_APP + 2, WM_DROPPED = WM_APP + 3;
constexpr UINT_PTR kTimer = 1, kDownsTimer = 2; // kDownsTimer: downs_
constexpr UINT kIdleMs = 50, kBusyMs = 15, kRestMs = 200, kAsleepMs = 1000;
constexpr DWORD kRestAfterMs = 3000; // no one has touched anything for so long
constexpr double kInMs = 340, kAwayMs = 260;
// Resting on the edge; beside another screen; a little away from the edge; over a docked window.
constexpr ULONGLONG kEdgeMs = 160, kSeamMs = 260, kBesideMs = 420, kOverMs = 700;
constexpr ULONGLONG kNoteMs = 900; // resting this long and none came: why not is said once
constexpr ULONGLONG kFrontMs = 120; // in front this long and not passed on to it (EdgeDockPassed): called so
constexpr ULONGLONG kWentMs = 600, kLetMs = 5000; // a window went a moment ago; a click let an app come forward
constexpr ULONGLONG kGiveMs = 250;  // and the desktop is given the keys again so often, as long as it does not have them
constexpr ULONGLONG kReadyMs = 500; // the pointer at the edge: frames are drawn this long, ahead of the slide
constexpr ULONGLONG kAwayLostMs = 3000;
constexpr ULONGLONG kPullMs = 60, kPullSeamMs = 300; // held at the edge this long, it is docked when let go
constexpr ULONGLONG kWantedMs = 3000;
constexpr ULONGLONG kIntroMs = 1500, kTuckMs = 450, kLostMs = 1500;
constexpr ULONGLONG kPicturedMs = 6000; // one that is out is pictured so often: minimized unawares, it goes with that
constexpr ULONGLONG kFreshMs = 3000;    // open for so long at most: its app opened it out of the docked one
constexpr ULONGLONG kAnsweredMs = 1500; // its dialog was closed: it stays this long at least
constexpr ULONGLONG kTabHeldMs = 450, kTurnMs = 700; // dragged onto a tab this long; one brought by its tab stays this long at least
constexpr ULONGLONG kTitleMs = 220, kTitleLeftMs = 260; // on the title bar this long: how it is undocked is said; gone from it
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

bool SameProgram(DWORD a, DWORD b)
{
    const std::wstring one = ProcessImagePath(a);
    return !one.empty() && _wcsicmp(one.c_str(), ProcessImagePath(b).c_str()) == 0;
}

// The frame as it looks to the window rectangle, and back: its invisible borders.
RECT WindowRectFor(HWND h, const RECT& frame)
{
    const RECT b = BorderOf(h);
    return RECT{frame.left + b.left, frame.top + b.top, frame.right + b.right, frame.bottom + b.bottom};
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

bool Gone(HWND h) { return !IsWindow(h) || !IsWindowVisible(h) || IsIconic(h) || Cloaked(h); }

// Windows' Alt+Tab is in front while it is shown, and gives the keys to the window picked.
bool SwitcherOf(HWND h)
{
    wchar_t cls[64]{};
    if (!GetClassNameW(h, cls, int(std::size(cls))))
        return false;
    const wchar_t* const known[] = {L"TaskSwitcherWnd", L"XamlExplorerHostIslandWindow", L"MultitaskingViewFrame", L"ForegroundStaging", L"#32771"};
    return std::ranges::any_of(known, [&](const wchar_t* k) { return wcscmp(cls, k) == 0; });
}

// Of one that is minimized or maximized: where it is as an ordinary window.
void PlaceNormal(HWND h, const RECT& frame, const std::optional<RECT>& seen, bool down = false)
{
    WINDOWPLACEMENT wp{sizeof(wp)};
    MONITORINFO mi{sizeof(mi)};
    if (IsRectEmpty(&frame) || !GetWindowPlacement(h, &wp) || !GetMonitorInfoW(MonitorFromRect(&frame, MONITOR_DEFAULTTONEAREST), &mi))
        return;
    RECT border = seen.value_or(RECT{});
    if (!seen && (GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME)) { // as Windows makes them (PlaceOf)
        const UINT dpi = GetDpiForWindow(h);
        const int b = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
        border = RECT{-b, 0, b, b};
    }
    wp.rcNormalPosition = RECT{frame.left + border.left, frame.top + border.top, frame.right + border.right, frame.bottom + border.bottom};
    if (!(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
        OffsetRect(&wp.rcNormalPosition, mi.rcMonitor.left - mi.rcWork.left, mi.rcMonitor.top - mi.rcWork.top);
    wp.showCmd = down || IsIconic(h) ? SW_SHOWMINNOACTIVE : SW_SHOWMAXIMIZED; // down: told to minimize just now
    wp.flags = (down ? 0 : wp.flags & WPF_RESTORETOMAXIMIZED) | WPF_ASYNCWINDOWPLACEMENT;
    SetWindowPlacement(h, &wp);
}

// One is there that was docked when WuYou ended, and has not been docked again yet (whose it is is not known at once).
bool Stays()
{
    bool there = false;
    EnumWindows(
        [](HWND h, LPARAM to) -> BOOL {
            if (!GetPropW(h, kStays) || GetPropW(h, kMark) || !IsWindowVisible(h))
                return TRUE;
            *reinterpret_cast<bool*>(to) = true;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&there));
    return there;
}

void GiveDesktopTheKeys(HWND from)
{
    const HWND desktop = FindWindowW(L"Progman", nullptr);
    if (!desktop || (SetForegroundWindow(desktop) && GetForegroundWindow() == desktop))
        return;
    const ForegroundAttach attach(from);
    SetForegroundWindow(desktop);
}

bool OwnWindowAt(POINT p) // a bar of ours
{
    const HWND at = WindowFromPoint(p);
    return at && PidOf(at) == GetCurrentProcessId();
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

// They are ordinary windows for now (EdgeDock::Pause): closed meanwhile, or hidden in the tray, one is not docked again.
void TendFree()
{
    EnumWindows(
        [](HWND h, LPARAM) -> BOOL {
            if (!GetPropW(h, kStays))
                return TRUE;
            if (IsWindowVisible(h))
                SetPropW(h, kStays, reinterpret_cast<HANDLE>(kFree));
            else
                RemovePropW(h, kStays);
            return TRUE;
        },
        0);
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
    if (self && msg == WM_TIMER && w == kDownsTimer) {
        std::erase_if(self->downs_, [](const auto& down) {
            const bool there = !IsWindow(down.first) || IsIconic(down.first) || GetTickCount64() - down.second > 1500;
            if (there && IsWindow(down.first) && !EdgeDocked(down.first))
                Transitions(down.first, true);
            return there;
        });
        if (self->downs_.empty())
            KillTimer(h, kDownsTimer);
        return 0;
    }
    if (self && (msg == WM_TIMER || msg == WM_GLIDED)) {
        self->Watch();
        return 0;
    }
    if (self && msg == WM_DROPPED) {
        self->DockDragged();
        return 0;
    }
    if (self && msg == WM_LEFT) {
        std::vector<std::wstring> gone = std::exchange(self->forgotten_, {});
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
    for (size_t at = 0; at < text.size() && kept_.size() < 256;) {
        const size_t end = std::min(text.find(L'\n', at), text.size());
        const std::wstring line = text.substr(at, end - at);
        at = end + 1;
        EdgeDockSize size;
        RECT was{};
        int key = 0;
        if (swscanf_s(line.c_str(), L"%ld %ld %ld %n", &size.width, &size.height, &size.top, &key) == 3 && key > 0 && size.width > 0 && size.height > 0 &&
            size_t(key) < line.size())
            kept_[line.substr(size_t(key))].size = size;
        else if (key = 0; swscanf_s(line.c_str(), L"was %ld %ld %ld %ld %n", &was.left, &was.top, &was.right, &was.bottom, &key) == 4 && key > 0 &&
                          !IsRectEmpty(&was) && size_t(key) < line.size())
            kept_[line.substr(size_t(key))].before = was; // a line an earlier version passes over
    }
}

void EdgeDock::Save() const
{
    std::wstring text;
    for (const auto& [key, kept] : kept_) {
        const auto& [size, was] = kept;
        if (size.width > 0 && size.height > 0)
            text += std::to_wstring(size.width) + L' ' + std::to_wstring(size.height) + L' ' + std::to_wstring(size.top) + L' ' + key + L'\n';
        if (!IsRectEmpty(&was))
            text += L"was " + std::to_wstring(was.left) + L' ' + std::to_wstring(was.top) + L' ' + std::to_wstring(was.right) + L' ' +
                    std::to_wstring(was.bottom) + L' ' + key + L'\n';
    }
    if (!WriteTextFile(SizesPath(), text))
        Log(L"edge dock: could not write the sizes");
}

bool EdgeDock::SetApps(std::vector<std::wstring> apps)
{
    const bool first = !std::exchange(told_, true);
    if (apps == apps_)
        return false;
    // One that is new: its window is to be docked, though it stood there as an ordinary one. As WuYou starts, only those
    // that have been docked all along (kStays).
    if (!first)
        for (const std::wstring& app : apps)
            if (std::ranges::find(apps_, app) == apps_.end())
                asked_.push_back(app);
    std::erase_if(refused_, [&](HWND h) {
        const auto it = windows_.find(h);
        return it == windows_.end() || !StageAppExcluded(apps_, it->second);
    });
    apps_ = std::move(apps);
    std::erase_if(asked_, [&](const std::wstring& app) { return std::ranges::find(apps_, app) == apps_.end(); });
    return true;
}

// Its window was closed: its app is an ordinary one again. Told later (WM_LEFT): the settings change with it, and that
// comes back here.
void EdgeDock::Forget(const std::wstring& key)
{
    const std::wstring entry = EdgeDockEntry(key);
    if (std::ranges::find(forgotten_, entry) != forgotten_.end())
        return;
    forgotten_.push_back(entry);
    PostMessageW(host_, WM_LEFT, 0, 0);
}

// Those closed since: their window has gone, or its app keeps it unseen.
void EdgeDock::TendClosed(ULONGLONG now)
{
    for (const auto& d : docked_) {
        const bool window = IsWindow(d->window), visible = window && IsWindowVisible(d->window);
        d->unseenAt = visible ? 0 : d->unseenAt ? d->unseenAt : now;
        d->hidden |= !visible;
        if (d->closed || d->leave || !EdgeDockGone(window, visible, d->unseenAt, now))
            continue;
        d->closed = true;
        Log(L"edge dock: %s was closed%s: an ordinary window the next time", d->key.c_str(), window ? L" (its app keeps it, unseen)" : L"");
        Forget(d->key);
    }
}

// One that has come up as large as it was docked, since its app keeps where it was closed: back to its own place, before
// the user sees much of it.
void EdgeDock::TendOpened(HWND window, const std::wstring& key)
{
    const auto known = kept_.find(EdgeDockEntry(key));
    RECT is{};
    if (known == kept_.end() || IsIconic(window) || IsZoomed(window) || !FrameOf(window, is) || !EdgeDockLeftover(is, known->second) ||
        WindowHasHigherIntegrity(window))
        return;
    const RECT& was = known->second.before;
    const RECT to = EdgeDockFreed(was, SIZE{was.right - was.left, was.bottom - was.top}, Free(MonitorFromRect(&was, MONITOR_DEFAULTTONEAREST)));
    Log(L"edge dock: %s comes up as large as it was docked, and gets its own size", key.c_str());
    MoveAtOnce(window, to, HWND_NOTOPMOST);
}

HMONITOR EdgeDock::Monitor(const Docked& d) const { return MonitorFromPoint(d.at, MONITOR_DEFAULTTONEAREST); }

RECT EdgeDock::Free(HMONITOR monitor) const
{
    const RECT free = freeArea ? freeArea(monitor) : RECT{};
    if (!IsRectEmpty(&free))
        return free;
    const MONITORINFO mi = Info(monitor);
    return screen_air::Without(monitor, mi.rcWork, mi.rcMonitor);
}

RECT EdgeDock::Out(const Docked& d) const
{
    const HMONITOR monitor = Monitor(d);
    const RECT free = Free(monitor);
    return EdgeDockOut(d.size, free, !onRight || onRight(monitor), PopupScale(free), Shares(d));
}

bool EdgeDock::Shares(const Docked& d) const
{
    const HMONITOR monitor = Monitor(d);
    return std::ranges::any_of(docked_, [&](const auto& other) { return other.get() != &d && other->here && !other->leave && Monitor(*other) == monitor; });
}

RECT EdgeDock::Seen(const Docked& d) const
{
    RECT is{};
    return d.way == Way::None && !IsIconic(d.window) && FrameOf(d.window, is) ? is : Out(d);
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
    const ULONGLONG now = GetTickCount64();
    const std::unordered_map<HWND, std::wstring> before = std::exchange(windows_, {});
    const bool first = !std::exchange(looked_, true);
    for (const TaskItem& t : items)
        for (HWND h : t.windows)
            windows_.emplace(h, t.key);
    std::erase_if(fresh_, [&](const auto& f) { return now - f.second > kFreshMs || !windows_.contains(f.first); });
    if (!first)
        for (const auto& [h, key] : windows_)
            if (!before.contains(h))
                fresh_[h] = now;
    std::erase_if(refused_, [&](HWND h) { return !windows_.contains(h); });
    if (paused_) {
        if (!apps_.empty())
            TendFree();
        for (const auto& [h, key] : windows_)
            if (!first && !before.contains(h))
                TendOpened(h, key);
        return;
    }
    for (const auto& d : docked_)
        d->here = windows_.contains(d->window);
    TendClosed(now);
    for (const auto& d : docked_)
        if (d->here && !d->unseenAt && !d->closed && !IsIconic(d->window) && std::exchange(d->hidden, false))
            Go(*d, true); // only hidden for a moment: wherever the app put it
    for (size_t i = 0; i < docked_.size();) {
        Docked& d = *docked_[i];
        const bool alive = IsWindow(d.window);
        if (alive && !d.closed && StageAppExcluded(apps_, d.key)) {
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
        const bool mine = StageAppExcluded(apps_, t.key);
        if (!mine) {
            for (HWND h : t.windows)
                if (!first && !before.contains(h)) // just opened
                    TendOpened(h, t.key);
            continue;
        }
        const auto docked = std::ranges::find_if(docked_, [&](const auto& d) { return d->key == t.key; });
        const bool wanted = wanted_.window && std::ranges::find(t.windows, wanted_.window) != t.windows.end();
        HWND best = wanted ? wanted_.window : nullptr;
        if (wanted && docked != docked_.end()) { // this one now, in the place of the other
            Undock(**docked, false);
            docked_.erase(docked);
        } else if (docked != docked_.end()) {
            best = (*docked)->window;
        }
        // Never one only because its app is started: the user has just asked for it, or it has been docked all along.
        const auto asked = std::ranges::find_if(asked_, [&](const std::wstring& app) { return StageAppExcluded({app}, t.key); });
        if (!best)
            for (HWND h : t.windows)
                if ((asked != asked_.end() || GetPropW(h, kStays)) && !refused_.contains(h) && Fits(h) && (!best || AreaOf(h) > AreaOf(best)))
                    best = h;
        if (!best)
            continue;
        if (asked != asked_.end())
            asked_.erase(asked);
        for (HWND h : t.windows)
            if (h != best && Fits(h))
                refused_.insert(h);
        if (!EdgeDocked(best))
            Dock(t, best);
        if (wanted)
            wanted_ = {};
    }
    if (wanted_.window && now - wanted_.since > kWantedMs)
        wanted_ = {};
    // An app without one: closed while WuYou was not there, or none of its windows can be docked.
    if (!items.empty()) {
        asked_.clear();
        for (const std::wstring& app : apps_)
            if (std::ranges::none_of(docked_, [&](const auto& d) { return StageAppExcluded({app}, d->key); }) && !wanted_.window && !Stays())
                Forget(app);
    }
    tidy_ = false;
    SyncTimer();
}

// No window is open once Work&Flow is off: one in sight goes into the taskbar, one that is away has nothing to show.
void EdgeDock::SendDown(Docked& d)
{
    const HWND h = d.window;
    RemovePropW(h, kMark);
    SetPropW(h, kStays, reinterpret_cast<HANDLE>(kFree));
    glide_->Stop(h);
    slide_->Stop(h);
    if (d.way == Way::Away && stopAway)
        stopAway(h);
    const auto minimize = [h, before = d.before, border = d.border] {
        if (!IsIconic(h))
            ShowWindowAsync(h, GetForegroundWindow() == h ? SW_MINIMIZE : SW_SHOWMINNOACTIVE);
        PlaceNormal(h, before, border, true);
    };
    const bool seen = d.out && !Gone(h);
    Transitions(h, seen);
    if (seen && bringDown) {
        bringDown(h, minimize);
    } else {
        minimize();
        if (!seen)
            downs_.emplace_back(h, GetTickCount64()), SetTimer(host_, kDownsTimer, 60, nullptr);
    }
    glide_->Reveal(h, true);
    if (!d.wasTop)
        SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0, kPutFlags);
    Log(L"edge dock: %s undocked, minimized as long as Work&Flow is off", d.key.c_str());
}

bool EdgeDock::Pause(bool on)
{
    if (std::exchange(paused_, on) == on)
        return false;
    if (!on) {
        refused_.clear();
        tidy_ = true;
        return true;
    }
    for (const auto& d : docked_)
        if (IsWindow(d->window))
            d->closed ? Undock(*d, false, false) : SendDown(*d);
    docked_.clear();
    asked_.clear();
    drag_ = wanted_ = {};
    if (hint_)
        hint_->Hide();
    if (tabs_)
        tabs_->Hide();
    TendFree();
    SyncTimer();
    return true;
}

void EdgeDock::Dock(const TaskItem& item, HWND window)
{
    if (WindowHasHigherIntegrity(window) || !SetPropW(window, kMark, reinterpret_cast<HANDLE>(kIn))) {
        RemovePropW(window, kStays);
        refused_.insert(window);
        Log(L"edge dock: %s cannot be docked (it runs with higher rights)", item.key.c_str());
        return;
    }
    if (!glide_)
        glide_ = std::make_unique<StageGlide>(host_, WM_GLIDED);
    if (!slide_)
        slide_ = std::make_unique<DockSlide>(host_, WM_GLIDED);
    const RECT own = taken ? taken(window) : RECT{};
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
    if (!IsRectEmpty(&own))
        d.before = own;
    if (!IsIconic(window) && !IsZoomed(window))
        d.border = BorderOf(window);
    const HMONITOR monitor = Monitor(d);
    const RECT free = Free(monitor);
    EdgeDockKept& kept = kept_[EdgeDockEntry(item.key)];
    // As the last time WuYou was there; or it was on its way back to there.
    if (const INT_PTR stays = reinterpret_cast<INT_PTR>(GetPropW(window, kStays)); stays && !IsRectEmpty(&kept.before))
        if (std::erase_if(back_, [&](const Freed& b) { return b.window == window; }) || stays == kStood)
            d.before = kept.before;
    d.size = kept.size.width > 0 ? kept.size : EdgeDockFirstSize(d.before, free, PopupScale(free));
    if (!EqualRect(&kept.before, &d.before)) {
        kept.before = d.before;
        kept.size = d.size;
        Save();
    }
    SetPropW(window, kStays, reinterpret_cast<HANDLE>(kStood));
    docked_.push_back(std::move(docked));
    Log(L"edge dock: %s docked (%p)", item.key.c_str(), window);
    const ULONGLONG now = GetTickCount64();
    if (IsIconic(window)) {
        d.tuckAt = now;
        return;
    }
    if (!tidy_)
        d.showUntil = now + kIntroMs; // the user sees where it goes
    Go(d, !tidy_);
}

// leave: where it is (the user put it there), as large as it was. pause: to be docked again.
void EdgeDock::Undock(Docked& d, bool leave, bool pause)
{
    const HWND h = d.window;
    RemovePropW(h, kMark);
    if (pause)
        SetPropW(h, kStays, reinterpret_cast<HANDLE>(kFree));
    else
        RemovePropW(h, kStays);
    Transitions(h, true);
    glide_->Stop(h);
    slide_->Stop(h);
    glide_->Reveal(h, true);
    if (d.way == Way::Away && stopAway)
        stopAway(h);
    if (!pause)
        refused_.insert(h);
    Log(L"edge dock: %s undocked%s", d.key.c_str(), pause ? L" as long as Work&Flow is off" : L"");
    const HWND after = d.wasTop ? HWND_TOPMOST : HWND_NOTOPMOST;
    if (d.closed) { // as it was, for the next time its app shows it
        SetWindowPos(h, after, 0, 0, 0, 0, kPutFlags);
        PlaceHidden(h, d.before, d.border.value_or(RECT{}));
        return;
    }
    if (d.way == Way::Unfold || IsIconic(h) || IsZoomed(h)) {
        SetWindowPos(h, after, 0, 0, 0, 0, kPutFlags);
        if (IsIconic(h) || IsZoomed(h))
            PlaceNormal(h, d.before, d.border);
        else
            MoveAtOnce(h, d.before, after);
        return;
    }
    if (RECT is{}; leave && FrameOf(h, is)) {
        const SIZE was{d.before.right - d.before.left, d.before.bottom - d.before.top};
        SetWindowPos(h, after, 0, 0, 0, 0, kPutFlags);
        freed_.push_back({h, EdgeDockFreed(is, was, Free(MonitorFromRect(&is, MONITOR_DEFAULTTONEAREST)))});
    } else if (staged && staged()) {
        MoveAtOnce(h, d.before, after);
    } else {
        GoBack(d);
    }
}

void EdgeDock::GoBack(Docked& d)
{
    const HWND h = d.window, front = FrontRoot();
    const HWND after = d.wasTop ? HWND_TOPMOST : HWND_NOTOPMOST;
    RECT over{}, hit{};
    const bool under = !d.out && !d.wasTop && front && front != h && !Gone(front) && FrameOf(front, over) && IntersectRect(&hit, &over, &d.before);
    if (under && !(GetWindowLongPtrW(front, GWL_EXSTYLE) & WS_EX_TOPMOST)) { // not called, and it would cover that
        MoveAtOnce(h, d.before, front);
        return;
    }
    // Outside it is given its size, and slides to its place with that; its picture does (DockSlide).
    const HMONITOR monitor = Monitor(d);
    const RECT screen = Info(monitor).rcMonitor;
    const EdgeDockAway from = EdgeDockOutside(d.before, screen, Screens(), !onRight || onRight(monitor), PopupScale(screen));
    if (under || !from.slide) {
        MoveAtOnce(h, d.before, after);
        return;
    }
    SetWindowPos(h, after, 0, 0, 0, 0, kPutFlags);
    slide_->Go({h, {}, d.before, from.frame, kInMs, true});
    back_.push_back({h, d.before});
}

// Those on their way to where they were: there without a picture, too.
void EdgeDock::TendBack()
{
    std::erase_if(back_, [&](const Freed& b) {
        if (!slide_ || slide_->Failed(b.window))
            MoveAtOnce(b.window, b.to, HWND_TOP);
        else if (slide_->Moving(b.window))
            return false;
        return true;
    });
}

void EdgeDock::RestoreAll()
{
    if (timerMs_)
        KillTimer(host_, kTimer);
    timerMs_ = 0;
    drag_ = wanted_ = {};
    hint_.reset();
    tabs_.reset();
    handle_.reset();
    pace_.reset();
    slide_.reset(); // the windows are where they were going
    if (glide_)
        glide_->StopAll();
    for (const auto& d : docked_) {
        if (!IsWindow(d->window))
            continue;
        RemovePropW(d->window, kMark);
        Transitions(d->window, true);
        if (IsIconic(d->window) || IsZoomed(d->window))
            PlaceNormal(d->window, d->before, d->border);
        else // under the others: the user did not call it
            MoveAtOnce(d->window, d->before, d->wasTop ? HWND_TOPMOST : d->out ? HWND_NOTOPMOST : HWND_BOTTOM);
    }
    docked_.clear();
    back_.clear();
    apps_.clear();
    asked_.clear();
    told_ = false;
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
    const UINT want = docked_.empty() && !drag_.window ? 0 : busy ? kBusyMs : ScreenAsleep() ? kAsleepMs : InputRest() > kRestAfterMs ? kRestMs : kIdleMs;
    if (want == timerMs_)
        return;
    timerMs_ = want;
    if (want) {
        SetTimer(host_, kTimer, want, nullptr);
    } else {
        KillTimer(host_, kTimer);
        if (pace_)
            pace_->Run(false);
        LetGo();
    }
}

// A menu, a picker or a tip of the app that is no window of its own to the user; or its dialog, though that is one.
bool EdgeDock::OwnPopup(const Docked& d, HWND root) const
{
    return root && ((!windows_.contains(root) && PidOf(root) == PidOf(d.window)) || DialogOf(d, root));
}

// Some apps open a dialog without saying for which window. Windows' own is known by its class, our file manager's says whose
// it is (another process of the app may have asked, too).
bool EdgeDock::DialogOf(const Docked& d, HWND root) const
{
    if (!root || root == d.window)
        return false;
    if (root == d.dialog)
        return true;
    const DWORD pid = PidOf(d.window);
    if (const DWORD asked = DWORD(reinterpret_cast<UINT_PTR>(GetPropW(root, detail::kPickForMark))))
        return asked == pid || SameProgram(asked, pid);
    wchar_t cls[16]{};
    return PidOf(root) == pid && GetClassNameW(root, cls, int(std::size(cls))) && wcscmp(cls, L"#32770") == 0;
}

// As long as a dialog of its is open it is in use, whichever window is in front: a file is dragged there from another one,
// or looked for. A dialog that is a window by itself lies over the docked one, which is over all others.
void EdgeDock::TendDialog(Docked& d, ULONGLONG now)
{
    const HWND h = d.window;
    if (d.dialog && (!IsWindow(d.dialog) || !IsWindowVisible(d.dialog)))
        d.dialog = nullptr;
    if (d.out && !d.dialog && DialogOf(d, front_))
        d.dialog = front_;
    const HWND over = GetLastActivePopup(h);
    const bool modal = over && over != h && IsWindowVisible(over) && (!IsWindowEnabled(h) || GetPropW(over, detail::kPickForMark));
    if (const bool asks = d.out && (d.dialog || modal); asks != std::exchange(d.asks, asks) && !asks && d.out)
        d.showUntil = std::max(d.showUntil, now + kAnsweredMs); // its app has the answer: the keys come back to it in a moment
    if (d.asks && d.dialog && !(GetWindowLongPtrW(d.dialog, GWL_EXSTYLE) & WS_EX_TOPMOST) && (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST))
        SetWindowPos(d.dialog, HWND_TOPMOST, 0, 0, 0, 0, kPutFlags);
}

// A window its app opened out of it (a picture out of a chat) lies over it, and it stays as long as the user is at either.
// It is over all others only by itself: under that one it is an ordinary window.
void EdgeDock::TendOver(Docked& d, ULONGLONG now)
{
    const HWND h = d.window;
    if (d.over && (!IsWindow(d.over) || !IsWindowVisible(d.over) || IsIconic(d.over))) {
        d.over = nullptr;
        if (d.out)
            d.showUntil = std::max(d.showUntil, now + kAnsweredMs); // the keys come back to it in a moment
    }
    if (d.out && front_ && front_ != h && front_ != d.over && !EdgeDocked(front_) && fresh_.erase(front_) > 0 && // (looked at once)
        (SameProgramWindow(front_, h) || OpenedFrom(front_, std::span(&h, 1)))) {
        d.over = front_;
        Log(L"edge dock: %p lies over %s, whose app opened it", front_, d.key.c_str());
    }
    if (!d.out || d.wasTop || (d.over != front_ && h != front_))
        return;
    const bool top = (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    if (top && d.over && d.over == front_ && !(GetWindowLongPtrW(d.over, GWL_EXSTYLE) & WS_EX_TOPMOST))
        SetWindowPos(h, d.over, 0, 0, 0, 0, kPutFlags);
    else if (!top && h == front_)
        SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, kPutFlags);
}

bool EdgeDock::InUse(const Docked& d) const { return d.asks || (front_ && (front_ == d.window || (d.out && (front_ == d.over || OwnPopup(d, front_))))); }

bool EdgeDock::PointerOn(const Docked& d, POINT p) const
{
    RECT r = d.way == Way::None ? d.rest : Out(d);
    const HMONITOR monitor = Monitor(d);
    const RECT screen = Info(monitor).rcMonitor;
    const LONG by = std::lround(12 * PopupScale(screen));
    InflateRect(&r, by, by);
    (!onRight || onRight(monitor) ? r.right : r.left) = !onRight || onRight(monitor) ? screen.right : screen.left; // the gap at the edge, too
    if (PtInRect(&r, p) || (tabs_ && d.out && tabs_->Near(p, r)))
        return true;
    const HWND at = WindowFromPoint(p);
    const HWND root = at ? GetAncestor(at, GA_ROOTOWNER) : nullptr;
    return root == d.window || OwnPopup(d, root);
}

void EdgeDock::Go(Docked& d, bool out)
{
    const HWND h = d.window;
    const ULONGLONG now = GetTickCount64();
    if (d.way == Way::Away) { // called back on its way: on from where it is seen
        if (!out)
            return;
        if (const RECT at = stopAway ? stopAway(h) : RECT{}; !IsRectEmpty(&at))
            d.from = at;
    }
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
    RECT from = std::exchange(d.from, RECT{});
    if (!out && IsZoomed(h) && away.slide) { // first as narrow as it was, then away
        std::function<void()> none;
        slide_->Stop(h);
        glide_->Stop(h);
        if (slideAway && slideAway(h, Out(d), away.frame, none)) {
            d.way = Way::Away;
            return;
        }
        from = Out(d);
    }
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
    const bool lost = now > d.since && now - d.since > (d.way == Way::Away ? kAwayLostMs : kLostMs); // told to go in this very round: since is later than now
    if (d.way == Way::Away) {
        if (Sliding(h) && !lost)
            return;
        if (lost && stopAway)
            stopAway(h);
        RECT is{};
        if (!IsIconic(h) && (IsZoomed(h) || (FrameOf(h, is) && MonitorFromRect(&is, MONITOR_DEFAULTTONULL)))) { // it did not go there
            d.way = Way::Cover;
            d.since = now;
            glide_->Under(h, Away(d).frame, {});
            return;
        }
    } else if (d.way == Way::Slide) {
        if (slide_->Failed(h)) { // no live picture of it: it goes itself
            d.since = now;
            glide_->To(h, d.out ? d.asked : Away(d).frame, d.out ? kInMs : kAwayMs, {});
            return;
        }
        if ((slide_->Moving(h) || glide_->Moving(h)) && !lost)
            return;
        slide_->Stop(h);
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
    }
    Transitions(h, !slideGone); // all it does from here on is drawn, its minimizing too (WentDown)
    d.way = Way::None;
    FrameOf(h, d.rest);
    if (d.out) {
        if (!IsZoomed(h))
            d.border = BorderOf(h);
        if (std::exchange(d.keys, false) && focus)
            focus(h);
        if (arrived)
            arrived(h);
        d.picturedAt = now;
        // An app that takes another size than asked: that one, at the edge all the same.
        if (const EdgeDockSize is{d.rest.right - d.rest.left, d.rest.bottom - d.rest.top, d.size.top};
            !IsZoomed(h) && !std::exchange(d.fitted, true) &&
            (std::abs(is.width - (d.asked.right - d.asked.left)) > 2 || std::abs(is.height - (d.asked.bottom - d.asked.top)) > 2)) {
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

// What was said while one was dragged goes at once: with the last docked one gone, nothing looks after it any more.
void EdgeDock::LetGo()
{
    if (handle_)
        handle_->Hide();
    if (std::exchange(slot_, false) && hint_)
        hint_->Hide();
    if (std::exchange(joins_, false) && welcome)
        welcome(nullptr, {});
    pulledFar_ = false;
    titleSince_ = 0;
}

void EdgeDock::Settle(Docked& d)
{
    RECT is{};
    if (!FrameOf(d.window, is))
        return;
    const RECT free = Free(Monitor(d));
    const bool moved = std::abs(is.left - d.rest.left) > 2 && std::abs(is.right - d.rest.right) > 2; // else: sized by one border
    if (moved && Leaves(d, is) >= 1) {
        d.leave = true;
        if (POINT p{}; joins_ && join && GetCursorPos(&p))
            join(d.window, p);
        LetGo();
        d.rest = is;
        PostMessageW(host_, WM_LEFT, 0, 0);
        return;
    }
    d.size = {is.right - is.left, is.bottom - is.top, is.top - free.top};
    kept_[EdgeDockEntry(d.key)].size = d.size;
    Save();
    Go(d, true);
}

bool EdgeDock::Drag(HWND window, bool start)
{
    if (start) {
        drag_ = {};
        const auto it = windows_.find(window);
        if (it == windows_.end() || paused_ || !dock || !staged || !staged() || EdgeDocked(window) || SizingPointer() || !Fits(window) ||
            WindowHasHigherIntegrity(window))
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
    const auto known = kept_.find(EdgeDockEntry(drag_.key));
    const EdgeDockSize size = known != kept_.end() && known->second.size.width > 0 ? known->second.size : EdgeDockFirstSize(drag_.before, free, scale);
    const bool tabs = std::ranges::any_of(docked_, [&](const auto& d) { return d->here && !d->leave && Monitor(*d) == monitor; });
    hint_->Show(EdgeDockOut(size, free, right, scale, tabs), screen, right, pull == EdgeDockPull::In);
}

bool EdgeDock::Minimize(HWND window, std::function<void()> release)
{
    const auto it = std::ranges::find_if(docked_, [&](const auto& d) { return d->window == window; });
    if (it == docked_.end() || !(*it)->here || IsIconic(window))
        return false;
    Docked& d = **it;
    if (!d.out && !IsZoomed(window)) { // in front, though not seen (Windows gave it the keys): the click calls it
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

bool EdgeDock::AwayOf(HWND window, RECT& docked, RECT& away) const
{
    const auto it = std::ranges::find_if(docked_, [&](const auto& d) { return d->window == window; });
    if (it == docked_.end() || !(*it)->here)
        return false;
    const EdgeDockAway to = Away(**it);
    docked = Out(**it);
    away = to.frame;
    return to.slide;
}

void EdgeDock::WentDown(HWND window)
{
    const auto it = std::ranges::find_if(docked_, [&](const auto& d) { return d->window == window; });
    if (it == docked_.end() || !(*it)->here || !(*it)->out || !slideGone || !IsIconic(window) || Sliding(window))
        return;
    Docked& d = **it;
    if (d.way != Way::None && d.way != Way::Slide)
        return;
    const EdgeDockAway away = Away(d);
    if (away.slide && slideGone(window, IsRectEmpty(&d.rest) || d.way == Way::Slide ? Out(d) : d.rest, Out(d), away.frame))
        slide_->Stop(window);
    SyncTimer();
}

bool EdgeDock::CoverMinimize(HWND window, std::function<void()> release)
{
    const auto it = std::ranges::find_if(docked_, [&](const auto& d) { return d->window == window; });
    if (it == docked_.end() || !(*it)->here || !slideAway || !release || IsIconic(window))
        return false;
    Docked& d = **it;
    const EdgeDockAway away = Away(d);
    if (d.way != Way::None || (!d.out && !IsZoomed(window)) || !away.slide)
        return false;
    Transitions(window, false); // nothing of Windows' beneath; on again once it is up, unseen (Arrive)
    if (slideAway(window, IsZoomed(window) ? Out(d) : Seen(d), away.frame, release))
        return true;
    return false;
}

bool EdgeDock::Call(HWND window, const std::function<void()>& raise)
{
    const auto it = std::ranges::find_if(docked_, [&](const auto& d) { return d->window == window; });
    if (it == docked_.end() || !(*it)->here || (*it)->leave || Cloaked(window) || IsZoomed(window))
        return false;
    Docked& d = **it;
    passed_ = false;
    d.frontAt = 0;
    d.tuckAt = 0;
    if (!d.out)
        Switch(window);
    d.out = true; // also one that is just being brought up again
    d.showUntil = GetTickCount64() + kTurnMs;
    if (IsIconic(window) || d.way == Way::Unfold)
        d.keys = true;
    else
        raise();
    SyncTimer();
    return true;
}

void EdgeDock::Grow()
{
    for (const Freed& f : std::exchange(freed_, {}))
        if (IsWindow(f.window) && !IsIconic(f.window) && !IsZoomed(f.window) && !(grow && grow(f.window, f.to)))
            glide_->To(f.window, f.to, kInMs, {});
}

bool EdgeDock::Glide(HWND window, const RECT& frame)
{
    if (!host_ || !IsWindow(window) || IsIconic(window) || IsHungAppWindow(window) || WindowHasHigherIntegrity(window))
        return false;
    if (!glide_)
        glide_ = std::make_unique<StageGlide>(host_, WM_GLIDED);
    glide_->To(window, frame, kInMs, {});
    return true;
}

float EdgeDock::Leaves(const Docked& d, const RECT& is) const
{
    const HMONITOR monitor = Monitor(d);
    const RECT free = Free(monitor);
    return EdgeDockLeaves(is, free, !onRight || onRight(monitor), MonitorFromRect(&is, MONITOR_DEFAULTTONEAREST) != monitor, PopupScale(free));
}

// How the one that is out is undocked: said beside its title bar as the pointer is there, and while it is dragged. Its place
// at the edge is shown then, too: let go there again, it stays docked.
void EdgeDock::SyncHandle(POINT p, ULONGLONG now)
{
    const Docked* on = nullptr;
    const Docked* moved = nullptr;
    RECT is{}, frame{};
    for (const auto& d : docked_) {
        if (!d->here || !d->out || d->leave || d->release || d->way != Way::None || IsZoomed(d->window) || stage_aside::Is(d->window) ||
            !FrameOf(d->window, is))
            continue;
        if (d->held && !EdgeDockSized(d->rest, is) && !StageNearRect(d->rest, is, 2))
            moved = d.get(), frame = is;
        else if (!d->held && !AnyButton() && !moved && EdgeDockTitle(p, is, PopupScale(Free(Monitor(*d)))) && WindowFromPoint(p) &&
                 GetAncestor(WindowFromPoint(p), GA_ROOTOWNER) == d->window)
            on = d.get(), frame = is;
    }
    const bool title = on != nullptr;
    titleSince_ = title ? (titleSince_ ? titleSince_ : now) : 0;
    titleSeen_ = title ? now : titleSeen_;
    const Docked* shown = moved ? moved : title && now - titleSince_ >= kTitleMs ? on : nullptr;
    const float part = moved ? Leaves(*moved, frame) : 0.f;
    const bool joins =
        moved && part >= 1 && welcome && EdgeDockJoins(p.x, Free(MonitorFromRect(&frame, MONITOR_DEFAULTTONEAREST))) && welcome(moved->window, p);
    if (std::exchange(joins_, joins) && !joins)
        welcome(nullptr, {});
    if (shown) {
        if (!handle_)
            handle_ = std::make_unique<EdgeDockHandle>(instance_);
        const HMONITOR monitor = moved ? MonitorFromRect(&frame, MONITOR_DEFAULTTONEAREST) : Monitor(*shown);
        handle_->Show(frame, Free(monitor), !onRight || onRight(Monitor(*shown)), part, joins);
    } else if (handle_ && (AnyButton() || now - titleSeen_ >= kTitleLeftMs)) {
        handle_->Hide();
    }
    pulledFar_ = moved && (pulledFar_ || part >= 1);
    if (moved && pulledFar_) {
        if (!hint_)
            hint_ = std::make_unique<EdgeDockHint>(instance_);
        const HMONITOR monitor = Monitor(*moved);
        hint_->Show(Out(*moved), Info(monitor).rcMonitor, !onRight || onRight(monitor), part < 1);
        slot_ = true;
    } else if (std::exchange(slot_, false) && hint_) {
        hint_->Hide();
    }
}

// Its app took it back under the others, or put it elsewhere, while it was out.
bool EdgeDock::Lost(const Docked& d, ULONGLONG now) const
{
    RECT is{};
    if (!d.out || d.way != Way::None || d.held || d.release || now - d.since < kLostMs || IsZoomed(d.window) || stage_aside::Is(d.window) ||
        (d.over && d.over == front_) || !FrameOf(d.window, is))
        return false;
    return MonitorFromRect(&is, MONITOR_DEFAULTTONULL) != Monitor(d) || !(GetWindowLongPtrW(d.window, GWL_EXSTYLE) & WS_EX_TOPMOST);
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
        const int rests = there.empty() ? -1 : EdgeDockRests(p.x, mi.rcMonitor, right, beside, scale);
        dwell = beside ? kSeamMs : rests > 0 ? kBesideMs : kEdgeMs;
        const RECT work = screen_air::Without(monitor, mi.rcWork, mi.rcMonitor);
        if (rests >= 0 && EdgeDockCalls(p.y, work, scale, p.y >= work.bottom && OwnWindowAt(p))) {
            std::vector<EdgeDockTurn> turns;
            for (const Docked* d : there)
                turns.push_back({d->out, d->usedAt});
            part = EdgeDockLatest(turns);
        }
        if (part >= 0 && std::ranges::any_of(there, [&](const Docked* d) { return d->out && PointerOn(*d, p); }))
            dwell = kOverMs;
    }
    const bool calls = call_.Step(part, AnyButton(), dwell, now), full = calls && FullScreenInFront(monitor);
    // Why the one that is out does not come, or none does, is said once for each time the pointer rests there.
    if (part < 0 || (calls && !full && !there[size_t(part)]->out)) {
        restSince_ = 0;
        restNoted_ = false;
    } else if (restSince_ == 0) {
        restSince_ = now;
    } else if (!restNoted_ && now - restSince_ >= kNoteMs && !PointerOn(*there[size_t(part)], p)) {
        restNoted_ = true;
        const Docked& d = *there[size_t(part)];
        Log(L"edge dock: the pointer rests at the edge, %s does not come (out %d, way %d, full screen %d, a button %d, in front %p)", d.key.c_str(), d.out,
            int(d.way), full, call_.blocked, front_);
    }
    return calls && !full ? part : -1;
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
        if (d->here && d->out && !d->leave && !d->release && !IsZoomed(d->window) && (!shown || d->usedAt > shown->usedAt) && (d->held || PointerOn(*d, p)))
            shown = d.get();
    // Held by its title bar it is on its way elsewhere; by its border, they go along with that.
    RECT frame = shown ? Seen(*shown) : RECT{};
    if (shown && shown->held && !EdgeDockSized(shown->rest, frame) && !StageNearRect(shown->rest, frame, 2))
        shown = nullptr;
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
    for (const auto& d : docked_) // a wider one still on its way out: beside that until it has gone
        if (d.get() != shown && !d->out && d->way == Way::Slide && Monitor(*d) == monitor) {
            const RECT here = frame, other = Out(*d);
            UnionRect(&frame, &here, &other);
        }
    tabs_->Show(tabs, shown->window, frame, Free(monitor), !onRight || onRight(monitor), shown->held);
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
        if (d.tuckAt && now >= d.tuckAt && !Sliding(h)) {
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
    if (d.way == Way::None && (Sliding(h) || stage_aside::Is(h)))
        return; // maximized or restored, its picture over it, itself maybe beside the screens
    if (d.out)
        d.tuckAt = 0;
    d.sent = d.sent && front_ == h;
    TendDialog(d, now);
    TendOver(d, now);
    const bool used = InUse(d) && !d.sent && (d.out || (!passed_ && now - d.frontAt >= kFrontMs));
    if (IsZoomed(h) && used) {
        d.out = true; // as large as it gets, until another window is in front
        d.rest = Info(Monitor(d)).rcMonitor;
        return;
    }
    if (d.out && d.way == Way::None && !d.leave) {
        if (arrived && now - d.picturedAt >= kPicturedMs) {
            d.picturedAt = now;
            arrived(h);
        }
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

void EdgeDock::Foreground()
{
    if (!docked_.empty() && !drag_.window)
        Watch();
}

void EdgeDock::Watch()
{
    const ULONGLONG now = GetTickCount64();
    TendBack();
    if (drag_.window)
        StepDrag(now);
    TendClosed(now);
    LookAtKeys(now);
    POINT p{};
    std::vector<Docked*> there;
    const int called = GetCursorPos(&p) ? Called(MonitorFromPoint(p, MONITOR_DEFAULTTONULL), p, there, now) : -1;
    const Docked* call = called >= 0 ? there[size_t(called)] : nullptr;
    if (call && call->way != Way::Unfold && (!call->out || Lost(*call, now)))
        Go(*there[size_t(called)], true);
    for (const auto& d : docked_)
        if (d->here && IsWindow(d->window))
            Step(*d, d.get() == call, now);
    SyncTabs(p, now);
    SyncHandle(p, now);
    KeepPace(now);
    SyncTimer();
}

// Who has the keys now. A docked one that is away and got them as the window in front went was not called: it stays away,
// and the desktop has them, as nothing is to be typed into a window unseen.
void EdgeDock::LookAtKeys(ULONGLONG now)
{
    const HWND front = FrontRoot();
    const bool other = front != front_;
    front_ = front;
    if (front && front != now_.window) {
        const auto docked = std::ranges::find_if(docked_, [&](const auto& d) { return d->window == front; });
        before_ = std::exchange(now_, Keys{front, PidOf(front), windows_.contains(front), SwitcherOf(front)});
        if (now_.ordinary && docked == docked_.end())
            last_ = front;
    }
    if (before_.window && before_.ordinary && Gone(before_.window) && other)
        wentAt_ = now;
    const auto it = std::ranges::find_if(docked_, [&](const auto& d) { return front && d->window == front && !d->out; });
    if (it == docked_.end()) {
        passed_ = false;
        return;
    }
    const Docked& d = **it;
    if (other) {
        (*it)->frontAt = now;
        givenAt_ = 0;
    } else if (!passed_ && now - d.frontAt >= kFrontMs) {
        return; // it has been called: what goes from now on does not matter
    }
    if (d.sent || d.release)
        return;
    EdgeDockKeys keys;
    keys.gone = before_.window && Gone(before_.window);
    keys.wentNow = wentAt_ && now - wentAt_ < kWentMs;
    keys.ownDialog = before_.window && before_.pid == PidOf(d.window) && !before_.ordinary;
    keys.ours = before_.pid == GetCurrentProcessId() && !before_.ordinary;
    keys.others = last_ && !Gone(last_);
    keys.let = LetForwardWithin(kLetMs);
    keys.switcher = before_.switcher;
    const bool was = std::exchange(passed_, passed_ || EdgeDockPassed(keys));
    if (!passed_ || now - givenAt_ < kGiveMs)
        return;
    if (!was)
        Log(L"edge dock: %s was given the keys as another window went, not called; it stays away", d.key.c_str());
    givenAt_ = now;
    GiveDesktopTheKeys(d.window);
}

// Frames of our own while one slides, and a moment ahead, as the pointer comes to rest at the edge (ui/dock_pace.h).
void EdgeDock::KeepPace(ULONGLONG now)
{
    const Docked* slides = nullptr;
    for (const auto& d : docked_)
        if (d->way == Way::Slide)
            slides = d.get();
    const bool soon = call_.part >= 0 && !call_.blocked && now - call_.since < kReadyMs;
    if (!slides && !soon) {
        if (pace_)
            pace_->Run(false);
        return;
    }
    POINT p{};
    GetCursorPos(&p);
    const HMONITOR monitor = slides ? Monitor(*slides) : MonitorFromPoint(p, MONITOR_DEFAULTTONEAREST);
    const RECT screen = Info(monitor).rcMonitor;
    if (!pace_)
        pace_ = std::make_unique<DockPace>(instance_);
    pace_->Run(true, POINT{!onRight || onRight(monitor) ? screen.right - 4 : screen.left, (screen.top + screen.bottom) / 2});
}

} // namespace wuyou
