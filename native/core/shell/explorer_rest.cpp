#include "shell/explorer_rest.h"

#include "log.h"
#include "posted.h"
#include "settings.h"
#include "shell/desktop_icons.h"
#include "shell/process_integrity.h"
#include "shell/shell_handover.h"
#include "shell/shell_taskbar.h"
#include "shell/windows_settings.h"

#include <psapi.h>
#include <shobjidl.h>
#include <winrt/base.h>

#include <utility>

namespace wuyou {

namespace {

constexpr DWORD kExitMs = 15000; // for Explorer to be back while WuYou quits; the guard sees to the rest
constexpr DWORD kFullScreenMs = 1500; // the taskbar is told of a full-screen window for this long
constexpr ULONGLONG kFolderStartMs = 60000; // between a start of Explorer and the folder it was started for

// Where the icons are, for our desktop. On a thread of its own: Explorer is asked, and it may take its time.
void NoteIcons()
{
    const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (!NoteDesktopIcons(ExplorerIconsPath()))
        Log(L"explorer: where its icons are could not be read; our desktop keeps what it knows");
    if (SUCCEEDED(co))
        CoUninitialize();
}

void SetMemoryPriority(HANDLE process, ULONG priority)
{
    MEMORY_PRIORITY_INFORMATION info{};
    info.MemoryPriority = priority;
    SetProcessInformation(process, ProcessMemoryPriority, &info, sizeof(info));
}

// Folders the user has open, or a copy or a question under way: they are Explorer's, and would close with it.
bool HasOpenWindows(DWORD pid)
{
    struct Search {
        DWORD pid;
        bool found = false;
    } search{pid};
    EnumWindows(
        [](HWND h, LPARAM l) -> BOOL {
            auto* s = reinterpret_cast<Search*>(l);
            DWORD owner = 0;
            wchar_t cls[32] = {};
            if (!IsWindowVisible(h) || !GetWindowThreadProcessId(h, &owner) || owner != s->pid || !GetClassNameW(h, cls, 32))
                return TRUE;
            s->found = !wcscmp(cls, L"CabinetWClass") || !wcscmp(cls, L"OperationStatusWindow") || !wcscmp(cls, L"#32770");
            return !s->found;
        },
        reinterpret_cast<LPARAM>(&search));
    return search.found;
}

// The time since `at`, which must have been taken before: asked anew each time, for a moment taken at the start of a
// function lies before one noted in the middle of it, and the difference of the two is no small negative number but a huge one.
ULONGLONG Since(ULONGLONG at) { return GetTickCount64() - at; }

// Waits for the thread, and answers other programs' messages meanwhile: an Explorer that starts asks every window.
void WaitAnswering(HANDLE thread, DWORD ms)
{
    const ULONGLONG until = GetTickCount64() + ms;
    for (ULONGLONG now = GetTickCount64(); now < until; now = GetTickCount64()) {
        if (MsgWaitForMultipleObjects(1, &thread, FALSE, DWORD(until - now), QS_SENDMESSAGE) != WAIT_OBJECT_0 + 1)
            return;
        MSG m;
        PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
    }
}

// A taskbar that comes up while a game already fills the screen does not know of it, and would lie over the game until
// the next change of windows. Told for a moment, Explorer then goes by its own look again.
void TellOfFullScreen(HANDLE stop)
{
    const HWND front = GetForegroundWindow();
    RECT r{};
    MONITORINFO mi{sizeof(mi)};
    if (!front || front == GetShellWindow() || !GetWindowRect(front, &r) || !GetMonitorInfoW(MonitorFromWindow(front, MONITOR_DEFAULTTONEAREST), &mi))
        return;
    if (r.left > mi.rcMonitor.left || r.top > mi.rcMonitor.top || r.right < mi.rcMonitor.right || r.bottom < mi.rcMonitor.bottom)
        return;
    const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    winrt::com_ptr<ITaskbarList2> taskbar;
    if (SUCCEEDED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(taskbar.put()))) && SUCCEEDED(taskbar->HrInit()) &&
        SUCCEEDED(taskbar->MarkFullscreenWindow(front, TRUE))) {
        WaitForSingleObject(stop, kFullScreenMs);
        taskbar->MarkFullscreenWindow(front, FALSE);
        Log(L"explorer: its taskbar knows of the full-screen window in front");
    }
    taskbar = nullptr;
    if (SUCCEEDED(co))
        CoUninitialize();
}

} // namespace

ExplorerRest::ExplorerRest(HWND notify, UINT msg)
    : notify_(notify),
      msg_(msg),
      stop_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
      settingsStop_(CreateEventW(nullptr, TRUE, FALSE, nullptr))
{
}

ExplorerRest::~ExplorerRest()
{
    RestoreForExit();
    CloseHandle(stop_);
    CloseHandle(settingsStop_);
}

void ExplorerRest::To(ExplorerState state)
{
    state_ = state;
    // Elsewhere they are started as ever.
    if (Out())
        RouteWindowsSettings(notify_, msg_, WPARAM(ExplorerNews::SettingsWanted));
    else
        RouteWindowsSettings(nullptr);
}

void ExplorerRest::OpenSettings(const LaunchRequest& request)
{
    if (!Out())
        return ShellLaunchAsync(request); // Explorer has come back meanwhile
    if (settingsBusy_)
        return; // asked for twice
    settings_ = request;
    if (state_ != ExplorerState::Out)
        return; // with the next news
    if (settingsNeedExplorer_)
        return LendExplorer();
    standIn_.NeedAppShell();
    ShowOnWorker(request);
}

void ExplorerRest::ShowOnWorker(const LaunchRequest& request)
{
    if (settingsWorker_.joinable())
        settingsWorker_.join(); // it has posted its news, or was told to stop
    ResetEvent(settingsStop_);
    settingsBusy_ = true;
    settingsWorker_ = std::thread([notify = notify_, msg = msg_, stop = settingsStop_, request] {
        PostMessageW(notify, msg, WPARAM(ShowWindowsSettings(request, stop) ? ExplorerNews::SettingsShown : ExplorerNews::SettingsNotShown), 0);
    });
}

void ExplorerRest::LendExplorer()
{
    lent_ = true;
    Return(L"Windows' Settings do not show without it");
    Waiting(ExplorerWait::Settings);
    told_ |= 1u << unsigned(ExplorerWait::InUse); // the user knows
}

void ExplorerRest::LendToGame()
{
    lent_ = true;
    Return(L"a game has the screen, WuYou is paused");
}

void ExplorerRest::SetGame(bool on)
{
    if (std::exchange(game_, on) == on || !on)
        return; // after the game it goes as one that was lent (Tick)
    switch (ExplorerForGame(state_)) {
    case GameStep::StayIn:
        tried_ = false; // after the game
        GiveUp(L"a game has the screen");
        break;
    case GameStep::BringBack: LendToGame(); break;
    case GameStep::Nothing: break;
    }
}

void ExplorerRest::Run(std::function<ExplorerNews()> work)
{
    if (worker_.joinable())
        worker_.join(); // it has posted its news, or has nothing more to do
    busy_ = true;
    worker_ = std::thread([this, work = std::move(work)] { PostMessageW(notify_, msg_, WPARAM(work()), 0); });
}

void ExplorerRest::SetMode(ExplorerMode mode)
{
    if (mode == mode_)
        return;
    mode_ = mode;
    tried_ = trimmed_ = borrowed_ = false;
    waiting_ = ExplorerWait::Nothing;
    told_ = 0;
    if (mode == ExplorerMode::Off && IsElevatedProcess())
        Log(L"explorer: WuYou runs as administrator and starts apps without those rights through Explorer; it stays");
    if (mode != ExplorerMode::Off) {
        if (state_ == ExplorerState::Preparing)
            GiveUp(L"the setting changed");
        else if (state_ == ExplorerState::Out)
            Return(L"the setting changed");
    }
    if (mode == ExplorerMode::Normal && lowered_) {
        if (const winrt::handle process{OpenProcess(PROCESS_SET_INFORMATION, FALSE, lowered_)}; process && lowered_ == ExplorerPid())
            SetMemoryPriority(process.get(), MEMORY_PRIORITY_NORMAL);
        lowered_ = 0;
    }
}

bool ExplorerRest::Tick(bool rested, bool barUp)
{
    const ULONGLONG age = state_ == ExplorerState::In && mode_ != ExplorerMode::Normal ? ShellTaskbarAgeMs() : 0;
    if (age >= (borrowed_ ? kLentSettledMs : kExplorerSettledMs)) {
        if (!borrowed_ && (rested || !trimmed_)) // one that goes again in a moment would only read it all back
            Trim();
        if (mode_ == ExplorerMode::Off && !tried_ && !settingsBusy_ && Since(lookedAt_) >= (borrowed_ ? 0 : kLookEveryMs - 500)) {
            lookedAt_ = GetTickCount64();
            const DWORD pid = ExplorerPid();
            const ExplorerNow now{.shellAgeMs = age,
                                  .quietMs = borrowed_ ? 0 : ExplorerQuietMs(pid),
                                  .elevated = IsElevatedProcess(),
                                  .barUp = barUp,
                                  .inUse = HasOpenWindows(pid) || OpenStoreApp(),
                                  .lent = borrowed_};
            if (pid && MayCloseExplorer(mode_, state_, tried_, now))
                Prepare();
            else if (pid)
                Waiting(WhyNotYet(now));
        }
    }
    if (state_ == ExplorerState::Preparing) {
        standIn_.Tick();
        if (!barUp || !standIn_.DesktopUp())
            steadySince_ = 0;
        else if (!steadySince_)
            steadySince_ = GetTickCount64();
        if (standIn_.DesktopFailed() || (!steadySince_ && Since(preparedAt_) >= kDesktopPatienceMs)) {
            GiveUp(L"our own desktop did not come up");
            Waiting(ExplorerWait::NoDesktop);
        }
        return false;
    }
    if (state_ == ExplorerState::Returning) {
        if (!busy_ && Since(returnedAt_) >= kReturnEveryMs)
            Return(L"once more");
        return false;
    }
    if (state_ != ExplorerState::Out)
        return false;
    if (Since(lookedAt_) >= kLookEveryMs - 500) { // the timer is no more exact
        lookedAt_ = GetTickCount64();
        if (ExplorerThere()) {
            startedAt_ = lookedAt_;
            Return(L"somebody has started it");
            Waiting(ExplorerWait::Started);
            return false;
        }
    }
    if (!barUp)
        return Return(L"WuYou's bar is off"), false;
    const bool came = standIn_.Tick();
    if (standIn_.DesktopFailed())
        return Return(L"our own desktop keeps ending"), false;
    return came;
}

void ExplorerRest::Trim()
{
    trimmed_ = true;
    const DWORD pid = ExplorerPid();
    if (!pid)
        return;
    const winrt::handle process{OpenProcess(PROCESS_SET_QUOTA | PROCESS_SET_INFORMATION | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
    if (!process)
        return;
    if (lowered_ != pid) {
        SetMemoryPriority(process.get(), MEMORY_PRIORITY_BELOW_NORMAL);
        lowered_ = pid;
    }
    PROCESS_MEMORY_COUNTERS before{sizeof(before)}, after{sizeof(after)};
    GetProcessMemoryInfo(process.get(), &before, sizeof(before));
    EmptyWorkingSet(process.get());
    GetProcessMemoryInfo(process.get(), &after, sizeof(after));
    Log(L"explorer: working set %zu -> %zu MB", size_t(before.WorkingSetSize >> 20), size_t(after.WorkingSetSize >> 20));
}

void ExplorerRest::Waiting(ExplorerWait why)
{
    if (why == waiting_)
        return;
    waiting_ = why;
    constexpr const wchar_t* kWhy[] = {L"nothing",
                                       L"the apps of the sign-in",
                                       L"WuYou's bar, which is off",
                                       L"a folder, a copy or a Store app to be closed",
                                       L"a start without administrator rights",
                                       L"the next start of WuYou, our own desktop did not come up",
                                       L"the next start of WuYou, somebody has started Explorer",
                                       L"Windows' Settings to be closed"};
    Log(L"explorer: waiting for %s", kWhy[size_t(why)]);
    const unsigned bit = 1u << unsigned(why);
    if (why >= ExplorerWait::InUse && !(told_ & bit) && onWaiting)
        onWaiting(why);
    told_ |= bit;
}

void ExplorerRest::Prepare()
{
    tried_ = true;
    To(ExplorerState::Preparing);
    preparedAt_ = GetTickCount64();
    steadySince_ = 0;
    Log(L"explorer: to be closed; our own desktop first");
    if (borrowed_) // our desktop knows where its icons are
        return standIn_.ShowDesktop();
    Run([] { return NoteIcons(), ExplorerNews::IconsNoted; });
}

void ExplorerRest::GiveUp(const wchar_t* why)
{
    Log(L"explorer: it stays, %s", why);
    standIn_.Stop();
    To(ExplorerState::In);
}

void ExplorerRest::Close(const std::function<void()>& before)
{
    if (state_ != ExplorerState::Preparing)
        return;
    if (const DWORD pid = ExplorerPid(); !pid || HasOpenWindows(pid) || OpenStoreApp()) {
        tried_ = false; // opened in the last moment: later
        return GiveUp(L"it is in use");
    }
    To(ExplorerState::Leaving);
    before();
    Run([] { return EndExplorer() ? ExplorerNews::Ended : ExplorerNews::NotEnded; });
}

void ExplorerRest::Return(const wchar_t* why)
{
    Log(L"explorer: to be brought back, %s", why);
    question_.Close();
    SetEvent(settingsStop_); // what is not on the screen yet is opened with Explorer
    To(ExplorerState::Returning);
    standIn_.Stop();
    if (onReturning)
        onReturning();
    Run([stop = stop_, game = game_] {
        if (!ReturnExplorer(stop))
            return ExplorerNews::NotBack;
        if (game)
            TellOfFullScreen(stop);
        return ExplorerNews::Back;
    });
}

bool ExplorerRest::OnNews(ExplorerNews news, LPARAM l)
{
    if (news < ExplorerNews::Keep)
        busy_ = false;
    switch (news) {
    case ExplorerNews::IconsNoted:
        if (state_ == ExplorerState::Preparing)
            standIn_.ShowDesktop();
        return false;
    case ExplorerNews::Ended:
    case ExplorerNews::NotEnded:
        if (state_ != ExplorerState::Leaving)
            return false;
        lowered_ = 0;
        if (news == ExplorerNews::NotEnded || mode_ != ExplorerMode::Off) {
            Return(news == ExplorerNews::NotEnded ? L"its process stays" : L"the setting changed");
            return true;
        }
        To(ExplorerState::Out);
        borrowed_ = false;
        lookedAt_ = GetTickCount64();
        if (game_) { // it began in this very moment
            LendToGame();
            return true;
        }
        standIn_.TakeOver(notify_);
        Log(L"explorer: closed; WuYou brings it back when it quits");
        if (!ExplorerQuestionAnswered())
            question_.Ask(
                [notify = notify_, msg = msg_](bool keep) { PostMessageW(notify, msg, WPARAM(keep ? ExplorerNews::Keep : ExplorerNews::BringBack), 0); });
        if (const auto wanted = std::exchange(settings_, std::nullopt))
            OpenSettings(*wanted);
        return true;
    case ExplorerNews::Back:
        if (state_ != ExplorerState::Returning)
            return false;
        To(ExplorerState::In);
        trimmed_ = false;
        borrowed_ = std::exchange(lent_, false) || (startedAt_ && folderAt_ && Since(folderAt_) < kFolderStartMs);
        if (borrowed_)
            tried_ = false;
        if (const auto wanted = std::exchange(settings_, std::nullopt))
            ShowOnWorker(*wanted);
        return true;
    case ExplorerNews::NotBack: returnedAt_ = GetTickCount64(); return false;
    case ExplorerNews::BringBack:
        if (state_ == ExplorerState::Out) {
            Return(L"not everything works without it");
            if (onRefused)
                onRefused();
        }
        return false;
    case ExplorerNews::Keep: return false;
    case ExplorerNews::SettingsWanted:
        if (const auto request = TakePosted<LaunchRequest>(l))
            OpenSettings(*request);
        return false;
    case ExplorerNews::SettingsShown:
        settingsBusy_ = false;
        settings_.reset();
        return false;
    case ExplorerNews::SettingsNotShown:
        settingsBusy_ = false;
        if (state_ == ExplorerState::Out && settings_) {
            settingsNeedExplorer_ = true;
            LendExplorer();
        }
        return false;
    }
    return false;
}

void ExplorerRest::OnTaskbarCreated()
{
    if (state_ == ExplorerState::Out && ExplorerThere()) {
        startedAt_ = GetTickCount64();
        Return(L"its taskbar is there");
        Waiting(ExplorerWait::Started);
    }
}

void ExplorerRest::FolderTaken()
{
    folderAt_ = GetTickCount64();
    if (state_ != ExplorerState::In || borrowed_ || !startedAt_ || Since(startedAt_) >= kFolderStartMs)
        return;
    startedAt_ = 0;
    borrowed_ = true;
    tried_ = false;
}

void ExplorerRest::RestoreForExit()
{
    SetEvent(settingsStop_);
    if (settingsWorker_.joinable()) {
        WaitAnswering(settingsWorker_.native_handle(), kExitMs);
        settingsWorker_.join();
    }
    question_.Close();
    if (state_ == ExplorerState::Preparing)
        GiveUp(L"WuYou quits");
    if (state_ == ExplorerState::Leaving && worker_.joinable()) {
        WaitAnswering(worker_.native_handle(), kExitMs);
        worker_.join();
        To(ExplorerState::Out);
    }
    if (state_ == ExplorerState::Out)
        Return(L"WuYou quits");
    if (worker_.joinable()) {
        WaitAnswering(worker_.native_handle(), kExitMs);
        SetEvent(stop_);
        worker_.join();
    }
    To(ExplorerState::In);
    SetMode(ExplorerMode::Normal);
}

} // namespace wuyou
