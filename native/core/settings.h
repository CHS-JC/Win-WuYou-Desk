// User-adjustable appearance and layout. One flat JSON object, shared with
// WuYou.Settings (settings/WuYou.Settings/BarSettings.cs) and the pipe
// protocol (docs/SETTINGS-PROTOCOL.md). Lengths are in DIP.
#pragma once

#include "control_rows.h"
#include "pinned_app.h"
#include "stage_excluded.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace wuyou {

// The menu bar's entries (menuBarItems): WuYou at its left, then those on its right, from the left, in
// the bar's order where the bar has them (the tray, the input method, the status, now playing, the clock).
inline constexpr const wchar_t* kMenuBarItems[] = {L"wuyou",   L"settings", L"files",     L"tray",    L"ime",        L"weather", L"bluetooth",
                                                   L"battery", L"network",  L"spotlight", L"control", L"nowplaying", L"clock"};
// Always on it: the system's own state (no switch for them).
inline constexpr const wchar_t* kMenuBarFixedItems[] = {L"weather", L"bluetooth", L"battery", L"network"};

// One glass material: what a preset sets. Settings keeps the global one in its own fields.
struct Material {
    std::wstring preset = L"liquid"; // liquid | frosted | custom (informational)
    double transparency = 0.95;      // 0 = fully tinted, 1 = clear glass
    double blur = 0.50;              // 0 = sharp backdrop, 1 = fully frosted
    double refraction = 30;          // max sample displacement at the rim
    double edge = 24;                // width of the refracting rim
    double dispersion = 0.30;        // relative channel spread of the refraction
    double highlight = 0.80;
    double shadow = 0.30;
    uint32_t tint = 0xFFFFFF; // 0xRRGGBB
    bool operator==(const Material&) const = default;
};

// What a piece of glass belongs to. Each but Global may have a material of its own
// (Settings::materials, under kMaterialKeys); without one it takes the global material,
// as do the popups not named here (notifications, control centre, tray, menus).
enum class MaterialSurface : uint8_t { Global, Taskbar, Start, Launchpad, Spotlight, Widgets };
inline constexpr size_t kMaterialSurfaces = 6;
inline constexpr const wchar_t* kMaterialKeys[kMaterialSurfaces] = {
    nullptr, L"materialTaskbar", L"materialStart", L"materialLaunchpad", L"materialSpotlight", L"materialWidgets"};

// What Work&Flow makes of the taskbar (shell/stage_bar.h).
enum class StageBar : uint8_t { Free, Stays, Aside };

struct Settings {
    // 2: Windows notifications on by default; 3: notifications at the top right, the system's banners as
    // cards there (files before are migrated)
    static constexpr int kVersion = 4;

    // Material (presets change only these). Liquid follows macOS Liquid Glass:
    // nearly clear centre, strong lensing over a wide rim, visible dispersion.
    std::wstring preset = L"liquid"; // liquid | frosted | custom (informational)
    double transparency = 0.95;      // 0 = fully tinted, 1 = clear glass
    double blur = 0.50;              // 0 = sharp backdrop, 1 = fully frosted
    double refraction = 30;          // max sample displacement at the rim
    double edge = 24;                // width of the refracting rim
    double dispersion = 0.30;        // relative channel spread of the refraction
    double highlight = 0.80;
    double shadow = 0.30;
    uint32_t tint = 0xFFFFFF;        // 0xRRGGBB
    // Their own materials, by MaterialSurface; none: the global one above (Global's is always none).
    std::array<std::optional<Material>, kMaterialSurfaces> materials;

    // Layout and content.
    double cornerRadius = 30;        // clamped to half the bar height when drawn
    double width = 1200;             // maximum width when autoWidth
    double height = 60;
    double margin = 10;              // gap above the bottom of the work area
    double iconSize = 30;
    double iconSpacing = 5;          // gap between neighbouring icon plates (bar and right-hand entries)
    double magnify = 1.7;            // dock magnification under the pointer: icon scale, 1 = off
    bool showStart = true;           // the start button at the left of the taskbar
    bool startTray = true;           // the tray's button in the start menu's capsule
    bool startStatus = true;         // the network, volume and battery buttons there
    // The start menu's: small | medium | large | xlarge; empty: as start.json has it
    // (older files). `startIcon`: how large its icons and folders are drawn, four
    // steps of its own.
    std::wstring startSize;
    std::wstring startIcon;
    bool startCentered = false;       // the start menu opens in the middle of the screen, not at the left
    bool startWithBar = false;        // the Windows key brings an auto-hidden bar up with the start menu
    bool startHideLabels = false;     // hide app/folder names under Start menu grid tiles
    bool hoverRise = false;           // glass rises with the pointer's magnification wave
    // A pointer resting just above the bar is answered ahead of time: the glass rises
    // to it (with hoverRise) and the icons magnify — each on its own switch.
    bool riseNear = true;
    bool magnifyNear = false; // off unless chosen: the icons would grow under a pointer working just above the bar
    double nearEnter = 40, nearLeave = 48; // DIP above the glass where that starts, and where it lets go
    bool autoWidth = true;           // shrink to the content
    bool showClock = true;
    bool showClockSeconds = false;    // seconds after the minutes, in the system's long time format
    bool showTray = true;
    bool showStatus = true;
    bool showNotifications = true;
    bool showDesktop = false;        // the Show Desktop slot at the bar's right end
    bool showRunning = true;
    bool showLaunchpad = true;       // the Launchpad entry next to the start logo
    std::wstring launchpadMaterial = L"bar"; // bar: the bar's glass | tint: the glass under a black veil
    std::wstring launchpadShortcut = L"alt+backquote"; // alt+backquote (Alt+`) | alt+l | off: what opens it from the keyboard
    std::wstring launchpadLayout = L"window"; // window: a window in the middle | fullscreen: the whole screen, as macOS
    bool launchpadHideLabels = false; // hide app/folder names under Launchpad tiles
    // Spotlight (ui/spotlight.h): a field that finds apps, Windows' settings, files and folders.
    bool spotlight = true;
    std::wstring spotlightShortcut = L"alt+space"; // alt+space | ctrl+space | off
    bool showNowPlaying = true;      // the now-playing entry (visible while a player has a media session)
    bool nowPlayingShowPaused = true;
    std::wstring nowPlayingMotion = L"normal"; // off | subtle | normal | vivid
    std::wstring nowPlayingRhythm = L"live";   // live: the bars follow the sound | loop: a steady animation
    std::wstring nowPlayingAppMode = L"all";   // all | allow | block
    std::vector<std::wstring> nowPlayingApps;  // AUMIDs or exe names (max 64)
    bool workDesk = true;            // WorkDesk, left of the tray: what lies there is gone after the next start of Windows
    bool workDeskShots = true;       // screenshots come there, too
    bool workDeskShotsOnly = false;  // and the file Windows saves of each one goes to the recycle bin
    bool workDeskCable = true;       // a phone on the cable hands over what its camera adds
    bool showFolderStacks = false;   // the folder stack entry left of the tray
    std::wstring folderStackLayout = L"fan";   // fan | column
    int folderStackMax = 8;          // 4..24
    std::vector<std::wstring> folderStacks;    // folder paths (max 32)
    std::vector<std::wstring> folderStackFiles; // file paths (max 32)
    // The language of the settings window alone: the bar, its popups and the tools speak Windows' display language.
    std::wstring language = L"auto"; // auto | a locale file's tag
    std::wstring textColor = L"auto"; // auto | light | dark
    // When the bar steps out of the way: never | fullscreen (a maximized or full-screen app is in front) | always (waits at the screen edge).
    // The pointer at the edge brings it up. With barDodge (not in always), any overlapping non-transient window also hides it.
    std::wstring autoHide = L"fullscreen";
    bool barDodge = false;           // always or fullscreen: also hide whenever any window overlaps the bar
    bool barReserve = true;          // always shown: the bar keeps its strip of the screen, maximized windows end before it (#40, #129)
    StageBar stageBar = StageBar::Free; // at run time only, never in the file: with Work&Flow the bar stays, or is put aside
    bool barFullscreenHide = true;   // always shown: a full-screen app in front (a video, F11) has the screen, the bar goes (#134)
    bool desktopIconsAvoid = false;  // desktop icons where the bar may be move to the next free places (shell/desktop_icons.h)
    std::wstring barEdge = L"bottom"; // bottom | top | left | right
    std::wstring statusStyle = L"ring"; // the status entry: ring (a ring round the Wi-Fi fan) | icons (network, volume, battery)
    // The menu bar at the top of the main display (ui/menu_bar.h), as macOS's: light | dark (acrylic) | transparent.
    bool menuBar = false;
    std::wstring menuBarStyle = L"light";
    std::vector<std::wstring> menuBarItems{std::begin(kMenuBarItems), std::end(kMenuBarItems)}; // shown on its right (kMenuBarItems)
    std::vector<PinnedApp> menuBarApps; // apps kept on the menu bar, left of its entries (max 16)
    std::vector<std::wstring> controlRows{L"wide:stage"}; // the control centre's optional modules in rows (control_rows.h)
    int controlButtonSize = 60; // a round button's diameter there, DIP (56..70; its row is 70 tall)
    // One Dock, summoned at another display's bottom edge, as on macOS.
    std::wstring dockDisplayMode = L"follow"; // follow (at the active display) | primary | fixed | all
    double dockDisplayDelay = 450;   // milliseconds at another display's bottom edge (100..2000)
    std::wstring dockDisplay;        // fixed display's device-interface ID
    std::wstring desktopDisplay;     // widgets and Work&Flow; empty follows the system primary
    std::wstring taskbarApps = L"all"; // all | primaryAndWindow | window
    bool taskbarRightPrimaryOnly = false; // hide the right-side group on non-primary displays
    // An icon's right-click menu lists the app's own jump list entries (recent
    // places, tasks) and the system's ("run as administrator", "properties").
    bool windowsContextMenu = true;
    // Left-clicking a multi-window taskbar icon opens its window picker instead of cycling windows.
    bool clickWindowPicker = false;
    bool taskbarAppVolume = false; // wheel: app volume; Ctrl+left click: app mute
    double taskbarAppVolumeStep = 2; // percentage points per wheel notch (integer, 1..20)
    bool touchGestures = true;       // touch: tap icons, swipe inward for Start, swipe outward for notifications
    // Notifications (WuYou's own cards above the bell).
    double notifyTimeout = 6;        // seconds a popup stays (3..30)
    bool notifyAlways = false;       // popups stay until dismissed (ignores notifyTimeout)
    std::wstring notifyPlacement = L"topRight"; // topRight (default) | dock | topLeft | bottomLeft | bottomRight (the main screen's)
    bool notifyHideBody = false;     // privacy: no message text; cards excluded from screen capture
    bool notifyFullscreen = false;   // popups also over full-screen apps (never games)
    bool imeStatus = true;           // the status icon shows the foreground window's input language (issue #56)
    bool imeBubble = true;           // with imeStatus: while the bar is hidden, a change shows in a small bubble at the text caret
    bool notifyListener = true;      // Windows notifications as WuYou cards (UserNotificationListener)
    bool notifyFeishu = true;        // Feishu messages as WuYou cards (its own popup, read through UI Automation)
    bool notifyWeChat = true;        // WeChat messages as WuYou cards (its chat list, read through UI Automation)
    bool wechatBlockOfficial = false; // ... but none for its official accounts (公众号, 订阅号, 服务号)
    bool wechatReadDb = false;        // opt-in: read WeChat 4.x's local encrypted session/contact DB in memory
    bool notifyQQ = true;            // QQ's messages (its Windows notifications; a flash without one: a plain card)
    bool notifyWeCom = true;         // WeCom's messages (a flash of its window or tray icon: a plain card)
    bool notifyDingTalk = true;      // DingTalk's messages (likewise)
    // An app asking for attention (a new message: its window or tray icon flashing) on the bar.
    bool attentionLight = true;      // its icon's plate lit white until it is opened
    bool attentionBounce = false;    // its icon hops a few times
    bool barBadges = true;           // unread count badges on taskbar icons
    // Three independent modules: the bar (with its popups and WuYou's notification cards), the
    // desktop widgets and Work&Flow. Any of them may run alone.
    bool bar = true;                 // the glass bar; off: Windows' own taskbar and banners stay in charge
    bool widgets = true;             // desktop widgets (their layout is widgets.json)
    std::wstring widgetDisplayMode = L"all"; // all (every connected display) | desktop (desktopDisplay only)
    bool widgetsOnRight = false;     // mirror the logical grid without rewriting widgets.json
    std::wstring widgetBackdrop = L"desktop"; // the widgets' glass: desktop (captured live, D38) | wallpaper (the files, least work)
    // Work&Flow (ui/stage_manager.h): the app in front on the stage, the others in a strip at the side.
    bool stageManager = false;
    std::wstring stageDisplayMode = L"desktop"; // desktop (desktopDisplay only) | all (independent per display)
    bool stageOnRight = false;       // the strip's side; left by default (the widgets take the other side)
    bool stageOuterEdge = false;     // place each side-by-side display's strip on its outer screen edge
    bool stageAutoHide = false;      // the strip only comes out while the pointer rests on its edge of the screen
    bool stageMinimize = false;      // a window minimized on the stage goes to the strip
    bool stageDragMerge = true;      // a window released over a group in the strip joins it; beside the cards, leaves its set
    bool stageReserve = true;        // always shown, the strip keeps its edge of the screen: maximized windows end beside it
    bool stageShortcut = true;       // Ctrl+Alt+G: the window in front alone on the stage, or grouped again
    bool stageArrange = true;        // windows brought together on the stage are laid out beside each other
    bool stageAdjust = true;         // laid out, they keep the borders between them: one sized, the others follow
    bool stageLive = true;           // a window going to another size there shows what is in it meanwhile, not a picture
    std::wstring stageInSpeed = L"normal";  // windows coming onto the stage: fastest | fast | normal | slow (motion::SpeedPace)
    std::wstring stageOutSpeed = L"normal"; // windows going into the strip: the same
    bool stageAvoid = true;          // always shown, a window taking the stage over the strip moves beside it
    bool stageCloseButton = true;    // a card in the strip shows a close button (its top right) under the pointer
    bool stageScrollWrap = true;     // scrolling the strip wraps past the last card back to the first
    bool stageNotFullscreen = true;  // the flight layer a pixel short of the screen: not taken for a full-screen app
    // Apps Work&Flow leaves alone: their windows are never put away. Defaults cover the
    // screenshot tools whose own overlay/control bar must stay on screen while recording.
    std::vector<std::wstring> stageExcluded = DefaultStageExcluded();
    std::vector<std::wstring> edgeDockApps; // docked at the screen's edge until closed (ui/edge_dock.h); entries as in stageExcluded
    // The widgets' material: glass (the bar's, its ink adapting) | dusk (the glass dimmed, white ink;
    // macOS's dimmed desktop widgets) | color (their own opaque faces, as macOS's full-colour widgets).
    std::wstring widgetMaterial = L"glass";
    std::wstring widgetLocationMode = L"auto"; // auto (Windows location) | manual (selected city)
    std::wstring widgetLocationCountry;
    std::wstring widgetLocationRegion;
    std::wstring widgetLocationCity;
    std::wstring widgetLocationCoords;   // "lat,lon"
    std::wstring widgetLocationTimezone; // Windows TimeZoneKeyName (e.g. "China Standard Time")
    // Windows' own shell (shell/system_chrome.h): put back when turned off or on exit.
    bool hideTaskbar = true;         // the system taskbar is hidden while WuYou runs (a new installation's default)
    bool hideTaskbarKeepWindow = false; // hidden by an empty window region, the window kept visible (floating tools, #153)
    bool genieMinimize = false;      // windows minimize into their bar icon with the genie effect
    std::wstring genieSpeed = L"normal"; // fastest | fast | normal | slow
    // The genie's pictures of windows: auto (sharp on a PC with no battery, efficient on one with) | efficient
    // (those of windows not in front made smaller, less memory) | sharp (whole, at the screen's resolution)
    std::wstring genieQuality = L"auto";
    std::wstring performance = L"balanced"; // what WuYou may cost (performance.h): sparing | balanced | effects
    bool windowPeek = true;          // resting on a window's picture in the bar's preview shows that window, the others veiled
    bool altTabSwitcher = true;      // Alt+Tab opens WuYou's switcher (ui/window_switcher.h) instead of Windows'
    bool winTabOverview = true;      // Win+Tab opens WuYou's overview (ui/window_overview.h) instead of Windows' Task View
    std::wstring switcherSpeed = L"normal"; // Alt+Tab's motion, as genieSpeed: fastest | fast | normal | slow (motion::SpeedPace)
    std::wstring overviewSpeed = L"normal"; // Win+Tab's motion, the same
    // Three and four fingers on a precision touchpad move as macOS moves them (shell/touchpad_input.h,
    // ui/desktop_gestures.h); Windows' own three- and four-finger swipes are off meanwhile.
    bool touchpadGestures = true;
    bool hideBanners = true;         // Do Not Disturb: no system banners, the notifications still become cards (with access to them)
    bool winKeyStart = false;        // the Windows key alone opens WuYou's start menu instead of Windows'
    bool winNumbers = false;         // Win + 1..9, 0 open the bar's apps
    bool fastSearch = true;          // WuYouSearch.exe runs beside WuYou: the start menu and the file manager find files at once
    bool filesExplorer = true;       // WuYou opens folders (Win+E too) in WuYouFiles.exe instead of File Explorer
    bool filesDefault = false;       // other programs' folders and the desktop's as well (shell/files_program.h SetFolderVerb)
    bool filesDialogs = true;        // other programs' open and save dialogs too (shell/file_dialogs.h)
    bool taskManager = true;         // WuYou opens WuYouTasks.exe (Ctrl+Shift+Esc too) instead of Windows' Task Manager
    std::wstring explorerMode = L"light"; // normal | light | off: Windows' own shell while WuYou runs (shell/explorer_rest.h)
    bool trayHost = true;            // WuYou receives the apps' tray icons itself (shell/tray_host.h)
    bool remoteVisible = false;      // remote-control apps see WuYou; the glass shows the wallpaper
    bool pauseDuringGames = false;   // suspend WuYou while a game runs; resume when it exits
    bool startOnLogin = true;        // independent of starting/stopping the current session
    std::wstring startupMode = L"task"; // task (Task Scheduler logon task) | run (HKCU Run entry, which Windows starts late)
    bool autoUpdate = true;          // check GitHub releases on startup and periodically
    // Pinned apps; nullopt = never saved yet (first run imports the Windows pins).
    std::optional<std::vector<PinnedApp>> pins;

    // The material `surface` is drawn with: its own, else the global one.
    Material MaterialFor(MaterialSurface surface) const;

    // Clamps every value into its valid range (input from disk or the pipe).
    void Clamp();

    std::wstring ToJson() const;
    // Missing keys keep the values of `base`; malformed JSON returns false.
    static bool FromJson(const std::wstring& text, const Settings& base, Settings& out);
};

enum class SettingsFileState { Missing, Valid, Corrupt, FutureVersion };

// %LOCALAPPDATA%\WuYou (or --data-dir in development builds)
bool ParseDataDirArgument(const std::vector<std::wstring>& args, std::wstring& outDir, bool& specified);
std::wstring DataDirectory();
std::wstring DataDirectoryArgs();
void WriteDebugMessage(const wchar_t* message);
// %LOCALAPPDATA%\WuYou\settings.json
std::wstring SettingsPath();
// UTF-8 text files (a BOM is skipped); the write replaces the file at once.
std::wstring ReadTextFile(const std::wstring& path);
[[nodiscard]] bool WriteTextFile(const std::wstring& path, const std::wstring& text);
// Copies a corrupt file to `<stem>.corrupt.<YYYYMMDD-HHMMSS>[.<n>].json` (keeping at most `maxBackups`).
[[nodiscard]] bool BackupCorruptSettings(const std::wstring& path, int maxBackups = 3);
Settings LoadSettingsFrom(const std::wstring& path, SettingsFileState* stateOut = nullptr, bool* backupOkOut = nullptr);
Settings LoadSettings();
// True means the file was saved. A failed save says why in `error` (the path,
// the system's reason). `startupChangedOut`, when non-null, reports whether
// `startOnLogin` or `startupMode` differs from the prior valid file on disk.
[[nodiscard]] bool SaveSettingsTo(const std::wstring& path, const Settings& s, std::wstring* error = nullptr,
                                  const std::function<bool(const std::wstring&)>& backupCorrupt = {}, bool* startupChangedOut = nullptr);
[[nodiscard]] bool SaveSettings(const Settings& s, std::wstring* error = nullptr, bool* startupChangedOut = nullptr);
// The process runs below medium integrity (an executable with a Low label):
// the profile and HKCU are closed to it, and its keys cannot reach other windows.
bool LowIntegrity();
bool IsDevelopmentBuild();

} // namespace wuyou
