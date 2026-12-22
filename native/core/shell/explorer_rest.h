// What WuYou does about Windows' own shell, explorer.exe (explorerMode). It draws the desktop, the taskbar and Windows'
// flyouts whether or not a folder is open.
//   normal  left as it is
//   light   it runs, but gives back the memory it has not touched lately each time input rests, and Windows takes its
//           pages before those of the apps in use (as WuYou's own processes, memory_trim.h)
//   off     WITHDRAWN: no setting leads here any more ("off" is read as light, settings.cpp). On a real PC Explorer took its
//           desktop and taskbar down when asked, but its process stayed (RmShutdown: 351 after 30 s). Without a shell window it
//           was taken for gone, and a second Explorer started beside it: that one hung, and so did the next two, until
//           the first process ended. Before this is offered again, such a process has to be ended first.
//           Asked to close while WuYou runs, by the Restart Manager, Windows' own way for installers: no process is
//           killed and no setting of Windows is written, so signing in again brings it back in any case. Meanwhile
//           there is a desktop of our own, and what Store apps need (shell_stand_in.h)
// It is started again when the setting changes, when WuYou quits and, should WuYou crash, by its guard process
// (StartExplorerIfLeftOut); explorer.off in WuYou's folder says that it is WuYou that closed it.
#pragma once

#include "shell/shell_stand_in.h"

#include <windows.h>

#include <atomic>
#include <functional>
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

// Explorer starts the apps that start with Windows: it is left to do so before it is asked to close.
inline constexpr ULONGLONG kExplorerSettledMs = 90000;

enum class ExplorerState { In, Closing, Out };

// Whether to ask it to close now. Once for each time the setting is chosen or WuYou starts: a program that starts
// Explorer again wants it, and two that turn each other's shell on and off would be worse than its memory.
inline bool ShouldCloseExplorer(ExplorerMode mode, ExplorerState state, bool tried, bool elevated, ULONGLONG shellAgeMs)
{
    return mode == ExplorerMode::Off && state == ExplorerState::In && !tried && !elevated && shellAgeMs >= kExplorerSettledMs;
}

class ExplorerRest {
public:
    // Posts `msg` to `notify` once Explorer has closed (wParam 1) or has not (0).
    ExplorerRest(HWND notify, UINT msg);
    ~ExplorerRest(); // as RestoreForExit
    ExplorerRest(const ExplorerRest&) = delete;
    ExplorerRest& operator=(const ExplorerRest&) = delete;

    void SetMode(ExplorerMode mode);
    // On the status timer. `rested`: input has rested for a while (RestedForTrim). True once a desktop of our own has
    // come: windows that lie on the desktop take their places again.
    bool Tick(bool rested);
    bool ShouldClose() const; // not while a folder is open or a copy runs: those are Explorer's
    // In the background; the message follows. `before` runs once Out() holds: it puts the taskbar back as Windows had
    // it, for Explorer keeps what it has as it closes.
    void Close(const std::function<void()>& before);
    void Closed(bool ok); // the message has come
    // A taskbar of Explorer's is there again though it was out: true once.
    bool CameBack();
    // Closing or closed by WuYou: nothing of Windows' taskbar is to be hidden meanwhile.
    bool Out() const { return state_ != ExplorerState::In; }
    void RestoreForExit();
    // Strips of the screen our own desktop leaves free of icons.
    void KeepClear(const std::vector<RECT>& strips) { standIn_.KeepClear(strips); }

private:
    void Trim();
    HWND notify_;
    UINT msg_;
    ExplorerMode mode_ = ExplorerMode::Normal;
    ExplorerState state_ = ExplorerState::In;
    bool tried_ = false, trimmed_ = false;
    DWORD lowered_ = 0; // the process whose memory priority was lowered
    HANDLE stop_ = nullptr;                // WuYou quits while Explorer is being asked
    std::atomic<DWORD> session_{~0u};      // the Restart Manager's, while it asks
    std::thread worker_;
    ShellStandIn standIn_;                 // while it is out
};

// Explorer started, if WuYou closed it and it is still out (a run that ended unasked). Not while Windows shuts down.
// `patience`: how long one that is on its way out may take, ms.
void StartExplorerIfLeftOut(DWORD patience = 0);

} // namespace wuyou
