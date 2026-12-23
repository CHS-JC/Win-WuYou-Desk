// Windows' own Settings while Explorer is closed. They are a Store app: they need a shell, and a process of theirs that
// was left asleep under an earlier one swallows every start and shows nothing. So they are not only started here, but
// looked for on the screen; where they do not come, Explorer has to come back for them (ExplorerRest).
#pragma once

#include "shell/shell_launch.h"

#include <windows.h>

#include <optional>
#include <string>

namespace wuyou {

// The request as it can be met without Explorer, if it is one for Settings: any "ms-settings:" page or the app itself.
// Two flyouts of Explorer's become the pages that do the same.
std::optional<LaunchRequest> AsWindowsSettings(const LaunchRequest& request);

// An address that may stand unquoted on a command line.
bool PlainSettingsAddress(const std::wstring& target);

// What the steps below need of Windows; the tests play it.
class SettingsWorld {
public:
    virtual ~SettingsWorld() = default;
    virtual bool ShellUp() = 0;      // some shell is there for Store apps
    virtual bool Showing() = 0;      // a window of Settings the user can see
    virtual void EndUnseen() = 0;    // its processes, none of which shows a window
    virtual void Open(int attempt) = 0;
    virtual void Raise() = 0;
    virtual bool Pause(DWORD ms) = 0; // false: stop here
};

inline constexpr DWORD kSettingsShellMs = 5000;                     // for the Store apps' shell to be up
inline constexpr DWORD kSettingsShowMs[] = {8000, 5000};            // for the window, at each attempt
inline constexpr DWORD kSettingsStepMs = 100;

// False: they did not come up.
bool ShowSettings(SettingsWorld& world);

// The real thing; takes seconds, so not on the UI thread. `stop`: set, it ends early.
bool ShowWindowsSettings(const LaunchRequest& request, HANDLE stop);

} // namespace wuyou
