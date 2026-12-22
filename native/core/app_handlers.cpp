#include "app_handlers.h"

#include "app_launch.h"
#include "app_runtime.h"
#include "bar.h"
#include "desktop_helpers.h"
#include "extras_host.h"
#include "guard_process.h"
#include "host_messages.h"
#include "localization.h"
#include "log.h"
#include "memory_trim.h"
#include "notice_actions.h"
#include "posted.h"
#include "screen_state.h"
#include "settings_server.h"
#include "shell/displays.h"
#include "shell/feishu_source.h"
#include "shell/explorer_rest.h"
#include "shell/files_program.h"
#include "shell/games.h"
#include "shell/ime_status.h"
#include "shell/notification_listener.h"
#include "shell/shell_taskbar.h"
#include "shell/system_chrome.h"
#include "shell/tasks_program.h"
#include "shell/tray_model.h"
#include "shell/update_checker.h"
#include "shell/usb_volume.h"
#include "shell/wechat_source.h"
#include "shell/switch_key.h"
#include "shell/touchpad_input.h"
#include "shell/win_key.h"
#include "ui/control_center.h"
#include "ui/desktop_gestures.h"
#include "ui/desktop_widgets.h"
#include "ui/ime_bubble.h"
#include "ui/menu_bar.h"
#include "ui/notifications.h"
#include "ui/stage_host.h"
#include "ui/window_overview.h"
#include "ui/window_switcher.h"
#include "ui/start_menu.h"
#include "ui/tray_panel.h"
#include "win32_path.h"

#include <dbt.h>
#include <psapi.h>
#include <windowsx.h>
#include <wtsapi32.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <tuple>

namespace wuyou {

namespace {

// A settled change also shows in the bubble at the caret, but only while the
// bar on that display is hidden — its input method entry already shows the
// glyph otherwise. A fullscreen window in front (a game, a video: it covers the
// screen, not just its work area) keeps the bubble quiet.
void ShowImeBubble(HWND foreground, const ImeStatus& status, const std::optional<RECT>& caret)
{
    if (!g_app.barOn.value_or(true) || !g_app.ime || !g_app.imeBubble)
        return; // the bar is off with Windows' taskbar back: it shows its own
    // The display the caret is on (a window can span two), else the window's.
    const HMONITOR monitor = caret ? MonitorFromRect(&*caret, MONITOR_DEFAULTTONEAREST) : MonitorFromWindow(foreground, MONITOR_DEFAULTTONEAREST);
    Bar* bar = g_app.bar && g_app.bar->Monitor() == monitor ? g_app.bar.get() : nullptr;
    if (!bar)
        for (const auto& secondary : g_app.secondaryBars)
            if (secondary->Monitor() == monitor) {
                bar = secondary.get();
                break;
            }
    if (bar && bar->ShownOnScreen())
        return;
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(monitor, &info))
        return;
    if (FullScreenInFront(monitor))
        return; // nothing is typed over a fullscreen window
    g_app.ime->Show(status, caret, info.rcWork, int(info.rcMonitor.bottom));
    Log(L"ime: %s (layout %08lX) as the bubble, %s", ImeGlyph(status).c_str(), status.layout, caret ? L"at the caret" : L"no caret: at the bottom");
}

void OnImeSample(ImeWatcher::Sample& sample)
{
    if (!g_app.imeOn || !g_app.imeWatcher)
        return;
    ImeStatus status = sample.status;
    status.caps = status.upper = g_app.imeWatcher->CapsLock();
    const bool changed = g_app.imeWatch.Update(sample.foreground, status);
    const ImeStatus& shown = g_app.imeWatch.State();
    if (shown.Empty())
        return;
    const std::wstring glyph = ImeGlyph(shown);
    ForBars([&](Bar& bar) { bar.SetIme(glyph); });
    if (g_app.menuBar)
        g_app.menuBar->SetIme(glyph);
    if (changed) {
        Log(L"ime: %s (layout %08lX)", glyph.c_str(), shown.layout);
        ShowImeBubble(sample.foreground, shown, sample.caret);
    }
}

void HandleBadgesMessage()
{
    if (g_app.gamePause.paused)
        return;
    if (g_app.displaySettings.barBadges && g_app.tasks && g_app.bar) {
        const std::vector<TaskItem> items = BarItems();
        ForBars([&](Bar& bar) { bar.SetItems(items); });
    }
}

bool MessengerMainInForeground(Messenger m, DWORD pid)
{
    if (m == Messenger::None)
        return false;
    const HWND fg = GetForegroundWindow();
    const HWND root = fg ? GetAncestor(fg, GA_ROOT) : nullptr;
    if (!IsMessengerMainWindow(root, m) || MessengerOfProgram(ProgramOf(root)) != m)
        return false;
    DWORD fgPid = 0;
    GetWindowThreadProcessId(root, &fgPid);
    return pid == 0 || fgPid == pid || !HasOtherMessengerMainPid(m, fgPid, g_app.tray.get(), g_app.tasks.get(), g_app.wechat.get());
}

void PostMessengerCard(Messenger m, DWORD pid)
{
    if (!g_app.notes || !g_app.barOn.value_or(true) || !MessengerOn(m))
        return;
    if (MessengerMainInForeground(m, pid))
        return;
    if (m == Messenger::WeChat && g_app.wechat && g_app.wechat->ReadingPid(pid))
        return;
    Log(L"notify: %s flashed (pid %lu) with no card: a plain one", InfoOf(m).key, pid);
    const auto it = g_app.messengerSources.find({m, pid});
    const MessengerSourceMeta meta = it != g_app.messengerSources.end() ? it->second : MessengerSourceMeta{};
    g_app.notes->Post(BuildMessengerCardNotice(m, pid, meta));
    if (g_app.displaySettings.barBadges && !MessengerMainInForeground(m, pid)) {
        g_app.messengerBadges.OnMessage(m, pid);
        HandleBadgesMessage();
    }
}

void HandleTrayCallback(WPARAM w, LPARAM l)
{
    switch (LOWORD(l)) {
    case WM_CONTEXTMENU:
    case WM_RBUTTONUP: {
        POINT at{GET_X_LPARAM(w), GET_Y_LPARAM(w)}, cursor;
        if (GetCursorPos(&cursor) && (std::abs(at.x - cursor.x) > 48 || std::abs(at.y - cursor.y) > 48))
            at = cursor;
        ShowMenu(at);
        return;
    }
    case NIN_SELECT:
    case NIN_KEYSELECT:
    case WM_LBUTTONDBLCLK: OpenSettings(); return;
    default: break;
    }
}

void HandleWinKeyMessage(WPARAM w)
{
    if (w == kWinTabParam) {
        // Win+Tab: WuYou's overview; Windows' Task View over a full-screen game (which a picture of would not
        // show, and which an overview would take out of full screen).
        if (!g_app.overview)
            return;
        if (!g_app.overview->Open() && KeepsSystemSwitcher(GetForegroundWindow())) {
            Log(L"winkey: Win+Tab over a full-screen app: Windows' Task View");
            OpenSystemTaskView();
            return;
        }
        g_app.overview->Toggle();
        return;
    }
    if (w == kWinFilesParam) {
        const ForegroundAttach attach(GetForegroundWindow());
        if (!OpenInFilesProgram())
            Log(L"winkey: Win+E with no file manager to open");
        return;
    }
    Bar* bar = WinKeyBar();
    if (!bar)
        return;
    if (w) {
        HWND fg = GetForegroundWindow();
        ForegroundAttach attach(fg);
        AllowSetForegroundWindow(ASFW_ANY);
        bar->ActivateIndex(int(w) - 1);
    } else if (g_app.start->Visible()) {
        g_app.start->Close(false);
    } else if (const RECT r = bar->BarRect(); GameInFront(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST)) && bar->RevealOverGame()) {
        Log(L"winkey: the bar over a game");
    } else {
        HWND fg = GetForegroundWindow();
        if (IsSystemStartMenuWindow(fg)) {
            Log(L"winkey: system start menu is foreground; not opening WuYou start");
            return;
        }
        g_app.activeBar = bar;
        {
            ForegroundAttach attach(fg);
            if (g_app.displaySettings.startWithBar)
                bar->Reveal();
            g_app.start->Open(bar->BarRect(), bar->EntryRect(L"#start"), fg);
        }
        g_app.notes->PanelsChanged();
        if (GetForegroundWindow() != g_app.start->Hwnd())
            Log(L"winkey: the start menu did not get the focus");
    }
}

// Three and four fingers on the touchpad (touchpadGestures), moved as macOS moves them, each to what Windows does
// with them:
//  - up: the windows spread (Win+Tab's overview; Windows' Task View, the overview turned off); after Show Desktop,
//    the windows come back;
//  - down: an open overview closes; else Show Desktop, the windows going off the screen;
//  - four sideways: the virtual desktops, side by side;
//  - three sideways: Alt+Tab's switcher, one window further on each step of the fingers; lifted, to that one.
// Each follows the fingers and, lifted, goes on or back (PadCommits). Over a full-screen game or an app run as
// administrator (KeepsSystemSwitcher), no layer: Windows' own, once lifted past half.
enum class PadTarget { None, Overview, ShowDesktop, Desktops, Switcher, Plain };

struct PadSwipe {
    PadTarget target = PadTarget::None;
    int fingers = 0;
    PadAxis axis = PadAxis::None;
    bool up = false;     // up and down: the way it began
    bool closing = false; // the overview: an open one, closed
    int steps = 0;       // the switcher: windows on from the first chosen
} g_pad;

const wchar_t* PadTargetName(PadTarget t)
{
    switch (t) {
    case PadTarget::Overview: return L"the overview";
    case PadTarget::ShowDesktop: return L"show desktop";
    case PadTarget::Desktops: return L"the desktops";
    case PadTarget::Switcher: return L"the switcher";
    case PadTarget::Plain: return L"Windows' own, on lifting";
    default: return L"nothing";
    }
}

// How far up and down went (1: all the way, the way it began) and how fast.
float PadVertical(const PadGesture& g, float& velocity)
{
    const float travel = PadTravel::Vertical(g), sign = g_pad.up ? -1.f : 1.f;
    velocity = sign * g.vy / travel;
    return sign * g.dy / travel;
}

void PadBegin(const PadGesture& g)
{
    g_pad = PadSwipe{};
    g_pad.fingers = g.fingers;
    g_pad.axis = g.axis;
    g_pad.up = g.dy < 0;
    const HWND fg = GetForegroundWindow();
    const bool layers = !(fg && KeepsSystemSwitcher(fg)) || (g_app.overview && g_app.overview->Open());
    if (!layers) {
        g_pad.target = PadTarget::Plain;
    } else if (g.axis == PadAxis::Vertical) {
        if (g_pad.up) {
            if (DesktopGestures::DesktopShown() && g_app.desktopSwipe && g_app.desktopSwipe->BeginShowDesktop(false))
                g_pad.target = PadTarget::ShowDesktop;
            else if (g_app.overview && g_app.overview->Open())
                g_pad.target = PadTarget::None; // spread already
            else if (g_app.winTab && g_app.overview && g_app.overview->Grab())
                g_pad.target = PadTarget::Overview;
            else
                g_pad.target = PadTarget::Plain; // Windows' Task View
        } else if (g_app.overview && g_app.overview->Open()) {
            g_pad.closing = true;
            g_pad.target = g_app.overview->Grab() ? PadTarget::Overview : PadTarget::None;
        } else if (g_app.desktopSwipe && g_app.desktopSwipe->BeginShowDesktop(true)) {
            g_pad.target = PadTarget::ShowDesktop;
        }
    } else if (g.fingers >= 4) {
        g_pad.target = g_app.desktopSwipe && g_app.desktopSwipe->BeginDesktops() ? PadTarget::Desktops : PadTarget::Plain;
    } else if (g_app.switchKey && g_app.switcher) {
        g_app.switcher->GestureBegin(g.dx < 0);
        g_pad.target = PadTarget::Switcher;
    } else {
        g_pad.target = PadTarget::Plain; // Windows' Alt+Tab
    }
    Log(L"touchpad: %d fingers %s: %s", g.fingers, g.axis == PadAxis::Horizontal ? (g.dx < 0 ? L"left" : L"right") : (g_pad.up ? L"up" : L"down"),
        PadTargetName(g_pad.target));
}

void PadMove(const PadGesture& g)
{
    float velocity = 0;
    switch (g_pad.target) {
    case PadTarget::Overview:
        if (g_app.overview) {
            const float p = PadVertical(g, velocity);
            // Spread: opening, as far as the fingers went; closing, less by that.
            g_app.overview->Drag(g_pad.closing ? 1 - p : p, g_pad.closing ? -velocity : velocity);
        }
        break;
    case PadTarget::ShowDesktop:
        if (g_app.desktopSwipe) {
            const float p = PadVertical(g, velocity);
            g_app.desktopSwipe->Move(p, velocity);
        }
        break;
    case PadTarget::Desktops:
        if (g_app.desktopSwipe) {
            const float travel = PadTravel::Horizontal(g);
            g_app.desktopSwipe->Move(-g.dx / travel, -g.vx / travel); // the screen goes the fingers' way
        }
        break;
    case PadTarget::Switcher:
        if (g_app.switcher) {
            // One window further on each step of the fingers past the first, back as they come back.
            const float step = PadTravel::Step(g), along = g.dx < 0 ? -g.dx : g.dx;
            const int sign = g.dx < 0 ? -1 : 1, want = int(along / step) * sign;
            while (g_pad.steps != want) {
                const int by = want > g_pad.steps ? 1 : -1;
                g_app.switcher->GestureStep(by);
                g_pad.steps += by;
            }
        }
        break;
    default: break;
    }
}

void PadEnd(const PadGesture& g)
{
    float velocity = 0;
    bool commit = false;
    switch (g_pad.target) {
    case PadTarget::Overview:
        if (g_app.overview) {
            const float p = PadVertical(g, velocity);
            commit = PadCommits(p, velocity);
            // Closing: on to closed, or open again.
            g_app.overview->Release(g_pad.closing ? !commit : commit, g_pad.closing ? -velocity : velocity);
        }
        break;
    case PadTarget::ShowDesktop:
        if (g_app.desktopSwipe) {
            const float p = PadVertical(g, velocity);
            commit = PadCommits(p, velocity);
            g_app.desktopSwipe->Release(commit, velocity);
        }
        break;
    case PadTarget::Desktops:
        if (g_app.desktopSwipe) {
            const float travel = PadTravel::Horizontal(g), p = -g.dx / travel;
            velocity = -g.vx / travel;
            const float way = p != 0 ? (p < 0 ? -1.f : 1.f) : (velocity < 0 ? -1.f : 1.f);
            commit = PadCommits(p * way, velocity * way);
            g_app.desktopSwipe->Release(commit, velocity);
        }
        break;
    case PadTarget::Switcher:
        commit = true;
        if (g_app.switcher)
            g_app.switcher->GestureEnd(true);
        break;
    case PadTarget::Plain:
        if (g_pad.axis == PadAxis::Vertical) {
            const float p = PadVertical(g, velocity);
            commit = PadCommits(p, velocity);
            if (commit && g_pad.up)
                OpenSystemTaskView();
            else if (commit)
                SendShortcut({VK_LWIN, WORD('D')});
        } else {
            const float travel = g_pad.fingers >= 4 ? PadTravel::Horizontal(g) : PadTravel::Step(g);
            const float p = (g.dx < 0 ? -g.dx : g.dx) / travel, v = (g.dx < 0 ? -g.vx : g.vx) / travel;
            commit = PadCommits(p, v);
            if (commit && g_pad.fingers >= 4)
                SendShortcut({VK_LCONTROL, VK_LWIN, WORD(g.dx < 0 ? VK_RIGHT : VK_LEFT)});
            else if (commit)
                SendShortcut({VK_LMENU, VK_TAB});
        }
        break;
    default: break;
    }
    Log(L"touchpad: lifted (%.0f, %.0f mm, %.0f, %.0f mm/s): %s, %s", double(g.dx), double(g.dy), double(g.vx), double(g.vy), PadTargetName(g_pad.target),
        commit ? L"on" : L"back");
    g_pad = PadSwipe{};
}

void HandleTouchpadMessage()
{
    if (!g_app.touchpad)
        return;
    for (const PadGesture& g : g_app.touchpad->Take()) {
        switch (g.kind) {
        case PadGesture::Kind::Begin:
            if (g_pad.target != PadTarget::None)
                CancelTouchpadGesture();
            PadBegin(g);
            PadMove(g);
            break;
        case PadGesture::Kind::Move: PadMove(g); break;
        case PadGesture::Kind::End:
            PadMove(g);
            PadEnd(g);
            break;
        default: break;
        }
    }
}

NoticeSourceSettings CurrentNoticeSourceSettings()
{
    const Settings& s = g_app.displaySettings;
    return {g_app.barOn.value_or(true), s.notifyListener, s.notifyWeChat, s.notifyQQ, s.notifyFeishu, s.notifyWeCom, s.notifyDingTalk};
}

void HandleNoticeMessage(LPARAM l)
{
    if (auto n = TakePosted<Notice>(l)) {
        if (!n->unread) {
            if (g_app.notes)
                g_app.notes->Post(*n);
            return;
        }
        const Messenger messenger = MessengerOfNotice(n->source, n->app, n->appId);
        const bool sourceActive = n->source == L"wechat"  ? bool(g_app.wechat) :
                                  n->source == L"feishu"  ? bool(g_app.feishu) :
                                  n->source == L"windows" ? bool(g_app.listener) :
                                                            true;
        if (g_app.notes && sourceActive && NoticeSourceEnabled(n->source, messenger, CurrentNoticeSourceSettings())) {
            if (n->source == L"wechat" && n->unread && (n->title != Tr(L"New message") || !n->body.empty()))
                g_app.notes->Post(Notice{.source = L"wechat", .title = Tr(L"New message"), .unread = false, .pid = n->pid});
            g_app.notes->Post(*n);
            if (n->unread) {
                g_app.alerts.Noticed(messenger, GetTickCount64(), n->pid);
                const bool wechatTracked = messenger == Messenger::WeChat && g_app.wechat && g_app.wechat->ReadingPid(n->pid);
                if (g_app.displaySettings.barBadges && messenger != Messenger::None && !wechatTracked && !MessengerMainInForeground(messenger, n->pid)) {
                    g_app.messengerBadges.OnMessage(messenger, n->pid);
                    HandleBadgesMessage();
                }
            }
        }
    }
}

void HandleUpdateReadyMessage()
{
    if (g_app.gamePause.paused)
        return;
    if (g_app.updates && g_app.notes)
        g_app.updates->NotifyPrepared([](std::optional<Notice> card, bool silent) {
            return card ? g_app.notes->Post(std::move(*card), silent) : (g_app.notes->ClearPreparedUpdate(), true);
        });
}

// The status as far as a change of it keeps it read often for a while (kStatusLivelyMs): not the battery's
// minutes nor the Wi-Fi's signal, which move all the time.
SystemStatus Settled(SystemStatus s)
{
    s.batteryMinutes = -1;
    s.signal = 0;
    for (NetworkLink& link : s.links)
        link.signal = -1;
    return s;
}

void HandleStatusMessage(LPARAM l)
{
    auto status = TakePosted<SystemStatus>(l);
    if (!status)
        return;
    status->brightness = g_app.brightness;
    if (!(Settled(*status) == Settled(g_app.lastStatus)))
        g_app.statusChangedAt = GetTickCount64();
    g_app.lastStatus = *status;
    if (g_app.gamePause.paused)
        return;
    ForBars([&](Bar& bar) { bar.SetStatus(*status); });
    g_app.control->SetStatus(*status), g_app.start->SetStatus(*status), g_app.widgets->SetStatus(*status);
    if (g_app.menuBar)
        g_app.menuBar->SetStatus(*status);
}

LRESULT HandleAddWidgetMessage(WPARAM w, LPARAM l)
{
    const bool valid = w <= WPARAM(WidgetKind::Network) && l >= 0 && l <= LPARAM(WidgetSize::Large);
    return valid && g_app.widgetsOn && g_app.widgets->Add(WidgetKind(w), WidgetSize(l)) ? 1 : 0;
}

void HandleCatalogMessage(bool listChanged)
{
    if (listChanged && g_app.tasks)
        g_app.tasks->OnCatalogLoaded();
    if (g_app.start)
        g_app.start->Refresh(listChanged);
    if (g_app.extras)
        g_app.extras->OnCatalogChanged(listChanged);
}

void HandleTrayIconsMessage(HWND h, WPARAM w)
{
    if (w == 6) {
        if (g_app.trayPanel)
            g_app.trayPanel->YieldTopmostForPointerFallback();
        return;
    }
    if (w == 4 || w == 1) {
        SetTimer(h, kTrayFocusTimer, 600, nullptr);
        return;
    }
    if (w == 5) {
        if (g_app.trayPanel)
            g_app.trayPanel->Close();
        return;
    }
    if (w == 2 || w == 3) {
        KillTimer(h, kTrayFocusTimer);
        if (g_app.trayPanel)
            g_app.trayPanel->Close();
        static ULONGLONG lastTrayNotice = 0;
        const auto now = GetTickCount64();
        if (g_app.notes && (!lastTrayNotice || now - lastTrayNotice >= 30000)) {
            lastTrayNotice = now;
            Notice notice;
            notice.source = L"wuyou";
            notice.app = L"WuYou";
            notice.title = Tr(w == 2 ? L"Use the Windows notification area" : L"Windows notification area is unavailable");
            notice.body = Tr(w == 2 ? L"Select the icon in the Windows hidden icons panel." :
                                      L"Temporarily turn off Hide system taskbar, open the hidden icons panel, and try again.");
            g_app.notes->Post(std::move(notice));
        }
        return;
    }
    if (g_app.trayPanel)
        g_app.trayPanel->Refresh();
    if (g_app.menuBar)
        g_app.menuBar->TrayChanged();
    struct FlashingKey {
        std::wstring hostKey;
        DWORD pid = 0;
        std::wstring exe;
        std::wstring tip;
        bool operator==(const FlashingKey&) const = default;
    };
    static std::vector<FlashingKey> lastFlashing;
    std::vector<FlashingKey> flashing;
    if (g_app.tray) {
        for (const FlashingTrayIcon& icon : g_app.tray->FlashingIcons())
            flashing.push_back({icon.hostKey, icon.pid, icon.exe, icon.tip});
    }
    std::ranges::sort(flashing,
                      [](const auto& a, const auto& b) { return std::tie(a.hostKey, a.pid, a.exe, a.tip) < std::tie(b.hostKey, b.pid, b.exe, b.tip); });
    if (flashing != lastFlashing && g_app.tasks) {
        for (const auto& icon : flashing)
            if (std::ranges::none_of(lastFlashing, [&](const auto& p) { return p == icon; }))
                MessengerFlashed(icon.exe, icon.pid, icon.hostKey);
        lastFlashing = std::move(flashing);
        if (!g_app.gamePause.paused) {
            const auto items = BarItems();
            ForBars([&](Bar& bar) { bar.SetItems(items); });
        }
    }
}

void TrySignalReadyEvent(HWND h)
{
    if (g_app.readyEvent.empty()) {
        KillTimer(h, kReadyTimer);
        return;
    }
    if (!g_app.server || !g_app.server->Ready())
        return;
    HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, g_app.readyEvent.c_str());
    if (event) {
        SetEvent(event);
        CloseHandle(event);
        Log(L"core: ready event signalled");
    } else {
        Log(L"core: OpenEventW failed for ready event (%lu)", GetLastError());
    }
    g_app.readyEvent.clear();
    KillTimer(h, kReadyTimer);
}

bool HandleDeviceBroadcast(WPARAM w, LPARAM l)
{
    if (!g_app.usb || (w != DBT_DEVICEARRIVAL && w != DBT_DEVICEREMOVEPENDING && w != DBT_DEVICEQUERYREMOVEFAILED && w != DBT_DEVICEREMOVECOMPLETE))
        return false;
    UsbVolumes::Event event;
    event.kind = UINT(w);
    if (const auto* header = reinterpret_cast<const DEV_BROADCAST_HDR*>(l); header && header->dbch_devicetype == DBT_DEVTYP_VOLUME) {
        event.unitmask = reinterpret_cast<const DEV_BROADCAST_VOLUME*>(l)->dbcv_unitmask;
    } else if (!header || header->dbch_devicetype != DBT_DEVTYP_DEVICEINTERFACE ||
               reinterpret_cast<const DEV_BROADCAST_DEVICEINTERFACE_W*>(l)->dbcc_classguid != kVolumeInterface) {
        return false;
    }
    g_app.usb->Changed(event);
    return true;
}

void HandleUsbMessage()
{
    if (!g_app.usb)
        return;
    const std::vector<RemovedVolume> removed = g_app.usb->TakeRemoved();
    if (removed.empty() || !g_app.notes || !g_app.barOn.value_or(true))
        return;
    std::vector<std::wstring> names;
    bool ejected = true;
    for (const auto& volume : removed) {
        names.push_back(VolumeName(volume.label, volume.letter));
        if (!volume.ejected)
            ejected = false;
    }
    Notice notice;
    notice.source = L"usb";
    notice.app = L"WuYou";
    const std::wstring list = JoinNames(names);
    if (ejected) {
        notice.title = Tr(L"Safe to remove hardware");
        notice.body = TrFormat(L"\"%s\" can now be safely unplugged.", list.c_str());
    } else {
        notice.title = Tr(L"USB device removed");
        notice.body = TrFormat(L"\"%s\" has been removed from the computer.", list.c_str());
    }
    g_app.notes->Post(std::move(notice));
}

// Explorer's memory, or its closing (explorerMode). It closes with its taskbar as Windows had it: what WuYou hid is
// put back first, and hidden again should Explorer return.
void UpdateExplorer(bool rested)
{
    if (!g_app.explorer || !g_app.shellReady || g_app.gamePause.paused)
        return;
    g_app.explorer->Tick(rested);
    if (!g_app.explorer->ShouldClose())
        return;
    Log(L"explorer: asked to close (explorerMode off)");
    g_app.explorer->Close([] { ApplyShellSettings(g_app.displaySettings); });
}

bool HandleHostTimer(HWND h, WPARAM w)
{
    if (w == kReadyTimer)
        return TrySignalReadyEvent(h), true;
    if (w == kStatusTimer) {
        std::erase_if(g_app.drainingBars, [](const auto& bar) { return bar->WaitStopRendering(0); });
        if (!g_app.trayAdded)
            AddTrayIcon();
        if (g_app.guard && WaitForSingleObject(g_app.guard, 0) == WAIT_OBJECT_0) {
            Log(L"guard: it went away; started again");
            EnsureGuard(g_app.guard);
        }
        const ULONGLONG now = GetTickCount64();
        const ULONGLONG every = now - g_app.statusChangedAt < kStatusLivelyMs ? kStatusMs : kStatusRestMs;
        if (!g_app.gamePause.paused && !ScreenAsleep() && now - g_app.statusAskedAt + 500 >= every)
            UpdateStatus();
        const bool rested = RestedForTrim(g_app.trimmedInput);
        UpdateExplorer(rested);
        if (rested) {
            PROCESS_MEMORY_COUNTERS before{sizeof(before)}, after{sizeof(after)};
            GetProcessMemoryInfo(GetCurrentProcess(), &before, sizeof(before));
            TrimWorkingSet();
            GetProcessMemoryInfo(GetCurrentProcess(), &after, sizeof(after));
            Log(L"memory: input rested %us: working set %zu -> %zu MB", unsigned(kTrimIdleMs / 1000), size_t(before.WorkingSetSize >> 20),
                size_t(after.WorkingSetSize >> 20));
        }
        if (ShouldRetryTrayStopNow(g_app.trayStopHandoff, GetTickCount64()))
            ApplyShellSettings(g_app.displaySettings);
        if (g_app.chrome)
            g_app.chrome->Enforce();
        SyncGamePause(false, true);
        return true;
    }
    if (w == kMessengerTimer) {
        KillTimer(h, kMessengerTimer);
        bool waiting = false;
        for (const auto& due : g_app.alerts.DueInstances(GetTickCount64(), &waiting))
            PostMessengerCard(due.messenger, due.pid);
        if (waiting)
            SetTimer(h, kMessengerTimer, 500, nullptr);
        return true;
    }
    if (w == kShellReadyTimer) {
        if (ShellTaskbarAgeMs() >= kShellSettledMs)
            ShellIsReady(L"its taskbar has been up a while");
        else if (GetTickCount64() - g_app.shellWaitAt >= kShellWaitMs)
            ShellIsReady(L"no answer within a minute");
        return true;
    }
    if (w == kDisplaySettleTimer) {
        KillTimer(h, kDisplaySettleTimer);
        if (g_app.displaysReady) {
            if (g_app.gamePause.paused) {
                g_app.displayChangedWhilePaused = true;
                return true;
            }
            Log(L"core: displays settled: renderers set up again");
            SyncDisplayBars(g_app.displaySettings, true);
            UpdateDesktopMonitor(true);
        }
        return true;
    }
    if (w == kTrayFocusTimer) {
        if (g_app.trayPanel && g_app.trayPanel->MenuSessionActive())
            return SetTimer(h, kTrayFocusTimer, 150, nullptr), true;
        return KillTimer(h, kTrayFocusTimer), RestoreHiddenOverflowFocus(g_app.trayPanel ? g_app.trayPanel->Previous() : nullptr), true;
    }
    return false;
}

// The screen went off or came back, the session locked or unlocked: the render threads and the watches
// rest or go on (screen_state.h). Back, the status may be old: read again.
void NoteScreen(std::atomic<bool>& flag, bool asleep, const wchar_t* what)
{
    if (flag.load(std::memory_order_relaxed) == asleep)
        return;
    NoteScreenSleep(flag, asleep);
    Log(L"core: %s; WuYou %s", what, ScreenAsleep() ? L"rests" : L"goes on");
    if (!asleep) {
        ForBars([](Bar& bar) { bar.WakeRender(); });
        UpdateStatus();
    }
}

void HandlePowerBroadcast(WPARAM w, LPARAM l)
{
    const auto* s = w == PBT_POWERSETTINGCHANGE ? reinterpret_cast<const POWERBROADCAST_SETTING*>(l) : nullptr;
    if ((w == PBT_APMRESUMEAUTOMATIC || w == PBT_APMRESUMESUSPEND) && g_app.updates) {
        g_app.updates->OnPowerResume();
    } else if (w == PBT_APMPOWERSTATUSCHANGE) {
        UpdateStatus(); // plugged in or out, the battery's level: shown at once, not at the next look
    } else if (s && s->PowerSetting == kBrightnessSetting && s->DataLength == sizeof(DWORD)) {
        g_app.brightness = int(std::min<DWORD>(*reinterpret_cast<const DWORD*>(s->Data), 100));
        g_app.lastStatus.brightness = g_app.brightness;
        g_app.control->BrightnessChanged(g_app.brightness);
        UpdateStatus();
    } else if (s && s->PowerSetting == kSessionDisplaySetting && s->DataLength == sizeof(DWORD)) {
        const bool off = *reinterpret_cast<const DWORD*>(s->Data) == 0;
        NoteScreen(g_displayOff, off, off ? L"the screen is off" : L"the screen is on");
    }
}

void HandleDisplayOrDpiMessage(HWND h)
{
    if (!g_app.displaysReady)
        return;
    if (g_app.gamePause.paused) {
        g_app.displayChangedWhilePaused = true;
        return;
    }
    if (g_app.chrome)
        g_app.chrome->Enforce();
    SyncDisplayBars(g_app.displaySettings, true);
    if (g_app.menuBar)
        g_app.menuBar->RefreshDisplays();
    SetTimer(h, kDisplaySettleTimer, 2000, nullptr);
    UpdateDesktopMonitor(true);
}

void HandleSettingChangeMessage(WPARAM w)
{
    if (w == SPI_SETWORKAREA && g_app.displaysReady) {
        if (g_app.gamePause.paused) {
            g_app.displayChangedWhilePaused = true;
            return;
        }
        SyncDisplayBars(g_app.displaySettings, true, true);
        UpdateDesktopMonitor(false);
    }
}

void HandleCloseMessage(HWND h)
{
    if (g_app.chrome)
        g_app.chrome->RestoreForExit();
    DestroyWindow(h);
}

void HandleEndSessionMessage(WPARAM w)
{
    if (w) {
        Log(L"core: session ending");
        if (g_app.chrome)
            g_app.chrome->RestoreForExit();
    }
}

void HandleDestroyMessage()
{
    if (g_app.brightnessNotify)
        UnregisterPowerSettingNotification(g_app.brightnessNotify);
    if (g_app.displayNotify)
        UnregisterPowerSettingNotification(g_app.displayNotify);
    if (g_app.sessionNotify)
        WTSUnRegisterSessionNotification(g_app.host);
    if (g_app.usbNotify)
        UnregisterDeviceNotification(g_app.usbNotify);
    RemoveTrayIcon(), PostQuitMessage(0);
}

} // namespace

// The chat apps' own switches (Settings ▸ Notifications ▸ Sources); other apps' Windows
// notifications follow notifyListener.
bool MessengerOn(Messenger m) { return MessengerEnabled(m, CurrentNoticeSourceSettings()); }

void MessengerFlashed(const std::wstring& program, DWORD pid, const std::wstring& hostKey)
{
    const Messenger m = MessengerOfProgram(program);
    if (m == Messenger::None || !g_app.barOn.value_or(true) || !MessengerOn(m))
        return;
    auto& meta = g_app.messengerSources[{m, pid}];
    meta.program = FoldCase(program);
    if (!hostKey.empty())
        meta.hostKey = hostKey;
    if (m == Messenger::WeChat && g_app.wechat)
        g_app.wechat->Wake(pid);
    if (g_app.alerts.Flash(m, GetTickCount64(), pid))
        SetTimer(g_app.host, kMessengerTimer, UINT(MessengerAlerts::kWaitMs + 100), nullptr);
}

void WaitForShell()
{
    if (ShellTaskbarAgeMs() >= kShellSettledMs) {
        g_app.shellReady = true;
        return;
    }
    g_app.shellWaitAt = GetTickCount64();
    Log(L"core: Explorer is still starting; the tray host and the taskbar's hiding wait for it");
    SetTimer(g_app.host, kShellReadyTimer, 500, nullptr);
}

void ShellIsReady(const wchar_t* why)
{
    if (g_app.shellReady)
        return;
    g_app.shellReady = true;
    KillTimer(g_app.host, kShellReadyTimer);
    Log(L"core: Explorer ready (%s) after %llu ms; tray host and taskbar take over", why, GetTickCount64() - g_app.shellWaitAt);
    ApplyShellSettings(g_app.displaySettings);
}

void HandleTaskbarCreated()
{
    ShellIsReady(L"its taskbar is up");
    if (g_app.tasks)
        g_app.tasks->RenewShellHook(); // our answer to where a window minimizes to comes after the new taskbar's
    g_app.trayAdded = false;
    AddTrayIcon();
    if (g_app.tray)
        g_app.tray->Refresh();
    if (g_app.explorer && g_app.explorer->CameBack()) {
        Log(L"explorer: it runs again");
        ApplyShellSettings(g_app.displaySettings);
    }
    if (g_app.chrome)
        g_app.chrome->OnShellRestart();
    if (g_app.widgets)
        g_app.widgets->OnShellRestart();
    if (g_app.menuBar)
        g_app.menuBar->OnTaskbarCreated();
    if (g_app.stage)
        g_app.stage->OnTaskbarCreated();
}

bool HandleUiAndStatusMessage(HWND h, UINT m, WPARAM w, LPARAM l, LRESULT& result)
{
    result = 0;
    switch (m) {
    case WM_UPDATE_READY: HandleUpdateReadyMessage(); return true;
    case WM_TRAY: HandleTrayCallback(w, l); return true;
    case WM_OPEN_SETTINGS: OpenSettings(); return true;
    case WM_IME_STATE:
        if (auto sample = TakePosted<ImeWatcher::Sample>(l))
            OnImeSample(*sample);
        return true;
    case WM_WIN_KEY: HandleWinKeyMessage(w); return true;
    case WM_HOTKEY:
        if (w == kStageHotKey && g_app.stage)
            g_app.stage->ToggleGroup();
        return true;
    case WM_NOTICE: HandleNoticeMessage(l); return true;
    case WM_BADGES: HandleBadgesMessage(); return true;
    case WM_CATALOG: HandleCatalogMessage(w == 0); return true;
    case WM_VOLUME:
        if (!g_app.gamePause.paused)
            UpdateStatus();
        return true;
    case WM_STATUS: HandleStatusMessage(l); return true;
    case WM_TRAY_ICONS: HandleTrayIconsMessage(h, w); return true;
    case WM_WUYOU_ADD_WIDGET: result = HandleAddWidgetMessage(w, l); return true;
    case WM_WUYOU_PICK_APPS: PickAppsForSettings(uint64_t(w), PickPurpose(l)); return true;
    case WM_WUYOU_SETTINGS: ApplySettings(g_app.server->Current()); return true;
    case WM_WUYOU_SERVER_READY: TrySignalReadyEvent(h); return true;
    case WM_WUYOU_AGENT_DRAG_OVER: HandleAgentDragOverMessage(w); return true;
    case WM_WUYOU_AGENT_DRAG_LEAVE: HandleAgentDragLeaveMessage(w); return true;
    case WM_WUYOU_AGENT_DROP_FILES: HandleAgentDropFilesMessage(l); return true;
    case WM_LISTENER_ACCESS: ApplyShellSettings(g_app.displaySettings); return true;
    case WM_GAME_WATCH: SyncGamePause(); return true;
    case WM_SWITCH_KEY:
        if (g_app.switcher && g_app.switchKey)
            g_app.switcher->Command(SwitchCommand(w));
        return true;
    case WM_TOUCHPAD: HandleTouchpadMessage(); return true;
    case WM_TASK_KEY: OpenTaskManager(); return true;
    case WM_EXPLORER_CLOSED:
        g_app.explorer->Closed(w != 0);
        ApplyShellSettings(g_app.displaySettings);
        return true;
    default: return false;
    }
}

bool HandleSystemAndLifecycleMessage(HWND h, UINT m, WPARAM w, LPARAM l, LRESULT& result)
{
    result = 0;
    switch (m) {
    case WM_POWERBROADCAST:
        HandlePowerBroadcast(w, l);
        result = TRUE;
        return true;
    case WM_WTSSESSION_CHANGE:
        if (w == WTS_SESSION_LOCK || w == WTS_SESSION_UNLOCK)
            NoteScreen(g_sessionLocked, w == WTS_SESSION_LOCK, w == WTS_SESSION_LOCK ? L"the session is locked" : L"the session is unlocked");
        return true;
    case WM_DEVICECHANGE:
        if (HandleDeviceBroadcast(w, l)) {
            result = TRUE;
            return true;
        }
        return false;
    case WM_USB: HandleUsbMessage(); return true;
    case WM_TIMER: return HandleHostTimer(h, w);
    case WM_DISPLAYCHANGE:
    case WM_DPICHANGED: HandleDisplayOrDpiMessage(h); return true;
    case WM_SETTINGCHANGE: HandleSettingChangeMessage(w); return true;
    case WM_CLOSE: HandleCloseMessage(h); return true;
    case WM_ENDSESSION: HandleEndSessionMessage(w); return true;
    case WM_DESTROY: HandleDestroyMessage(); return true;
    default: return false;
    }
}

void CancelTouchpadGesture()
{
    switch (g_pad.target) {
    case PadTarget::Overview:
        if (g_app.overview)
            g_app.overview->Release(g_pad.closing, 0); // as it was: open, or not
        break;
    case PadTarget::ShowDesktop:
    case PadTarget::Desktops:
        if (g_app.desktopSwipe)
            g_app.desktopSwipe->Release(false, 0);
        break;
    case PadTarget::Switcher:
        if (g_app.switcher)
            g_app.switcher->GestureEnd(false);
        break;
    default: break;
    }
    if (g_pad.target != PadTarget::None)
        Log(L"touchpad: the swipe under way went back (%s)", PadTargetName(g_pad.target));
    g_pad = PadSwipe{};
}

} // namespace wuyou
