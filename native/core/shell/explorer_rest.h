// What WuYou does about Windows' own shell, explorer.exe (explorerMode). It draws the desktop, the taskbar and Windows'
// flyouts whether or not a folder is open.
//   normal  left as it is
//   light   it runs, but gives back the memory it has not touched lately each time input rests, and Windows takes its
//           pages before those of the apps in use (as WuYou's own processes, memory_trim.h)
//   off     ended while WuYou runs, as WinRust does it. No setting of Windows is written, so signing in again brings it
//           back in any case. The steps, each only when the one before it holds:
//             In         left alone until the apps of the sign-in have started, no folder or Store app is open
//             Preparing  our own desktop comes up over Explorer's; it has to stand for a while beside WuYou's bar
//             Leaving    Explorer's process is ended (shell_handover.h)
//             Out        what else Explorer did is done in its place (shell_stand_in.h). An Explorer that somebody
//                        starts, a desktop that keeps ending or the bar turned off end this
//             Returning  what stands in its place goes, then Explorer comes back
//           A first version asked it to close, which left its process behind; see docs/RUST.md
// Should WuYou crash or hang, its guard process brings Explorer back.
#pragma once

#include "shell/explorer_question.h"
#include "shell/shell_launch.h"
#include "shell/shell_stand_in.h"

#include <windows.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace wuyou {

enum class ExplorerMode { Normal, Light, Off };

inline ExplorerMode ExplorerModeOf(std::wstring_view name)
{
    return name == L"off" ? ExplorerMode::Off : name == L"normal" ? ExplorerMode::Normal : ExplorerMode::Light;
}

// Explorer starts the apps of the sign-in one after the other, and waits up to half a minute for each: it has done so
// once it has been there this long and has started nothing for a while (WinRust's times).
inline constexpr ULONGLONG kExplorerSettledMs = 90000, kExplorerQuietMs = 35000;
inline constexpr ULONGLONG kDesktopSteadyMs = 4000;    // our desktop and the bar, before Explorer goes
// One that WuYou brought back for Windows' Settings or a game starts no apps, and it all stood without it before: no
// long waits.
inline constexpr ULONGLONG kLentSettledMs = 1500, kLentSteadyMs = 800;
inline constexpr UINT kSoonMs = 400; // between two looks while something is about to happen
inline constexpr ULONGLONG kDesktopPatienceMs = 30000; // and no longer than this for them to come
inline constexpr ULONGLONG kLookEveryMs = 3000;        // whether somebody has started Explorer
inline constexpr ULONGLONG kReturnEveryMs = 10000;     // an Explorer that did not come back is asked for again

enum class ExplorerState { In, Preparing, Leaving, Out, Returning };

struct ExplorerNow {
    ULONGLONG shellAgeMs = 0, quietMs = 0; // 0: no shell yet
    bool elevated = false;                 // an elevated WuYou starts apps through Explorer
    bool barUp = false;                    // without WuYou's bar there would be none
    bool inUse = false;                    // a folder, a copy or a Store app: they would close with it
    bool lent = false;                     // here for Windows' Settings or a game only
};

// What it waits for before it closes Explorer, or why it does not at all. The user is told from InUse on.
enum class ExplorerWait { Nothing, SignIn, BarOff, InUse, Elevated, NoDesktop, Started, Settings };

inline ExplorerWait WhyNotYet(const ExplorerNow& now)
{
    if (now.elevated)
        return ExplorerWait::Elevated;
    if (!now.barUp)
        return ExplorerWait::BarOff;
    if (now.inUse)
        return ExplorerWait::InUse;
    const bool settled = now.lent ? now.shellAgeMs >= kLentSettledMs : now.shellAgeMs >= kExplorerSettledMs && now.quietMs >= kExplorerQuietMs;
    return settled ? ExplorerWait::Nothing : ExplorerWait::SignIn;
}

// Whether to begin now. Once for each time the setting is chosen or WuYou starts: whoever starts Explorer again wants it.
inline bool MayCloseExplorer(ExplorerMode mode, ExplorerState state, bool tried, const ExplorerNow& now)
{
    return mode == ExplorerMode::Off && state == ExplorerState::In && !tried && WhyNotYet(now) == ExplorerWait::Nothing;
}

// A game has the screen and WuYou steps aside (pauseDuringGames): Windows' own taskbar and desktop are to be there.
enum class GameStep { Nothing, StayIn, BringBack };

inline GameStep ExplorerForGame(ExplorerState state)
{
    switch (state) {
    case ExplorerState::Preparing: return GameStep::StayIn;
    case ExplorerState::Out: return GameStep::BringBack;
    default: return GameStep::Nothing; // there, on its way back, or still going: then once it is gone
    }
}

// What has come from the background, the message's wParam. With SettingsWanted its lParam is a LaunchRequest*.
enum class ExplorerNews { IconsNoted, Ended, NotEnded, Back, NotBack, Keep, BringBack, SettingsWanted, SettingsShown, SettingsNotShown };

class ExplorerRest {
public:
    // Posts `msg` to `notify` with ExplorerNews.
    ExplorerRest(HWND notify, UINT msg);
    ~ExplorerRest(); // as RestoreForExit
    ExplorerRest(const ExplorerRest&) = delete;
    ExplorerRest& operator=(const ExplorerRest&) = delete;

    void SetMode(ExplorerMode mode);
    // WuYou is paused for a game: an Explorer that is out comes back for as long, and goes again soon after.
    void SetGame(bool on);
    // On the status timer, and every kSoonMs while Soon(). `rested`: input has rested for a while (RestedForTrim). True once a desktop of our own has
    // come: windows that lie on the desktop take their places again.
    bool Tick(bool rested, bool barUp);
    bool ReadyToClose() const
    {
        return state_ == ExplorerState::Preparing && steadySince_ && GetTickCount64() - steadySince_ >= (borrowed_ ? kLentSteadyMs : kDesktopSteadyMs);
    }
    // Something is about to happen that the status timer would see late: our desktop coming up, Settings being closed.
    bool Soon() const { return state_ == ExplorerState::Preparing || (state_ == ExplorerState::In && borrowed_ && !tried_ && mode_ == ExplorerMode::Off); }
    // Explorer is there for Windows' Settings or a game and goes again after them: what would only be changed back meanwhile stays.
    bool Borrowed() const { return borrowed_ && mode_ == ExplorerMode::Off; }
    // `before` runs once Out() holds: it puts the taskbar back as Windows had it.
    void Close(const std::function<void()>& before);
    // The message has come. True: who keeps the strips of the screen has changed, the shell's settings apply anew.
    bool OnNews(ExplorerNews news, LPARAM l = 0);
    void OnTaskbarCreated(); // perhaps Explorer's
    // Another program had Windows open a folder, and the file manager shows it now (shell/folder_takeover.h). Explorer
    // was started for no more than that: it goes again, as after Windows' Settings.
    void FolderTaken();
    // Ended by WuYou or about to be: nothing of Windows' taskbar is to be hidden meanwhile.
    bool Out() const { return state_ != ExplorerState::In && state_ != ExplorerState::Preparing; }
    // It is on its way: our taskbar stand-in has to be out of its way, too.
    bool Returning() const { return state_ == ExplorerState::Returning; }
    void RestoreForExit();
    // Strips of the screen our own desktop leaves free of icons.
    void KeepClear(const std::vector<RECT>& strips) { standIn_.KeepClear(strips); }
    std::function<void()> onReturning; // before it is started: WuYou's tray host goes
    std::function<void(ExplorerWait)> onWaiting; // it stays for now; once for each reason
    std::function<void()> onRefused;   // everything does not work without it: the setting goes back

private:
    void To(ExplorerState state);
    // Windows' Settings are wanted while Explorer is out: without it if they show, else it comes back for them, and
    // goes again as soon as they are closed.
    void OpenSettings(const LaunchRequest& request);
    void ShowOnWorker(const LaunchRequest& request);
    void LendExplorer();
    void LendToGame();
    void Trim();
    void Waiting(ExplorerWait why);
    void Prepare();
    void GiveUp(const wchar_t* why);
    void Return(const wchar_t* why);
    void Run(std::function<ExplorerNews()> work); // on the worker, its news posted
    HWND notify_;
    UINT msg_;
    ExplorerMode mode_ = ExplorerMode::Normal;
    ExplorerState state_ = ExplorerState::In;
    bool tried_ = false, trimmed_ = false, busy_ = false;
    ExplorerWait waiting_ = ExplorerWait::Nothing;
    unsigned told_ = 0; // a bit for each ExplorerWait
    DWORD lowered_ = 0; // the process whose memory priority was lowered
    ULONGLONG preparedAt_ = 0, steadySince_ = 0, lookedAt_ = 0, returnedAt_ = 0, startedAt_ = 0, folderAt_ = 0; // startedAt_: by somebody else
    HANDLE stop_ = nullptr; // WuYou quits
    std::thread worker_;
    std::thread settingsWorker_;
    HANDLE settingsStop_ = nullptr;
    std::optional<LaunchRequest> settings_; // wanted, and not on the screen yet
    bool settingsBusy_ = false, settingsNeedExplorer_ = false;
    bool lent_ = false, borrowed_ = false; // it comes back for Settings or a game; it is there for them
    bool game_ = false;                    // WuYou is paused for one
    ShellStandIn standIn_;
    ExplorerQuestion question_;
};

} // namespace wuyou
