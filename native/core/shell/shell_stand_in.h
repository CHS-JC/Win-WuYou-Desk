// What stands in for Explorer while it is closed (explorerMode off):
//   the desktop    WuYouFiles.exe --desktop: icons, wallpaper, menu (rust/explorer, from WinRust)
//   Store apps     Windows' own ShellAppRuntime.exe: Settings, Calculator and the like start only where a shell offers
//                  them its services. In a job of WuYou's, so that it never outlives WuYou: Explorer takes the desktop
//                  only while no other shell is there.
//   the work area  WuYou's bars keep their strips themselves (own_app_bars.h)
// All of it is gone before Explorer starts again, and none of it writes a setting that outlasts the session.
#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace wuyou {

inline constexpr wchar_t kOwnDesktopTitle[] = L"WuYou desktop"; // rust/explorer/src/desktop.rs has it too
inline constexpr DWORD kStandInGoneMs = 3000;

inline HWND OwnDesktop() { return FindWindowW(L"Progman", kOwnDesktopTitle); }

// Asks our desktop to go, whoever started it, and waits until its window is no longer in Explorer's way; and for the
// Store apps' stand-in, which ends with its WuYou. False: another shell is there and stays.
bool EndStandIns(DWORD patience = kStandInGoneMs);

// A program started with the user's own environment, not WuYou's: what is started from it inherits it. `more` is added
// to it ("NAME=value").
bool StartWithUserEnvironment(const std::wstring& program, std::wstring commandLine, DWORD flags, const std::wstring& more, PROCESS_INFORMATION& pi);

class ShellStandIn {
public:
    ShellStandIn() = default;
    ~ShellStandIn() { Stop(); }
    ShellStandIn(const ShellStandIn&) = delete;
    ShellStandIn& operator=(const ShellStandIn&) = delete;

    void Start(HWND host);
    // On the status timer: a desktop that ended by itself is started again, a few times. True once it has come.
    bool Tick();
    void Stop(bool explorerIsBack = false); // back already: the work area is as it set it
    bool On() const { return on_; }
    // Strips of the screen the icons leave free besides the work area (desktopIconsAvoid).
    void KeepClear(const std::vector<RECT>& strips);

private:
    void StartAppRuntime();
    void StartDesktop();
    void WriteStrips();
    bool on_ = false;
    int desktopStarts_ = 0;
    HWND seen_ = nullptr;                                 // the desktop's window
    HANDLE job_ = nullptr, runtime_ = nullptr, desktop_ = nullptr; // processes
    std::wstring strips_;
};

// Where Explorer has the icons, for our desktop to take over ("column, row, item"); before Explorer closes.
std::wstring ExplorerIconsPath();

} // namespace wuyou
