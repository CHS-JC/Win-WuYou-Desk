// WuYou: the resident process. Owns the glass bar, its popups, the desktop
// widgets, the tray icon and the settings pipe. Explorer's taskbar stays
// unless the user hides it (setting hideTaskbar, shell/system_chrome.h; D37).

#include "app_handlers.h"
#include "app_launch.h"
#include "app_runtime.h"
#include "clock.h"
#include "crash_dump.h"
#include "host_messages.h"
#include "launch_args.h"
#include "localization.h"
#include "log.h"
#include "memory_trim.h"
#include "render/capture.h"
#include "resource.h"
#include "settings.h"
#include "settings_server.h"
#include "shell/app_registration.h"
#include "shell/earlier_install.h"
#include "shell/explorer_rest.h"
#include "shell/keyboard_hook.h"
#include "shell/logon_task.h"
#include "shell/patient_call.h"
#include "shell/shell_handover.h"
#include "shell/system_chrome.h"
#include "shell/task_model.h"
#include "shell/tray_model.h"
#include "shell/update_checker.h"
#include "ui/notifications.h"

#include <windows.h>
#include <dbt.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wtsapi32.h>

#include <winrt/Windows.Foundation.h>

#include <optional>
#include <string>
#include <thread>
#include <vector>

using namespace wuyou;

namespace {

constexpr double kLongMs = 40; // of one message: several frames

LRESULT CALLBACK HostProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    const SentHere sent(m);
    LRESULT result = 0;
    if (g_app.tasks && g_app.tasks->HandleMessage(m, w, l, result))
        return result;
    if (m == g_app.taskbarCreated && m != 0) {
        HandleTaskbarCreated();
        return 0;
    }
    if (HandleUiAndStatusMessage(h, m, w, l, result))
        return result;
    if (HandleSystemAndLifecycleMessage(h, m, w, l, result))
        return result;
    return DefWindowProcW(h, m, w, l);
}

void CreateHostWindow(HINSTANCE instance)
{
    WNDCLASSEXW wc{sizeof(wc)};
    wc.hInstance = instance;
    wc.lpfnWndProc = HostProc;
    wc.lpszClassName = kHostClass;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_WUYOU));
    wc.hIconSm = static_cast<HICON>(
        LoadImageW(instance, MAKEINTRESOURCEW(IDI_WUYOU), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    if (!wc.hIconSm)
        wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);
    g_app.host = CreateWindowExW(WS_EX_TOOLWINDOW, kHostClass, L"WuYou", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    g_app.taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    ChangeWindowMessageFilterEx(g_app.host, g_app.taskbarCreated, MSGFLT_ALLOW, nullptr);
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    SetLanguage(L"auto");
    if (PWSTR profile = nullptr; SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Profile, 0, nullptr, &profile))) {
        SetCurrentDirectoryW(profile);
        CoTaskMemFree(profile);
    }
    int argumentCount = 0;
    auto* startupArguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
    std::vector<std::wstring> args(startupArguments, startupArguments + (startupArguments ? argumentCount : 0));
    LocalFree(static_cast<HLOCAL>(startupArguments));
    const wuyou::CoreLaunchOptions launch = wuyou::ParseCoreLaunchOptions(args);
    g_app.readyEvent = launch.readyEvent;
    if (const std::optional<int> code = HandleLaunchCommand(launch, instance))
        return *code;
    int instanceExit = 0;
    HANDLE mutex = AcquireInstanceMutex(instanceExit, launch.replace);
    if (!mutex)
        return instanceExit;

    winrt::init_apartment(winrt::apartment_type::single_threaded);
    if (!TakeOverEarlierInstall()) {
        MessageBoxW(nullptr, Tr(L"The earlier version of WuYou is still running. Quit it, then start this one again."), L"WuYou",
                    MB_ICONWARNING | MB_SETFOREGROUND);
        return 1;
    }
    SetCurrentProcessExplicitAppUserModelID(kAppId);
    g_app.instance = instance;
    Log(L"core: WuYou %s", AppVersion().c_str());
    if (const auto since = SecondsSinceSignIn())
        Log(L"core: starting, %llu s after the sign-in", *since);
    else
        Log(L"core: starting");
    LowerMemoryPriority();
    if (LowIntegrity())
        Log(L"core: running at low integrity (WuYou.exe has a Low label?): settings cannot be saved, the Windows key is left alone");
    RegisterApplication(ExeDir());
    InstallCrashHandlers(&SystemChrome::EmergencyRestore);
    g_app.chrome = std::make_unique<SystemChrome>();

    CreateHostWindow(instance);
    PatientHere();
    StartExplorerIfLeftOut(); // a run that ended with Explorer closed, its guard too
    g_app.explorer = std::make_unique<ExplorerRest>(g_app.host, WM_EXPLORER_NEWS);
    g_app.explorer->onReturning = [] { ApplyTrayHostSetting(g_app.tray.get(), false); };
    g_app.explorer->onWaiting = [](ExplorerWait why) {
        if (!g_app.notes)
            return;
        Notice notice;
        notice.source = L"explorer";
        notice.app = L"WuYou";
        notice.title = why == ExplorerWait::Settings ? Tr(L"Windows Explorer is back for Settings") : Tr(L"Windows Explorer stays open for now");
        notice.body =
            why == ExplorerWait::InUse    ? Tr(L"It closes once no folder and no app from the Store is open, minimized ones included.") :
            why == ExplorerWait::Elevated ? Tr(L"WuYou runs as administrator. Start it without those rights to have Explorer closed.") :
            why == ExplorerWait::Started  ? Tr(L"Windows or a program has started it again. WuYou leaves it alone until its next start.") :
            why == ExplorerWait::Settings ? Tr(L"Windows' Settings do not open without it here. It closes again by itself once you have closed them.") :
                                            Tr(L"WuYou's own desktop did not come up, so nothing was changed.");
        g_app.notes->Post(std::move(notice));
    };
    g_app.explorer->onRefused = [] {
        if (g_app.server)
            g_app.server->Modify([](Settings& s) { s.explorerMode = L"light"; });
    };

    Settings settings = LoadSettings();
    std::thread startupThread = StartLogonUpdate(settings);
    if (!settings.pins) {
        settings.pins = TaskModel::ImportWindowsPins();
        Log(L"core: imported %zu Windows taskbar pins", settings.pins->size());
    }
    g_app.capturable = launch.debugCapturable;
    if (launch.debugCapturable)
        KeyboardHook::TakeInjectedKeys();
    SetRemoteVisible(settings.remoteVisible);
    if (settings.remoteVisible)
        Log(L"core: remote-control mode on: WuYou shows in every capture, the glass shows the wallpaper");

    InitializeSubsystems(instance, settings);
    AddTrayIcon();
    UpdateStatus();
    g_app.brightnessNotify = RegisterPowerSettingNotification(g_app.host, &kBrightnessSetting, DEVICE_NOTIFY_WINDOW_HANDLE);
    // The screen off or the session locked: WuYou rests meanwhile (screen_state.h).
    g_app.displayNotify = RegisterPowerSettingNotification(g_app.host, &kSessionDisplaySetting, DEVICE_NOTIFY_WINDOW_HANDLE);
    g_app.sessionNotify = WTSRegisterSessionNotification(g_app.host, NOTIFY_FOR_THIS_SESSION) != FALSE;
    DEV_BROADCAST_DEVICEINTERFACE_W volumeInterface{sizeof(DEV_BROADCAST_DEVICEINTERFACE_W)};
    volumeInterface.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    volumeInterface.dbcc_classguid = kVolumeInterface;
    g_app.usbNotify = RegisterDeviceNotificationW(g_app.host, &volumeInterface, DEVICE_NOTIFY_WINDOW_HANDLE);
    if (!g_app.usbNotify)
        Log(L"usb: could not register for volume notifications (%lu)", GetLastError());
    SetTimer(g_app.host, kStatusTimer, kStatusMs, nullptr);
    g_app.tray->Refresh();
    if (!g_app.readyEvent.empty()) {
        SetTimer(g_app.host, kReadyTimer, 50, nullptr);
        PostMessageW(g_app.host, WM_WUYOU_SERVER_READY, 0, 0);
    }

    MSG msg;
    // WM_QUIT only comes once nothing posted is left, and Explorer's word that a strip has moved can come again and again: the
    // host window gone is what ends it.
    while (g_app.host && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        const double from = wuyou::ClockMs();
        DispatchMessageW(&msg);
        const double ms = wuyou::ClockMs() - from;
        NoteHeld(msg.message, ms);
        if (ms >= kLongMs) { // nothing of WuYou moved meanwhile
            wchar_t name[64] = {};
            if (IsWindow(msg.hwnd) && !GetWindowTextW(msg.hwnd, name, 64)) // (our own windows' names)
                GetClassNameW(msg.hwnd, name, 64);
            Log(L"core: held for %.0f ms by message 0x%04X (%llu) of %s", ms, msg.message, static_cast<unsigned long long>(msg.wParam), name);
        }
    }
    PeekMessageW(&msg, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE); // seen to: no other loop is to end by it
    ShutdownApp(mutex, startupThread);
    return 0;
}
