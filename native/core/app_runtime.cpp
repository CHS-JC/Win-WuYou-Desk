#include "app_runtime.h"

#include "app_handlers.h"
#include "app_launch.h"
#include "bar.h"
#include "clock.h"
#include "closing_watch.h"
#include "crash_dump.h"
#include "desktop_helpers.h"
#include "extras_host.h"
#include "guard_process.h"
#include "host_messages.h"
#include "lifecycle_server.h"
#include "log.h"
#include "posted.h"
#include "render/capture.h"
#include "render/shutdown_wait.h"
#include "render/ui_font.h"
#include "resource.h"
#include "settings_server.h"
#include "shell/app_catalog.h"
#include "shell/desktop_agent_client.h"
#include "shell/desktop_icons.h"
#include "shell/feishu_source.h"
#include "shell/jump_list.h"
#include "shell/notification_listener.h"
#include "shell/process_integrity.h"
#include "shell/screen_air.h"
#include "shell/shell_duties.h"
#include "shell/shell_icon.h"
#include "shell/shell_launch.h"
#include "shell/system_chrome.h"
#include "shell/tasks_program.h"
#include "shell/tray_model.h"
#include "shell/update_checker.h"
#include "shell/usb_volume.h"
#include "shell/wechat_source.h"
#include "shell/switch_key.h"
#include "shell/touchpad_input.h"
#include "shell/file_search.h"
#include "shell/explorer_rest.h"
#include "shell/file_dialogs.h"
#include "shell/folder_takeover.h"
#include "shell/files_program.h"
#include "shell/win_key.h"
#include "ui/calendar_panel.h"
#include "ui/control_center.h"
#include "ui/desktop_gestures.h"
#include "ui/desktop_widgets.h"
#include "ui/edge_dock.h"
#include "ui/genie_minimize.h"
#include "ui/glass_menu.h"
#include "ui/ime_bubble.h"
#include "ui/layout_panel.h"
#include "ui/menu_bar.h"
#include "ui/notifications.h"
#include "shell/games.h"
#include "ui/popup_theme.h"
#include "ui/stage_host.h"
#include "ui/start_menu.h"
#include "ui/tray_panel.h"
#include "ui/window_overview.h"
#include "ui/window_preview.h"
#include "ui/window_switcher.h"
#include "win32_path.h"

#include <shellapi.h>

#include <algorithm>
#include <optional>
#include <string>
#include <unordered_set>

namespace wuyou {

namespace {

// WuYou's tray panel and control centre open above their entries on the
// bar; a click on the entry while one is open closes it (and must not reopen
// it: the press that deactivated it is the same click).
template<class Panel, class OpenFn> void TogglePopup(Panel& panel, OpenFn open)
{
    if (panel.Visible()) {
        panel.Close();
        return;
    }
    if (GetTickCount64() - panel.LastClosed() < 400 && panel.LastClosed() > g_app.switchedBarAt)
        return;
    open();
    g_app.notes->PanelsChanged();
}

// The bar a window goes down to and comes back from, and its app's entry there: the bar on the window's
// own display first, so with a bar on every display a window goes into the icon beside it rather than
// across the screens into another one (a minimized window counts as on the display it was restored on).
struct IconSpot {
    Bar* bar = nullptr;
    std::wstring key;
};

std::optional<IconSpot> FindIconSpot(HWND window)
{
    const HMONITOR own = WindowDisplayMonitor(window);
    std::optional<IconSpot> here, elsewhere;
    ForBars([&](Bar& bar) {
        if (here || !bar.Visible())
            return;
        for (const TaskItem& item : bar.Items())
            if (std::ranges::find(item.windows, window) != item.windows.end()) {
                if (bar.Monitor() == own)
                    here = IconSpot{&bar, item.key};
                else if (!elsewhere)
                    elsewhere = IconSpot{&bar, item.key};
                return;
            }
    });
    return here ? here : elsewhere;
}

// Where a window goes down to and comes back from: its app's icon on a bar. Auto-hidden, the bar comes up
// for the genie (RiseForGenie) and the icon is where it will be then: the layout stays while the bar is
// slid away. Used by the genie and, through the shell hook, by Windows' own minimize animation.
std::optional<RECT> GenieIconTarget(HWND window)
{
    const std::optional<IconSpot> spot = FindIconSpot(window);
    if (!spot)
        return std::nullopt;
    RECT icon = spot->bar->IconRect(spot->key); // the icon, not the plate round it: the window goes into what is drawn
    if (IsRectEmpty(&icon))
        icon = spot->bar->EntryRect(spot->key);
    if (IsRectEmpty(&icon)) { // not laid out yet: the middle of the bar
        const RECT r = spot->bar->BarRect();
        const LONG cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
        icon = RECT{cx - 1, cy - 1, cx + 1, cy + 1};
    }
    return icon;
}

// A window starts pouring into its icon or out of it: the bar with the icon comes up for the flight, as
// macOS's Dock rises for a minimize, and goes again once it has landed; the icon itself rises a little
// while the window pours, so it is plain which one it goes into or comes out of.
void RiseForGenie(HWND window, double holdMs, double pourMs)
{
    if (const std::optional<IconSpot> spot = FindIconSpot(window)) {
        spot->bar->HoldUp(UINT(std::clamp(holdMs, 100.0, 10000.0)));
        spot->bar->Pour(spot->key, std::clamp(pourMs, 100.0, 10000.0));
    }
}

// Where Work&Flow's flight layer goes: right under the lowest of the bars and the menu bar, as the windows
// it flies lie under them, over every other window. A picture never shows in front of a bar its window then
// comes up under. HWND_TOPMOST with none of them up. (The genie's goes over the bars, as macOS draws it over
// the Dock.)
HWND UnderBars()
{
    if (!g_app.bar)
        return HWND_TOPMOST;
    const HWND menu = g_app.menuBar ? g_app.menuBar->Hwnd() : nullptr;
    HWND lowest = HWND_TOPMOST;
    for (HWND w = GetTopWindow(nullptr); w && (GetWindowLongPtrW(w, GWL_EXSTYLE) & WS_EX_TOPMOST); w = GetWindow(w, GW_HWNDNEXT)) {
        if (!IsWindowVisible(w))
            continue;
        bool bar = w == menu;
        ForBars([&](Bar& b) { bar = bar || b.Holds(w); });
        if (bar)
            lowest = w;
    }
    return lowest;
}

// A window's picture as it last looked, kept by the genie or Work&Flow (Alt+Tab's cards, Win+Tab's overview,
// when DWM gives no live one).
std::shared_ptr<const WindowPicture> KeptPicture(HWND h)
{
    std::shared_ptr<const WindowPicture> p = g_app.genie ? g_app.genie->KeptPicture(h) : nullptr;
    if (!p && g_app.stage)
        p = g_app.stage->KeptPicture(h);
    return p;
}

// Windows' own animations off for a window brought back from minimized under its picture (it neither zooms out
// of the bar nor pours out of the Dock), and back.
void QuietWindow(HWND h, bool on)
{
    if (g_app.genie)
        g_app.genie->Quiet(h, on);
}

// Games seen running join Work&Flow's exclusions (stageExcluded), so the settings app lists them.
// A window is looked at once; an entry the user removed comes back the next time the game runs.
void RecordGames(const std::vector<TaskItem>& all)
{
    static std::unordered_set<HWND> looked;
    if (looked.size() > 4096)
        looked.clear();
    std::vector<std::wstring> found;
    for (const TaskItem& t : all)
        for (HWND h : t.windows)
            if (looked.insert(h).second)
                if (std::wstring entry = GameListEntry(h); !entry.empty() && std::ranges::find(found, entry) == found.end())
                    found.push_back(std::move(entry));
    if (found.empty() || !g_app.server)
        return;
    g_app.server->Modify([&](Settings& s) {
        for (const std::wstring& entry : found)
            if (std::ranges::none_of(s.stageExcluded, [&](const std::wstring& e) { return _wcsicmp(e.c_str(), entry.c_str()) == 0; })) {
                s.stageExcluded.push_back(entry);
                Log(L"stage: the game %s joins the excluded apps", entry.c_str());
            }
    });
}

void OnTasksChanged()
{
    const double t0 = ClockMs();
    WithdrawForegroundMessenger(g_app.alerts, g_app.notes.get(), &g_app.messengerBadges, g_app.wechat.get(), g_app.tray.get(), g_app.tasks.get());
    WithdrawForegroundBadgeApp();
    const std::vector<TaskItem> all = g_app.tasks->Snapshot(true);
    if (g_app.edgeDock)
        g_app.edgeDock->Update(all); // before the stage: it leaves these out
    RecordGames(all);
    SyncGamePause(false, false, &all);
    if (g_app.gamePause.paused)
        return;
    if (g_app.stage)
        g_app.stage->Update(all);
    if (g_app.trayPanel)
        g_app.trayPanel->SetAttention(all);
    ForMenuBars([](MenuBar& bar) { bar.TrayChanged(); }); // the kept apps' tray icons wait for attention as the tray's do
    const double t1 = ClockMs();
    const auto items = BarItems(&all);
    const double t2 = ClockMs();
    ForBars([&](Bar& bar) { bar.SetItems(items); });
    if (g_app.preview)
        g_app.preview->Refresh(ActiveBar().Items());
    const double t3 = ClockMs();
    if (g_app.start)
        g_app.start->Refresh();
    const double t4 = ClockMs();
    if (t4 - t0 > 20)
        Log(L"tasks: changes took %.0f ms (stage %.0f, preview %.0f, bar %.0f, start %.0f)", t4 - t0, t1 - t0, t2 - t1, t3 - t2, t4 - t3);
}

// Launchpad, the now-playing entry and the folder stack: theirs the bars' extra entries and popups.
void MakeExtras(HINSTANCE instance)
{
    g_app.extras = std::make_unique<ExtrasHost>(instance, *g_app.catalog, [](const std::function<void(Bar&)>& each) { ForBars(each); });
    g_app.extras->onNotice = [](Notice n) {
        if (g_app.notes)
            g_app.notes->Post(std::move(n));
    };
    g_app.extras->onPanelsChanged = [] { g_app.notes->PanelsChanged(); };
    g_app.extras->onOpenSettings = [](const wchar_t* page) {
        if (g_app.widgets)
            g_app.widgets->ClearAddTarget();
        OpenSettings(page);
    };
    g_app.extras->SetAppMenu(ShowCatalogMenu, g_app.menu.get());
}

void BindNoteAndWidgetCallbacks()
{
    g_app.widgets->onStatusRequest = UpdateStatus;
    g_app.widgets->menu = g_app.menu.get();
    g_app.widgets->onAddWidgets = [] { OpenSettings(L"widgets"); };
    g_app.widgets->onPickApps = [](const std::vector<std::wstring>& chosen, std::function<void(const std::vector<CatalogApp>&)> done) {
        if (g_app.extras)
            g_app.extras->PickApps(Tr(L"Add apps to the box"), chosen, [done = std::move(done)](const std::optional<std::vector<CatalogApp>>& picked) {
                if (picked)
                    done(*picked);
            });
    };
    g_app.widgets->onCalendar = [] {
        if (!g_app.calendar->Visible())
            ToggleCalendar();
    };
    g_app.notes->bellRect = [] { return ActiveBar().EntryRect(L"#notify"); };
    g_app.notes->barRect = [] { return ActiveBar().BarRect(); };
    g_app.notes->onUnread = [](int n) { ForBars([&](Bar& bar) { bar.SetUnread(n); }); };
    g_app.notes->onActivate = [](const Notice& n) { return RunNoticeAction(NoticeEnv(), n); };
    g_app.notes->quietIsOurs = g_app.control->quietIsOurs = [] { return g_app.chrome && g_app.chrome->QuietIsOurs(); };
    g_app.control->onDnd = [](bool on) { g_app.notes->SetDoNotDisturb(on), ForBars([on](Bar& bar) { bar.SetDoNotDisturb(on); }); };
    g_app.notes->held = BarPopupOpen;
}

void BindStartMenuCallbacks(Settings& settings)
{
    g_app.start->onOpenChanged = [](bool open) {
        if (g_app.winKey)
            g_app.winKey->SetStartMenuOpen(open);
    };
    g_app.start->onSize = [](const std::wstring& name) { g_app.server->Modify([&](Settings& s) { s.startSize = name; }); };
    g_app.start->onIcon = [](const std::wstring& name) { g_app.server->Modify([&](Settings& s) { s.startIcon = name; }); };
    if (settings.startSize.empty())
        g_app.start->onSize(g_app.start->SizeName());
    if (settings.startIcon.empty())
        g_app.start->onIcon(g_app.start->IconSizeName());
    g_app.start->onPin = [](const PinnedApp& pin) {
        if (g_app.server)
            g_app.server->Modify([&](Settings& s) {
                if (auto pins = s.pins.value_or(std::vector<PinnedApp>{}); AddUniquePin(pins, pin))
                    s.pins = std::move(pins);
            });
    };
}

void AbortStuckShutdown(HANDLE mutex, const wchar_t* reason)
{
    g_app.chrome.reset();
    Log(L"%s", reason);
    ReleaseMutex(mutex);
    ShutdownLog();
    TerminateProcess(GetCurrentProcess(), 0);
}

struct RemoteDropPayload {
    std::wstring key;
    std::vector<std::wstring> paths;
};

void InitializeDesktopAgent()
{
    if (CurrentPrivilegeMode() != PrivilegeMode::ElevatedSplit)
        return;
    g_app.desktopAgentStopping.store(false);
    DesktopAgentCallbacks cb;
    cb.onAgentPidChanged = [](DWORD pid) {
        if (g_app.desktopAgentStopping.load())
            return;
        if (pid) {
            WriteAgentPid(pid);
        } else {
            ClearAgentPid();
            if (g_app.host)
                PostMessageW(g_app.host, WM_WUYOU_AGENT_DRAG_LEAVE, 0, 0);
        }
    };
    cb.onTrayChanged = [] {
        if (!g_app.desktopAgentStopping.load() && g_app.tray)
            g_app.tray->NotifyRemoteChanged(false);
    };
    cb.onYieldChanged = [] {
        if (!g_app.desktopAgentStopping.load() && g_app.tray)
            g_app.tray->NotifyRemoteChanged(true);
    };
    cb.onDragOver = [](POINT pt) -> AgentDragOverResult {
        if (g_app.desktopAgentStopping.load())
            return {};
        HWND host = g_app.host;
        if (!host)
            return {};
        uint32_t seq = 0;
        {
            std::lock_guard g(g_app.remoteDragOver.mutex);
            seq = ++g_app.remoteDragOver.seq;
            if (seq == 0)
                seq = ++g_app.remoteDragOver.seq;
            g_app.remoteDragOver.pt = pt;
            g_app.remoteDragOver.done = false;
            g_app.remoteDragOver.allow = false;
            g_app.remoteDragOver.key.clear();
        }
        DWORD_PTR answer = 0;
        if (!SendMessageTimeoutW(host, WM_WUYOU_AGENT_DRAG_OVER, static_cast<WPARAM>(seq), 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 250, &answer))
            return {};
        std::lock_guard g(g_app.remoteDragOver.mutex);
        if (seq != g_app.remoteDragOver.seq || !g_app.remoteDragOver.done)
            return {};
        return {g_app.remoteDragOver.allow, g_app.remoteDragOver.key};
    };
    cb.onDragLeave = [] {
        if (!g_app.desktopAgentStopping.load() && g_app.host)
            PostMessageW(g_app.host, WM_WUYOU_AGENT_DRAG_LEAVE, 0, 0);
    };
    cb.onDropFiles = [](const std::wstring& key, const std::vector<std::wstring>& paths) -> bool {
        if (g_app.desktopAgentStopping.load() || !g_app.host || key.empty() || paths.empty())
            return false;
        return PostOwned(g_app.host, WM_WUYOU_AGENT_DROP_FILES, 0, std::make_unique<RemoteDropPayload>(RemoteDropPayload{key, paths}));
    };
    DesktopAgentClientOptions opts;
    opts.corePid = GetCurrentProcessId();
    opts.generation = ActiveInstanceGeneration();
    g_app.desktopAgent = std::make_unique<DesktopAgentClient>(std::move(cb), std::move(opts));
    if (g_app.tray)
        g_app.tray->SetDesktopAgent(g_app.desktopAgent.get());
}

} // namespace

// The part of a screen Win+Tab's overview spreads the windows in: its work area less the bars on it (the menu
// bar, the Dock), which stay over the overview as they stay over the windows. The list of the layouts stands in it, too.
namespace {

RECT AreaBesideBars(HMONITOR monitor, bool stays, bool air)
{
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(monitor, &mi))
        return RECT{};
    mi.rcWork = screen_air::Ahead(monitor, mi.rcWork, GetTickCount64());
    const RECT work = air ? mi.rcWork : screen_air::Without(monitor, mi.rcWork, mi.rcMonitor);
    RECT a = work;
    auto cut = [&](RECT b) {
        RECT on{};
        if (IsRectEmpty(&b) || !IntersectRect(&on, &b, &mi.rcMonitor))
            return;
        if (on.right - on.left >= on.bottom - on.top) { // across the screen: at its top or its bottom
            if (on.top + on.bottom < mi.rcMonitor.top + mi.rcMonitor.bottom)
                a.top = std::max(a.top, on.bottom);
            else
                a.bottom = std::min(a.bottom, on.top);
        } else if (on.left + on.right < mi.rcMonitor.left + mi.rcMonitor.right) {
            a.left = std::max(a.left, on.right);
        } else {
            a.right = std::min(a.right, on.left);
        }
    };
    ForBars([&](Bar& b) {
        if (b.Monitor() == monitor && (!stays || b.Stays()))
            cut(b.BarRect());
    });
    if (g_app.menuBar)
        cut(g_app.menuBar->BarRect());
    return a.right - a.left > 200 && a.bottom - a.top > 200 ? a : work;
}

// Where Work&Flow lays windows out. While the taskbar is in view they float: its margin is part of the work area
// (bar_air.h). Put aside, or hidden for good, it leaves them the whole screen.
RECT StageFreeArea(HMONITOR monitor)
{
    RECT a = AreaBesideBars(monitor, true, true);
    if (!g_app.displaySettings.bar) { // Windows' own taskbar stands there: a margin all the same
        const LONG gap = std::lround(kScreenAir * PopupScale(a));
        InflateRect(&a, -gap, -gap);
    }
    return a;
}

// Where a docked window comes out: it has a margin of its own.
RECT DockFreeArea(HMONITOR monitor) { return AreaBesideBars(monitor, true, false); }

} // namespace

RECT OverviewArea(HMONITOR monitor) { return AreaBesideBars(monitor, false, true); }

AppState g_app;

AppState::AppState() = default;
AppState::~AppState() = default;

Bar& ActiveBar() { return *(g_app.activeBar ? g_app.activeBar : g_app.bar.get()); }

Bar* WinKeyBar() { return g_app.barOn.value_or(true) ? (g_app.activeBar ? g_app.activeBar : g_app.bar.get()) : nullptr; }

void AddTrayIcon()
{
    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = g_app.host;
    nid.uID = kTrayId;
    nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    nid.uCallbackMessage = WM_TRAY;
    nid.hIcon = static_cast<HICON>(
        LoadImageW(g_app.instance, MAKEINTRESOURCEW(IDI_WUYOU), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    wcscpy_s(nid.szTip, L"WuYou");
    bool modifiedExisting = false;
    DWORD addErr = 0;
    g_app.trayAdded = TryRegisterTrayIcon(
        [&] {
            if (Shell_NotifyIconW(NIM_ADD, &nid) != FALSE)
                return true;
            addErr = GetLastError();
            return false;
        },
        [&] { return Shell_NotifyIconW(NIM_MODIFY, &nid) != FALSE; }, &modifiedExisting);
    const DWORD err = g_app.trayAdded ? 0 : addErr;
    DestroyIcon(nid.hIcon);
    static bool failLogged = false;
    static DWORD lastErr = 0;
    static HWND lastFirst = nullptr;
    if (!g_app.trayAdded) {
        HWND first = FindWindowW(L"Shell_TrayWnd", nullptr);
        if (!failLogged || err != lastErr || first != lastFirst) {
            failLogged = true;
            lastErr = err;
            lastFirst = first;
            const bool hosting = g_app.tray && g_app.tray->Hosting();
            const bool yielded = g_app.tray && g_app.tray->HostYielded();
            const auto reason = g_app.tray ? g_app.tray->HostYieldReason() : TrayHostYieldReason::None;
            Log(L"tray: could not add WuYou's notification icon (err=%lu first=0x%p host=%d yielded=%d reason=%s); will retry", err, static_cast<void*>(first),
                hosting ? 1 : 0, yielded ? 1 : 0, YieldReasonName(reason));
            LogShellTrayWindows();
        }
        return;
    }
    failLogged = false;
    nid.uVersion = NOTIFYICON_VERSION_4;
    if (!Shell_NotifyIconW(NIM_SETVERSION, &nid))
        Log(L"tray: could not set notification icon version");
    Log(modifiedExisting ? L"tray: WuYou notification icon updated (already registered)" : L"tray: WuYou notification icon added");
}

void RemoveTrayIcon()
{
    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = g_app.host;
    nid.uID = kTrayId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    g_app.trayAdded = false;
}

// Win+<key> (or Win+Ctrl+<key>), a public system shortcut (D11).
// UIA and popup discovery run on the tray worker, including explicit fallback.
void OpenTray()
{
    if (g_app.tray)
        g_app.tray->OpenSystemTray();
}

void OpenSystem(const std::wstring& what)
{
    if (what == L"network" || what == L"volume" || what == L"battery") {
        g_app.control->Open(ActiveBar().EntryRect(L"#status"), ActiveBar().BarRect());
        g_app.notes->PanelsChanged();
        Log(L"start: system entry %s (control centre)", what.c_str());
        return;
    }
    if (what == L"lock") {
        LockWorkStation();
        return;
    }
    if (what == L"tray") {
        g_app.trayPanel->Open(ActiveBar().EntryRect(L"#tray"), ActiveBar().BarRect(), ActiveBar().PreviousForeground());
        g_app.notes->PanelsChanged();
        Log(L"start: system entry tray (tray panel)");
        return;
    }
    if (what == L"account") {
        LaunchRequest req;
        req.target = L"ms-settings:yourinfo";
        req.kind = LaunchTargetKind::Uri;
        req.privilege = LaunchPrivilege::ShellDefault;
        req.show = SW_SHOWNORMAL;
        ShellLaunchAsync(std::move(req));
    }
    Log(L"start: system entry %s", what.c_str());
}

void UpdateStatus()
{
    if (g_app.gamePause.paused)
        return;
    g_app.statusAskedAt = GetTickCount64();
    ApplyPerformance(false);
    if (g_app.status)
        g_app.status->Refresh();
}

void ToggleTray(RECT)
{
    TogglePopup(*g_app.trayPanel, [] { g_app.trayPanel->Open(ActiveBar().EntryRect(L"#tray"), ActiveBar().BarRect(), ActiveBar().PreviousForeground()); });
}

void ToggleControl(RECT)
{
    TogglePopup(*g_app.control, [] { g_app.control->Open(ActiveBar().EntryRect(L"#status"), ActiveBar().BarRect()); });
}

void ToggleCalendar()
{
    TogglePopup(*g_app.calendar, [] { g_app.calendar->Open(ActiveBar().EntryRect(L"#clock"), ActiveBar().BarRect()); });
}

void ToggleStart(RECT)
{
    if (g_app.start->Visible()) {
        g_app.start->Close(false);
        return;
    }
    // A click on the logo while the menu is open first deactivates (closes) it;
    // that click must not open it again.
    if (GetTickCount64() - g_app.start->LastClosed() < 400 && g_app.start->LastClosed() > g_app.switchedBarAt)
        return;
    g_app.start->Open(ActiveBar().BarRect(), ActiveBar().EntryRect(L"#start"), ActiveBar().PreviousForeground());
    g_app.notes->PanelsChanged();
}

// The bar module on or off (its menu, the tray icon's). Off, its popups close and Windows' own
// taskbar and banners take over again (ApplySettings).
void SetBarModule(bool on)
{
    g_app.server->Modify([on](Settings& s) { s.bar = on; });
}

void SetWidgetsModule(bool on)
{
    g_app.server->Modify([on](Settings& s) { s.widgets = on; });
}

// Work&Flow from the bar (its menu, the control centre); the widgets keep their side and leave the strip room.
void SetStageManager(bool on)
{
    g_app.server->Modify([on](Settings& s) { s.stageManager = on; });
}

// An app's window docked at the screen's edge, or an ordinary one again.
void DockAtEdge(const std::wstring& key, bool on)
{
    g_app.server->Modify([&](Settings& s) {
        std::erase_if(s.edgeDockApps, [&](const std::wstring& entry) { return StageAppExcluded({entry}, key); });
        if (on)
            s.edgeDockApps.push_back(EdgeDockEntry(key));
    });
}

AppMenuEnv MenuEnv()
{
    return {
        g_app.host,
        g_app.menu.get(),
        g_app.tasks.get(),
        g_app.server.get(),
        g_app.stage.get(),
        []() -> Bar& { return ActiveBar(); },
        [](const wchar_t* page) {
            if (g_app.widgets)
                g_app.widgets->ClearAddTarget();
            OpenSettings(page);
        },
        [] { return g_app.userSettings.bar; },
        [] { return g_app.userSettings.widgets; },
        [] { return g_app.userSettings.stageManager; },
        SetBarModule,
        SetWidgetsModule,
        SetStageManager,
        [] { return g_app.gamePause.paused; },
        ResumeFromGamePause,
        [](const std::wstring& key) { return StageAppExcluded(g_app.userSettings.edgeDockApps, key); },
        DockAtEdge,
        [] { return g_app.displaySettings.stageBar; },
        ToggleBarAside,
    };
}

NoticeActionEnv NoticeEnv()
{
    return {
        g_app.tray.get(),
        g_app.tasks.get(),
        g_app.wechat.get(),
        [](const wchar_t* page) {
            if (g_app.widgets)
                g_app.widgets->ClearAddTarget();
            OpenSettings(page);
        },
        [](const std::wstring& path) { return g_app.extras && g_app.extras->CopyFromDesk(path); },
    };
}

void ShowMenu(POINT pt) { ShowBarContextMenu(MenuEnv(), pt); }

void ShowLaunchpadMenu(POINT pt) { ShowLaunchpadContextMenu(MenuEnv(), pt); }

void ShowStartMenu(POINT pt) { ShowStartContextMenu(MenuEnv(), pt); }

void ShowItemMenu(const std::wstring& key, POINT pt) { ShowTaskItemMenu(MenuEnv(), key, pt); }

void ShowCatalogMenu(const CatalogApp& app, POINT pt, std::function<void(bool)> done, std::vector<AppMenuExtra> extras)
{
    ShowCatalogAppMenu(MenuEnv(), app, pt, std::move(done), std::move(extras));
}

void ShowOverflow(const std::vector<std::wstring>& keys, RECT anchor) { ShowOverflowAppsMenu(MenuEnv(), keys, anchor); }

void Reorder(const std::wstring& key, int to) { ReorderBarTask(MenuEnv(), key, to); }

void HandleForegroundTaskChange(HWND window)
{
    if (g_app.switcher)
        g_app.switcher->Foreground(window);
    if (g_app.edgeDock)
        g_app.edgeDock->Foreground();
    const bool clearedMessenger =
        WithdrawForegroundMessenger(g_app.alerts, g_app.notes.get(), &g_app.messengerBadges, g_app.wechat.get(), g_app.tray.get(), g_app.tasks.get());
    const bool clearedBadgeApp = WithdrawForegroundBadgeApp();
    if ((clearedMessenger || clearedBadgeApp) && g_app.host)
        PostMessageW(g_app.host, WM_BADGES, 0, 0);
    if (g_app.host)
        PostMessageW(g_app.host, WM_GAME_WATCH, 1, 0);
}

void InitializeSubsystems(HINSTANCE instance, Settings& settings)
{
    StartShellLaunch();
    g_app.bar = std::make_unique<Bar>(instance, g_app.capturable);
    g_app.activeBar = g_app.bar.get();
    Surface::SetGlassHost(g_app.bar.get());
    Surface::SetCapturable(g_app.capturable);
    g_app.menu = std::make_unique<GlassMenu>(instance);
    StartJumpListIndex(settings.windowsContextMenu);
    g_app.tasks = std::make_unique<TaskModel>(g_app.host, OnTasksChanged, [](const std::wstring& exe) { return g_app.tray->OpenExisting(exe); });
    g_app.tasks->SetOnFlash([](HWND window) {
        DWORD pid = 0;
        GetWindowThreadProcessId(window, &pid);
        const std::wstring program = ProgramOf(window);
        MessengerFlashed(program, pid);
        BadgeAppFlashed(window, program);
    });
    g_app.tasks->SetOnForeground(HandleForegroundTaskChange);
    g_app.catalog = std::make_unique<AppCatalog>(g_app.host, WM_CATALOG);
    g_app.start = std::make_unique<StartMenu>(instance, *g_app.tasks, *g_app.catalog);
    MakeExtras(instance);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    g_app.catalog->PrefetchStartIcons(StartMenu::TileIconPx(PopupScale(mi.rcWork)));
    g_app.start->onSystem = OpenSystem, g_app.start->SetPowerNotify(g_app.host, WM_NOTICE);
    g_app.start->menu = g_app.menu.get();
    g_app.notes = std::make_unique<Notifications>(instance);
    g_app.notes->onUpdatePopupShown = [] {
        if (g_app.updates)
            g_app.updates->AcknowledgePreparedUpdate();
    };
    g_app.tray = std::make_unique<TrayModel>(g_app.host, WM_TRAY_ICONS, [] {
        std::vector<PinnedApp> names;
        for (const auto& app : g_app.catalog->Apps())
            names.push_back(AppCatalog::PinFor(app));
        return names;
    });
    InitializeDesktopAgent();
    g_app.trayPanel = std::make_unique<TrayPanel>(instance, *g_app.tray);
    g_app.trayPanel->onSystemTray = OpenTray;
    g_app.trayPanel->SetAttention(g_app.tasks->Snapshot(true));
    g_app.control = std::make_unique<ControlCenter>(instance);
    g_app.control->onChanged = UpdateStatus, g_app.control->onStage = SetStageManager;
    g_app.start->onStatusRequest = UpdateStatus;
    g_app.calendar = std::make_unique<CalendarPanel>(instance);
    InitializeMenuBar(instance);
    g_app.widgets = std::make_unique<DesktopWidgets>(instance);
    g_app.widgets->ReloadLanguage();
    g_app.stage = std::make_unique<StageHost>(instance, *g_app.tasks);
    g_app.stage->onCoverSoon = [](HMONITOR monitor) {
        ForBars([&](Bar& bar) {
            if (bar.Monitor() == monitor)
                bar.ExpectCover(1200);
        });
    };
    g_app.stage->underBars = UnderBars;
    g_app.stage->freeArea = StageFreeArea;
    g_app.edgeDock = std::make_unique<EdgeDock>(instance);
    g_app.edgeDock->freeArea = DockFreeArea;
    g_app.edgeDock->onRight = [](HMONITOR monitor) { return !g_app.stage->StripOnRight(monitor); };
    g_app.edgeDock->taken = [](HWND window) { return g_app.stage->Release(window); };
    g_app.edgeDock->staged = [] { return g_app.stage->Enabled(); };
    g_app.edgeDock->arrived = [](HWND window) { g_app.stage->PictureDocked(window); };
    g_app.edgeDock->icon = [](const std::wstring& key, int px) { return g_app.tasks ? g_app.tasks->Icon(key, px) : IconImage{}; };
    g_app.edgeDock->focus = [](HWND window) { SetForegroundWindow(window); };
    g_app.edgeDock->grow = [](HWND window, const RECT& to) { return g_app.stage->Grow(window, to); };
    g_app.edgeDock->slideAway = [](HWND window, const RECT& docked, const RECT& away, std::function<void()>& release) {
        return g_app.stage->SlideAway(window, docked, away, release);
    };
    g_app.edgeDock->slideGone = [](HWND window, const RECT& from, const RECT& docked, const RECT& away) {
        return g_app.stage->SlideGone(window, from, docked, away);
    };
    g_app.stage->dockedDown = [](HWND window) {
        if (g_app.edgeDock)
            g_app.edgeDock->WentDown(window);
    };
    g_app.stage->bringDown = g_app.edgeDock->bringDown = [](HWND window, std::function<void()> minimize) {
        if (!g_app.genie || !g_app.genie->Minimize(window, minimize))
            minimize();
    };
    g_app.stage->keptElsewhere = [](HWND window, ULONGLONG than, SIZE& full) { return g_app.genie ? g_app.genie->KeptPicture(window, than, full) : nullptr; };
    g_app.edgeDock->welcome = [](HWND window, POINT at) { return g_app.stage->Welcome(window, at); };
    g_app.edgeDock->join = [](HWND window, POINT at) { g_app.stage->Join(window, at); };
    g_app.edgeDock->sliding = [](HWND window) { return g_app.stage->Sliding(window); };
    g_app.edgeDock->stopAway = [](HWND window) { return g_app.stage->StopAway(window); };
    g_app.edgeDock->undocked = [](const std::wstring& key) { DockAtEdge(key, false); };
    g_app.edgeDock->dock = [](const std::wstring& key) {
        if (!StageAppExcluded(g_app.userSettings.edgeDockApps, key)) {
            DockAtEdge(key, true);
            return;
        }
        const std::vector<TaskItem> all = g_app.tasks->Snapshot(true); // its app has one docked, or had: this one now
        g_app.edgeDock->Update(all);
        g_app.stage->Update(all);
    };
    g_app.stage->dragged = [](HWND window, bool start) { return g_app.edgeDock && g_app.edgeDock->Drag(window, start); };
    g_app.stage->dockedAway = [](HWND window, RECT& docked, RECT& away) { return g_app.edgeDock && g_app.edgeDock->AwayOf(window, docked, away); };
    g_app.stage->docking = [](HWND window) { return g_app.edgeDock && g_app.edgeDock->Taking(window); };
    g_app.genie = std::make_unique<GenieMinimize>(instance, GenieIconTarget,
                                                  [](HWND window) { return EdgeDocked(window) || (g_app.stage && g_app.stage->OwnsMinimize(window)); });
    g_app.genie->SetHandOff(
        [](HWND window, std::function<void()> release) {
            if (EdgeDocked(window))
                return g_app.edgeDock && g_app.edgeDock->CoverMinimize(window, std::move(release));
            return g_app.stage && g_app.stage->CoverMinimize(window, std::move(release));
        },
        [](HWND window) {
            if (!g_app.stage)
                return;
            const bool docked = window && EdgeDocked(window);
            if (docked)
                g_app.stage->PictureDocked(window);
            g_app.stage->PrimeCover(docked ? nullptr : window);
        });
    g_app.genie->SetZoom(
        [](HWND window, std::function<void()> release, bool guess) { return g_app.stage && g_app.stage->CoverZoom(window, std::move(release), guess); },
        [](HWND window) {
            if (g_app.stage)
                g_app.stage->LiveSoon(window);
        });
    SetWindowMoves(
        {[](HWND window, std::function<void()> release) { return g_app.stage && g_app.stage->CoverZoom(window, std::move(release)); },
         [](HWND window, std::function<void()> release) {
             return (g_app.edgeDock && g_app.edgeDock->Minimize(window, release)) || (g_app.stage && g_app.stage->CoverMinimize(window, std::move(release)));
         },
         [](HWND window, const RECT& frame) {
             return !EdgeDocked(window) && ((g_app.stage && g_app.stage->ToSide(window, frame)) || (g_app.edgeDock && g_app.edgeDock->Glide(window, frame)));
         },
         [](std::vector<HWND>& open) { return g_app.stage && g_app.stage->ToDesktop(open); }, [] { return g_app.stage && g_app.stage->FromDesktop(); }});
    g_app.genie->SetRise(RiseForGenie);
    g_app.genie->SetHardwareHost(g_app.bar.get());
    g_app.genie->SetLand([](HWND window) {
        double ms = 0;
        ForBars([&](Bar& bar) {
            if (bar.GiveWay(window))
                ms = std::max(ms, BarPainter::kSlideOutMs + 40.0);
        });
        return ms;
    });
    g_app.genie->SetDock([](HWND window) -> std::optional<GenieDirection> {
        const std::optional<IconSpot> spot = FindIconSpot(window);
        if (!spot)
            return std::nullopt;
        switch (spot->bar->Edge()) {
        case BarEdge::Top: return GenieDirection::Up;
        case BarEdge::Left: return GenieDirection::Left;
        case BarEdge::Right: return GenieDirection::Right;
        case BarEdge::Bottom: break;
        }
        return GenieDirection::Down;
    });
    g_app.genie->SetStandInIcon([](HWND window, int px) {
        const std::optional<IconSpot> spot = FindIconSpot(window);
        return spot && g_app.tasks ? g_app.tasks->Icon(spot->key, px) : IconImage{};
    });
    g_app.tasks->SetMinimizeTarget(GenieIconTarget); // Windows' own minimize goes into the icon too, genie or not
    // A window of a stage goes to its strip and comes back out of its card, Work&Flow's way: covered
    // before it goes, the bar's click on one waiting brings its set back.
    TaskModel::SetWindowSteps(
        [](HWND w, std::function<void()> step) {
            if (g_app.edgeDock && g_app.edgeDock->Minimize(w, step))
                return true;
            if (g_app.stage && g_app.stage->CoverMinimize(w, step))
                return true;
            return g_app.genie && g_app.genie->Minimize(w, std::move(step));
        },
        [](HWND w, std::function<void()> step) {
            if (g_app.edgeDock && g_app.edgeDock->Call(w, step))
                return true;
            if (g_app.stage && g_app.stage->BringBack(w))
                return true;
            return g_app.genie && g_app.genie->Restore(w, std::move(step));
        },
        [](HWND w, std::function<void()> step) {
            return (g_app.edgeDock && g_app.edgeDock->Call(w, step)) || (g_app.genie && g_app.genie->Forward(w, std::move(step)));
        });
    g_app.status = std::make_unique<SystemStatusReader>(g_app.host, WM_STATUS, WM_VOLUME);
    g_app.usb = std::make_unique<UsbVolumeMonitor>([host = g_app.host] { PostMessageW(host, WM_USB, 0, 0); });
    BindNoteAndWidgetCallbacks();
    g_app.preview = std::make_unique<WindowPreview>(instance);
    g_app.switcher = std::make_unique<WindowSwitcher>(
        instance,
        [] {
            std::vector<SwitchWindow> windows;
            if (g_app.tasks)
                for (const TaskItem& t : g_app.tasks->Snapshot(true))
                    for (HWND h : t.windows)
                        windows.push_back({h, t.key, t.name});
            return windows;
        },
        [](const std::wstring& key, int px) { return g_app.tasks ? g_app.tasks->Icon(key, px) : IconImage{}; });
    // A card with no live picture shows the one kept of its window (as it last looked); a minimized window
    // chosen comes up under its picture with its own animation off (it neither zooms out of the bar nor pours
    // out of the Dock).
    g_app.switcher->SetPictures(KeptPicture);
    g_app.switcher->SetQuiet(QuietWindow);
    // Win+Tab: the same windows in the same order, spread over the screen.
    g_app.overview = std::make_unique<WindowOverview>(
        instance, [] { return g_app.switcher ? g_app.switcher->Ordered() : std::vector<SwitchWindow>{}; },
        [](const std::wstring& key, int px) { return g_app.tasks ? g_app.tasks->Icon(key, px) : IconImage{}; });
    g_app.overview->SetPictures(KeptPicture);
    g_app.overview->SetQuiet(QuietWindow);
    g_app.overview->underBars = UnderBars;
    g_app.overview->area = OverviewArea;
    g_app.overview->taskView = OpenSystemTaskView;
    // Four fingers sideways, three down (touchpadGestures): the desktops, Show Desktop, following the fingers.
    g_app.desktopSwipe = std::make_unique<DesktopGestures>(instance);
    g_app.desktopSwipe->underBars = UnderBars;
    g_app.ime = std::make_unique<ImeBubble>(instance);
    g_app.layouts = std::make_unique<LayoutPanel>(instance);
    g_app.layoutSwitch = std::make_unique<LayoutSwitch>();
    ConfigureBar(*g_app.bar);
    g_app.displaysReady = true;
    WaitForShell();
    ApplySettings(settings);
    g_app.bar->SetItems(BarItems());
    g_app.updates = std::make_unique<UpdateChecker>(g_app.host, WM_UPDATE_READY, settings.autoUpdate);
    g_app.server = std::make_unique<SettingsServer>(g_app.host, settings, std::wstring{}, std::wstring{}, [](bool on) {
        if (g_app.updates)
            g_app.updates->SetAutoCheck(on);
    });
    g_app.onRestartStandard = [] {
        if (!CanDeElevateToShell(CurrentPrivilegeMode()))
            return false;
        const std::wstring exe = ModulePath();
        if (exe.empty())
            return false;
        LaunchRequest req;
        req.target = exe;
        req.parameters = L"--replace" + DataDirectoryArgs();
        req.kind = LaunchTargetKind::Executable;
        req.privilege = LaunchPrivilege::RequireMedium;
        req.show = SW_SHOWNORMAL;
        return ShellLaunch(req, kDefaultShellLaunchTimeoutMs).outcome == LaunchOutcome::Succeeded;
    };
    g_app.openSettingsQueue.Attach(g_app.host);
    g_app.lifecycle = std::make_unique<LifecycleServer>(g_app.host, std::wstring{},
                                                        LifecycleCallbacks{
                                                            .onOpenSettings = [](const std::wstring& page) { g_app.openSettingsQueue.Enqueue(page); },
                                                            .onQuit =
                                                                [] {
                                                                    if (g_app.host)
                                                                        PostMessageW(g_app.host, WM_CLOSE, 0, 0);
                                                                },
                                                            .onRestartStandard = [] { return g_app.onRestartStandard ? g_app.onRestartStandard() : false; },
                                                            .onNotifyUpdateReady =
                                                                [host = g_app.host] {
                                                                    if (host)
                                                                        PostMessageW(host, WM_UPDATE_READY, 0, 0);
                                                                },
                                                        });
    BindStartMenuCallbacks(settings);
}

void HandleAgentDragOverMessage(WPARAM w)
{
    if (g_app.desktopAgentStopping.load() || !g_app.displaysReady || !g_app.bar)
        return;
    const auto seq = static_cast<uint32_t>(w);
    POINT pt{};
    {
        std::lock_guard g(g_app.remoteDragOver.mutex);
        if (seq != g_app.remoteDragOver.seq)
            return;
        pt = g_app.remoteDragOver.pt;
    }
    bool allow = false;
    std::wstring key;
    Bar* hitBar = nullptr;
    ForBars([&](Bar& bar) {
        const RECT r = bar.DropBarRect();
        if (!hitBar && !IsRectEmpty(&r) && PtInRect(&r, pt))
            hitBar = &bar;
    });
    ForBars([&](Bar& bar) {
        if (&bar == hitBar)
            allow = bar.ApplyRemoteFileDragOver(pt, key);
        else
            bar.ApplyRemoteFileDragLeave();
    });
    std::lock_guard g(g_app.remoteDragOver.mutex);
    if (seq == g_app.remoteDragOver.seq) {
        g_app.remoteDragOver.allow = allow;
        g_app.remoteDragOver.key = std::move(key);
        g_app.remoteDragOver.done = true;
    }
}

void HandleAgentDragLeaveMessage()
{
    if (!g_app.desktopAgentStopping.load() && g_app.bar)
        ForBars([](Bar& bar) { bar.ApplyRemoteFileDragLeave(); });
}

void HandleAgentDropFilesMessage(LPARAM l)
{
    const auto payload = TakePosted<RemoteDropPayload>(l);
    if (!payload || g_app.desktopAgentStopping.load() || !g_app.bar)
        return;
    Bar* target = nullptr;
    POINT cursor{};
    if (GetCursorPos(&cursor)) {
        ForBars([&](Bar& bar) {
            const RECT r = bar.DropBarRect();
            if (!target && !IsRectEmpty(&r) && PtInRect(&r, cursor))
                target = &bar;
        });
    }
    if (!target)
        target = &ActiveBar();
    target->ApplyRemoteDropFiles(payload->key, payload->paths);
}

void ShutdownApp(HANDLE mutex, std::thread& startupThread)
{
    ClosingWatch closing;
    closing.Step(L"the desktop's helper");
    g_app.desktopAgentStopping.store(true);
    g_app.displaysReady = false;
    ClearGamePauseWatch();
    if (g_app.tray)
        g_app.tray->SetDesktopAgent(nullptr);
    if (g_app.desktopAgent) {
        g_app.desktopAgent->Shutdown();
        g_app.desktopAgent.reset();
    }
    ClearAgentPid();
    if (g_app.chrome)
        g_app.chrome->RestoreForExit();
    closing.Step(L"the docked windows");
    g_app.edgeDock.reset(); // its windows on the screen again
    closing.Step(L"the windows of Work&Flow");
    g_app.stage->RestoreAll();
    g_app.stage->SignalSnapshotStop();
    if (g_app.genie) {
        g_app.genie->SetHardwareHost(nullptr);
        g_app.genie->SignalSnapshotStop();
    }
    closing.Step(L"the keys");
    g_app.winKey.reset(), g_app.switchKey.reset(), g_app.imeWatcher.reset(), g_app.status.reset();
    g_app.touchpad.reset(); // Windows' own swipes as they were
    SetFolderTakeover(false);
    SetFolderVerb(false);
    SetFileDialogs(false);
    g_app.taskKey.reset();
    closing.Step(L"Windows Explorer", 50000); // (it may have to start again)
    if (g_app.explorer)
        g_app.explorer->RestoreForExit();
    closing.Step(L"the search");
    if (g_app.search)
        g_app.search->Leave();
    g_app.search.reset();
    closing.Step(L"the overviews");
    if (g_app.switcher)
        g_app.switcher->Stop();
    if (g_app.overview)
        g_app.overview->Stop();
    if (g_app.desktopSwipe)
        g_app.desktopSwipe->Stop();
    g_app.preview->Close();
    g_app.activeMenuBar = nullptr;
    g_app.secondaryMenuBars.clear();
    g_app.menuBar.reset();
    closing.Step(L"the bars' drawing");
    std::vector<Bar*> stopBars;
    ForBars([&](Bar& bar) {
        bar.DetachInput();
        stopBars.push_back(&bar);
    });
    for (const auto& bar : g_app.drainingBars) {
        bar->DetachInput();
        stopBars.push_back(bar.get());
    }
    const bool renderingStopped =
        StopWithinDeadline(stopBars, 3000, [](Bar* bar) { bar->SignalStopRendering(); }, [](Bar* bar, DWORD ms) { return bar->WaitStopRendering(ms); });
    if (!renderingStopped) {
        AbortStuckShutdown(mutex, L"core: exited (render thread stuck)");
        return;
    }
    closing.Step(L"the settings and the updates");
    g_app.lifecycle.reset(), g_app.server.reset(), g_app.updates.reset(), g_app.listener.reset();
    closing.Step(L"the notes and the panels");
    g_app.wechat.reset(), g_app.feishu.reset(), g_app.usb.reset();
    g_app.notes.reset(), g_app.widgets.reset(), g_app.calendar.reset(), g_app.control.reset();
    g_app.desktopIcons.reset();
    g_app.trayPanel.reset(), g_app.tray.reset(), g_app.start.reset();
    closing.Step(L"the menus");
    StopAppMenuJumpWorker();
    g_app.menu.reset(), g_app.preview.reset(), g_app.overview.reset(), g_app.switcher.reset();
    g_app.desktopSwipe.reset();
    closing.Step(L"the pictures of the windows");
    TaskModel::SetWindowSteps({}, {});
    SetWindowMoves({});
    if (g_app.tasks)
        g_app.tasks->SetMinimizeTarget({}); // Windows' own answer again while the bars go
    if (g_app.genie)
        g_app.genie->SetEnabled(false);
    const ULONGLONG snapshotDeadline = GetTickCount64() + 400;
    auto remainingSnapshotMs = [snapshotDeadline]() -> DWORD {
        const ULONGLONG now = GetTickCount64();
        return now < snapshotDeadline ? static_cast<DWORD>(snapshotDeadline - now) : 0;
    };
    if ((g_app.stage && !g_app.stage->WaitSnapshotStop(remainingSnapshotMs())) || (g_app.genie && !g_app.genie->WaitSnapshotStop(remainingSnapshotMs()))) {
        AbortStuckShutdown(mutex, L"core: exited (snapshot worker stuck)");
        return;
    }
    closing.Step(L"Work&Flow");
    g_app.genie.reset();
    g_app.stage.reset(), g_app.ime.reset(), g_app.layouts.reset();
    Surface::SetGlassHost(nullptr);
    closing.Step(L"the apps");
    g_app.extras.reset(), g_app.catalog.reset();
    g_app.tasks.reset();
    closing.Step(L"the bars");
    g_app.drainingBars.clear(), g_app.secondaryBars.clear(), g_app.bar.reset();
    g_app.cachedDisplays.clear();
    g_app.chrome.reset();
    closing.Step(L"what was being started");
    StopShellLaunch();
    ShutdownUiFont();
    if (g_app.guard) {
        CloseHandle(g_app.guard);
        g_app.guard = nullptr;
    }
    if (startupThread.joinable())
        startupThread.join();
    Log(L"core: exited");
    ShutdownLog();
    ShutdownCrashHandlers();
    ReleaseMutex(mutex);
    CloseHandle(mutex);
}

} // namespace wuyou
