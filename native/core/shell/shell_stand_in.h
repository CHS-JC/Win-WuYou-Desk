// What stands in for Explorer while it is closed (explorerMode off):
//   the desktop    WuYouFiles.exe --desktop: icons, wallpaper, menu (rust/explorer, from WinRust). It comes first,
//                  over Explorer's: only when it stands is Explorer ended, and the screen is never without one
//   Store apps     Windows' own ShellAppRuntime.exe: Settings, Calculator and the like start only where a shell offers
//                  them its services. In a job of WuYou's, so that it never outlives WuYou: Explorer takes the desktop
//                  only while no other shell is there.
//   the work area  WuYou's bars keep their strips themselves (own_app_bars.h)
//   the rest       what minimized windows, dialogs and the Windows key's shortcuts need of a shell (shell_duties.h)
// All of it is gone before Explorer starts again, and none of it writes a setting that outlasts the session.
#pragma once

#include "shell/shell_duties.h"

#include <windows.h>

#include <memory>
#include <string>
#include <vector>

namespace wuyou {

inline constexpr wchar_t kOwnDesktopTitle[] = L"WuYou desktop"; // rust/explorer/src/desktop.rs has it too
inline constexpr DWORD kStandInGoneMs = 3000;

inline HWND OwnDesktop() { return FindWindowW(L"Progman", kOwnDesktopTitle); }

std::wstring FilesProgramPath(); // WuYouFiles.exe beside WuYou.exe; empty if it is missing

// Asks our desktop to go, whoever started it, and waits until its window is no longer in Explorer's way. One that does
// not answer is ended.
void EndOwnDesktop();

// A Store app with an open window: what it needs of the shell goes with Explorer.
bool OpenStoreApp();

// A program started with the user's own environment, not WuYou's: what is started from it inherits it. `more` is added
// to it ("NAME=value").
bool StartWithUserEnvironment(const std::wstring& program, std::wstring commandLine, DWORD flags, const std::wstring& more, PROCESS_INFORMATION& pi);

class ShellStandIn {
public:
    ShellStandIn() = default;
    ~ShellStandIn() { Stop(); }
    ShellStandIn(const ShellStandIn&) = delete;
    ShellStandIn& operator=(const ShellStandIn&) = delete;

    void ShowDesktop();        // first, Explorer still there
    void TakeOver(HWND host);  // Explorer has ended: the rest
    // On the status timer: a desktop that ended by itself is started again, a few times, and so is the Store apps' shell.
    // True once a desktop has come.
    bool Tick();
    // All of it goes, without waiting; the desktop is asked (ReturnExplorer sees to its end).
    void Stop();
    bool DesktopUp() const;
    bool DesktopFailed() const; // it keeps ending
    // The Store apps' shell, now rather than with the next look.
    void NeedAppShell()
    {
        if (on_)
            StartAppRuntime();
    }
    // Strips of the screen the icons leave free besides the work area (desktopIconsAvoid).
    void KeepClear(const std::vector<RECT>& strips);

private:
    void StartAppRuntime();
    void StartDesktop();
    void WriteStrips();
    bool shown_ = false, on_ = false; // the desktop; all the rest
    int desktopStarts_ = 0;
    ULONGLONG runtimeAsked_ = 0;
    std::unique_ptr<ShellDuties> duties_;
    HWND seen_ = nullptr;                                 // the desktop's window
    HANDLE job_ = nullptr, runtime_ = nullptr, desktop_ = nullptr; // processes
    std::wstring strips_;
};

// Where Explorer has the icons, for our desktop to take over ("column, row, item"); before Explorer closes.
std::wstring ExplorerIconsPath();

} // namespace wuyou
