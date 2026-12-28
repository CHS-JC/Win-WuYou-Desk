// Shared resident host state, timer/notification constants, bar orchestration, and lifecycle APIs.
#pragma once

#include "app_menus.h"
#include "host_messages.h"
#include "notice_actions.h"
#include "open_settings_queue.h"
#include "settings.h"
#include "shell/badge_apps.h"
#include "shell/displays.h"
#include "resource_watch.h"
#include "shell/game_pause.h"
#include "shell/ime_status.h"
#include "shell/messengers.h"
#include "shell/system_status.h"

#include <windows.h>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace wuyou {

class Bar;
class CalendarPanel;
class ControlCenter;
class DesktopAgentClient;
class DesktopGestures;
class DesktopIconAvoider;
class DesktopWidgets;
class EdgeDock;
class ExplorerRest;
class ExtrasHost;
class FeishuSource;
class GenieMinimize;
class ImeBubble;
class LayoutPanel;
class LayoutSwitch;
class ImeWatcher;
class LifecycleServer;
class MenuBar;
struct MusicFeed;
class NotificationListener;
class Notifications;
class SettingsServer;
class StageHost;
class StartMenu;
class SystemChrome;
class SystemStatusReader;
class TaskKey;
class TrayModel;
class TrayPanel;
class UpdateChecker;
class UsbVolumeMonitor;
class SwitchKey;
class TouchpadInput;
class WeChatSource;
class WinKey;
class SearchService;
class WindowPreview;
class WindowOverview;
class WindowSwitcher;

inline constexpr UINT_PTR kStatusTimer = 0x52;        // the bar's status icon
inline constexpr UINT_PTR kTrayFocusTimer = 0x53;     // after a forwarded tray click
inline constexpr UINT_PTR kReadyTimer = 0x54;         // only during an update startup handshake
inline constexpr UINT_PTR kDisplaySettleTimer = 0x56; // once more after a display change, the topology settled
inline constexpr UINT_PTR kMessengerTimer = 0x57;     // a chat app's flash: did a card with its text follow?
inline constexpr UINT_PTR kShellReadyTimer = 0x58;    // signing in: is Explorer's taskbar up yet (WaitForShell)
inline constexpr UINT_PTR kExplorerTimer = 0x59;      // Explorer about to close (ExplorerRest::Soon)
inline constexpr UINT_PTR kLayoutTimer = 0x5A;        // Win+Space: has the window taken the layout (LayoutSwitch::Settle)
inline constexpr UINT_PTR kWorkAreaTimer = 0x5B;      // another work area, and windows on their way: laid out once they are there
inline constexpr UINT kWorkAreaMs = 120;
inline constexpr ULONGLONG kWorkAreaMostMs = 1500;
inline constexpr ULONGLONG kShellSettledMs = 15000, kShellWaitMs = 60000; // Explorer's taskbar up that long: settled; at most
inline constexpr UINT kStatusMs = 3000;
// The status (battery, network, volume) is read at once on a change Windows tells of (a link up or down,
// another default speaker: the reader's own watch; the power: WM_POWERBROADCAST), and besides every
// kStatusMs for a while after it last changed, else every kStatusRestMs (the Wi-Fi's signal, the
// battery's minutes); not while no one sees the screen.
inline constexpr ULONGLONG kStatusRestMs = 15000, kStatusLivelyMs = 30000;
inline constexpr UINT kTrayId = 1;

// GUID_VIDEO_CURRENT_MONITOR_BRIGHTNESS: Windows reports every change of the
// built-in screen's brightness (keys, quick settings, our slider), and the
// current level once on registration.
inline constexpr GUID kBrightnessSetting = {0x8ffee2c6, 0x2d01, 0x46be, {0xad, 0xb9, 0x39, 0x8a, 0xdd, 0xc5, 0xb4, 0xff}};
// GUID_SESSION_DISPLAY_STATUS: this session's display off (0), on (1) or dimmed (2).
inline constexpr GUID kSessionDisplaySetting = {0x2b84c20e, 0xad23, 0x4ddf, {0x93, 0xdb, 0x05, 0xff, 0xbd, 0x7e, 0xfc, 0xa5}};
inline constexpr GUID kVolumeInterface = {0x53f5630d, 0xb6bf, 0x11d0, {0x94, 0xf2, 0x00, 0xa0, 0xc9, 0x1e, 0xfb, 0x8b}}; // GUID_DEVINTERFACE_VOLUME

struct AppState {
    AppState();
    ~AppState();
    AppState(const AppState&) = delete;
    AppState& operator=(const AppState&) = delete;

    HINSTANCE instance = nullptr;
    HWND host = nullptr;
    bool stageHotKey = false; // Ctrl+Alt+G is registered
    UINT taskbarCreated = 0;
    bool trayAdded = false;
    std::unique_ptr<Bar> bar;
    std::vector<std::unique_ptr<Bar>> secondaryBars, drainingBars;
    Bar* activeBar = nullptr; // the last taskbar the pointer interacted with
    SystemStatus lastStatus;
    ULONGLONG statusAskedAt = 0, statusChangedAt = 0; // kStatusRestMs
    DWORD trimmedInput = 0;                            // memory_trim.h: the rest the working set was last given back for
    bool capturable = false;
    bool displaysReady = false;
    // Explorer's taskbar is up: only then the tray host and the hidden taskbar take over (WaitForShell).
    bool shellReady = false;
    ULONGLONG shellWaitAt = 0;
    ULONGLONG switchedBarAt = 0; // switching displays must not suppress the first popup click
    std::unique_ptr<SystemStatusReader> status;
    std::unique_ptr<SettingsServer> server;
    std::unique_ptr<LifecycleServer> lifecycle;
    std::function<bool()> onRestartStandard;
    std::unique_ptr<TaskModel> tasks;
    std::unique_ptr<AppCatalog> catalog;
    std::unique_ptr<SearchService> search; // WuYouSearch.exe, while fastSearch
    std::unique_ptr<StartMenu> start;
    std::unique_ptr<Notifications> notes;
    std::unique_ptr<NotificationListener> listener;
    std::unique_ptr<UsbVolumeMonitor> usb;
    std::unique_ptr<UpdateChecker> updates;
    std::unique_ptr<WeChatSource> wechat;
    std::unique_ptr<FeishuSource> feishu;
    MessengerAlerts alerts;
    MessengerBadgeTracker messengerBadges;
    AppBadgeTracker appBadges;
    std::map<std::pair<Messenger, DWORD>, MessengerSourceMeta> messengerSources;
    std::unique_ptr<TrayModel> tray;
    std::unique_ptr<TrayPanel> trayPanel;
    std::unique_ptr<DesktopAgentClient> desktopAgent;
    std::atomic_bool desktopAgentStopping{false};
    struct RemoteDragOverState {
        std::mutex mutex;
        uint32_t seq = 0;
        POINT pt{};
        bool done = false;
        bool allow = false;
        std::wstring key;
    } remoteDragOver;
    std::unique_ptr<ExtrasHost> extras; // Launchpad, the now-playing entry, the folder stack
    std::unique_ptr<ControlCenter> control;
    std::unique_ptr<CalendarPanel> calendar;
    std::unique_ptr<DesktopWidgets> widgets;
    std::unique_ptr<DesktopIconAvoider> desktopIcons; // desktopIconsAvoid; made when first turned on
    std::unique_ptr<SystemChrome> chrome;
    std::unique_ptr<GlassMenu> menu;
    std::unique_ptr<MenuBar> menuBar; // the primary (or fixed) display's menu bar, owning shared weather/radio sources
    std::vector<std::unique_ptr<MenuBar>> secondaryMenuBars;
    MenuBar* activeMenuBar = nullptr; // the last menu bar that opened a popup
    std::shared_ptr<MusicFeed> menuMusicFeed;
    bool menuMusicShown = false;
    std::wstring menuMusicTip;
    std::unique_ptr<WindowPreview> preview;
    std::unique_ptr<StageHost> stage;
    std::unique_ptr<EdgeDock> edgeDock;
    std::unique_ptr<GenieMinimize> genie;
    std::unique_ptr<WinKey> winKey;
    std::unique_ptr<SwitchKey> switchKey;      // Alt+Tab, while altTabSwitcher
    std::unique_ptr<TaskKey> taskKey;          // Ctrl+Shift+Esc, while taskManager
    std::unique_ptr<ExplorerRest> explorer;    // Windows' own shell while WuYou runs (explorerMode)
    std::unique_ptr<WindowSwitcher> switcher;  // its glass
    std::unique_ptr<WindowOverview> overview;  // Win+Tab, while winTabOverview
    std::unique_ptr<TouchpadInput> touchpad;   // three and four fingers, while touchpadGestures
    std::unique_ptr<DesktopGestures> desktopSwipe; // the desktops side by side, Show Desktop, following them
    std::unique_ptr<ImeWatcher> imeWatcher; // the events that may change the input method (issue #56)
    ImeWatch imeWatch;                      // what announces (a foreground change only reseeds it)
    std::unique_ptr<ImeBubble> ime;         // the bubble that announces while the bar is hidden
    std::unique_ptr<LayoutSwitch> layoutSwitch; // Win+Space, while Explorer is closed
    std::unique_ptr<LayoutPanel> layouts;   // which layout is on, while Explorer is closed
    bool imeOn = true;                      // the "show the input language" setting, as last applied
    bool imeBubble = true;                  // imeBubble, as last applied
    HANDLE guard = nullptr;                 // the guard process (EnsureGuard)
    bool winKeyStart = false, winNumbers = false, winTab = false, winFiles = false, winLayouts = false; // what it watches
    bool widgetsOn = false;
    std::wstring desktopDisplay; // effective setting, also available during display broadcasts
    std::vector<DisplayInfo> cachedDisplays;
    Settings userSettings;
    Settings displaySettings;
    GamePauseState gamePause;
    ResourceWatch resources;
    bool barAside = false; // with Work&Flow on: the user has put the taskbar aside (shell/stage_bar.h)
    bool gamePauseUpdating = false;
    bool displayChangedWhilePaused = false;
    bool workAreaLater = false; // told of another work area while Windows waits for this thread (PatientCall)
    std::uint32_t gameWatchPid = 0;
    GameWatchPollState gameWatchPoll;
    HANDLE gameProcess = nullptr;
    HANDLE gameWait = nullptr;
    std::optional<bool> barOn; // the bar module, as last applied
    int brightness = -1;       // the built-in screen's, from GUID_VIDEO_CURRENT_MONITOR_BRIGHTNESS
    HPOWERNOTIFY brightnessNotify = nullptr;
    HPOWERNOTIFY displayNotify = nullptr; // the screen off or on (screen_state.h)
    bool sessionNotify = false;           // the session locked or unlocked (screen_state.h)
    HDEVNOTIFY usbNotify = nullptr; // volume interface events, for the USB card
    std::wstring readyEvent;
    OpenSettingsQueue openSettingsQueue;
};

extern AppState g_app;

Bar& ActiveBar();
Bar* WinKeyBar();

template<class Action> void ForBars(const Action& action)
{
    action(*g_app.bar);
    for (const auto& bar : g_app.secondaryBars)
        action(*bar);
}

template<class Action> void ForMenuBars(const Action& action)
{
    if (g_app.menuBar)
        action(*g_app.menuBar);
    for (const auto& bar : g_app.secondaryMenuBars)
        action(*bar);
}

void AddTrayIcon();
void RemoveTrayIcon();
void OpenTray();
void OpenSystem(const std::wstring& what);
void UpdateStatus();

void ToggleTray(RECT);
void ToggleControl(RECT);
void ToggleCalendar();
void ToggleStart(RECT);

void SetBarModule(bool on);
void SetWidgetsModule(bool on);
void SetStageManager(bool on);

AppMenuEnv MenuEnv();
NoticeActionEnv NoticeEnv();
void ShowMenu(POINT pt);
void ShowLaunchpadMenu(POINT pt);
void ShowStartMenu(POINT pt);
void ShowItemMenu(const std::wstring& key, POINT pt);
void ShowCatalogMenu(const CatalogApp& app, POINT pt, std::function<void(bool)> done, std::vector<AppMenuExtra> extras);
void ShowOverflow(const std::vector<std::wstring>& keys, RECT anchor);
void Reorder(const std::wstring& key, int to);

void ApplySettings(const Settings& s);
void SyncGamePause(bool manualResume = false, bool fromTimer = false, const std::vector<TaskItem>* allTasks = nullptr);
void ResumeFromGamePause();
void ApplyPerformance(bool changed); // what WuYou may cost now (performance.h); `changed`: applied whatever it was
void ToggleBarAside(); // with Work&Flow on: the taskbar goes for one window, or stays again
void ClearGamePauseWatch();
// The tray host and the system taskbar's chrome, which wait for Explorer (g_app.shellReady).
void ApplyShellSettings(const Settings& s);
bool WantTrayHost(const Settings& s); // WuYou collects the tray icons now
// Signing in, a logon task starts WuYou before Explorer: taking the tray and hiding the taskbar
// then would race Explorer starting. They wait for its TaskbarCreated (ShellIsReady), for its
// taskbar up a while, or at most a minute.
void WaitForShell();
void ShellIsReady(const wchar_t* why);
bool BarPopupOpen();
void CloseBarPopups();
void ConfigureBar(Bar& bar);
const std::vector<DisplayInfo>& CachedDisplays(bool refresh = false);
void InvalidateCachedDisplays();
RECT OverviewArea(HMONITOR monitor); // its work area less the bars on it
std::wstring_view StripTaskKeyPid(std::wstring_view key);
DWORD ParseTaskKeyPid(std::wstring_view key);
void ToggleIme();
std::vector<TaskItem> BarItems(const std::vector<TaskItem>* allTasks = nullptr);
void SyncDisplayBars(const Settings& settings, bool refresh = false, bool workAreaOnly = false);
void SyncDesktopDropBars();
void UpdateDesktopMonitor(bool notify);

void HandleAgentDragOverMessage(WPARAM w);
void HandleAgentDragLeaveMessage();
void HandleAgentDropFilesMessage(LPARAM l);

void InitializeSubsystems(HINSTANCE instance, Settings& settings);
void InitializeMenuBar(HINSTANCE instance); // app_menubar.cpp
void ConfigureMenuBar(MenuBar& bar);
void SyncMenuBars(const Settings& settings, bool refresh = false);
// The settings app asked Launchpad to choose apps (WM_WUYOU_PICK_APPS); the answer goes to the server.
void PickAppsForSettings(uint64_t id, PickPurpose purpose);
void ShutdownApp(HANDLE mutex, std::thread& startupThread);

} // namespace wuyou
