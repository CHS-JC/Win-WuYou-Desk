// WuYouCoreHost window messages shared by main.cpp and settings_server.h.
#pragma once

#include <windows.h>

namespace wuyou {

// Effective settings changed; lParam unused, host reads SettingsServer::Current().
constexpr UINT WM_WUYOU_SETTINGS = WM_APP + 1;
constexpr UINT WM_TRAY = WM_APP + 2;
constexpr UINT WM_OPEN_SETTINGS = WM_APP + 3; // sent by a second WuYou.exe
constexpr UINT WM_CATALOG = WM_APP + 4;       // the app catalog has news
constexpr UINT WM_NOTICE = WM_APP + 5;        // lParam: Notice* from the listener thread
constexpr UINT WM_TRAY_ICONS = WM_APP + 6;    // the tray model has read the icons
constexpr UINT WM_VOLUME = WM_APP + 7;        // the default playback device's volume changed
// Sent by the pipe thread: WidgetKind in wParam, WidgetSize in lParam (scalars).
constexpr UINT WM_WUYOU_ADD_WIDGET = WM_APP + 9;
constexpr UINT WM_STATUS = WM_APP + 10;       // lParam: SystemStatus*, read off the UI thread
// Background package is validated and ready; also posted cross-process as 0x8000 + 11 by settings/WuYou.Settings/ReleaseInstaller.cs.
constexpr UINT WM_UPDATE_READY = WM_APP + 11;
constexpr UINT WM_WIN_KEY = WM_APP + 12;      // Windows key alone (0, winKeyStart), Win + 1..9, 0 (1..10, winNumbers), Win+Tab (kWinTabParam, winTabOverview)
constexpr int kStageHotKey = 1;               // WM_HOTKEY: Ctrl+Alt+G (stageShortcut)
constexpr UINT WM_USB = WM_APP + 13;          // the device worker has queued removal notices
constexpr UINT WM_IME_STATE = WM_APP + 20;    // the input method may have changed (ImeWatcher)
constexpr UINT WM_BADGES = WM_APP + 21;       // an app's unread badge count changed (WeChatSource)
constexpr UINT WM_WUYOU_SERVER_READY = WM_APP + 22; // settings server pipe is listening and Ready() is true
constexpr UINT WM_WUYOU_AGENT_DRAG_OVER = WM_APP + 23;
constexpr UINT WM_WUYOU_AGENT_DRAG_LEAVE = WM_APP + 24;
constexpr UINT WM_WUYOU_AGENT_DROP_FILES = WM_APP + 25;
// Posted by the pipe thread (pick-apps): Launchpad chooses apps for the settings app. wParam: the pick's
// id (SettingsServer::FinishPick), lParam: for what (PickPurpose).
constexpr UINT WM_WUYOU_PICK_APPS = WM_APP + 26;
enum class PickPurpose { MenuBar, Stage, Dock, Edge };
constexpr UINT WM_LISTENER_ACCESS = WM_APP + 27; // wParam 1: NotificationListener access is Allowed
constexpr UINT WM_GAME_WATCH = WM_APP + 28;      // watched game process exited while paused/suppressed
constexpr UINT WM_SWITCH_KEY = WM_APP + 29;      // Alt+Tab (SwitchKey): a SwitchCommand in wParam
constexpr UINT WM_TOUCHPAD = WM_APP + 30;        // three or four fingers on the touchpad (TouchpadInput::Take)
constexpr UINT WM_TASK_KEY = WM_APP + 31;        // Ctrl+Shift+Esc (TaskKey)
constexpr UINT WM_EXPLORER_NEWS = WM_APP + 32;   // wParam: ExplorerNews (ExplorerRest)
constexpr UINT WM_JUMP_LIST_READY = WM_APP + 33; // lParam: async jump list payload ready for open GlassMenu
constexpr UINT WM_OPEN_SETTINGS_QUEUED = WM_APP + 34; // host-owned queue wakeup for LifecycleServer open-settings
// Windows' own Settings, 1: display, 2: personalization; posted by rust/explorer/src/desktop.rs and the settings app.
constexpr UINT WM_WINDOWS_SETTINGS = WM_APP + 35;
constexpr UINT WM_FOLDER_TAKEN = WM_APP + 36; // SetFolderTakeover: wParam 1: taken over, 0: it stays with Explorer

} // namespace wuyou
