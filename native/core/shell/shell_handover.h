// Explorer ended as Windows' shell, and brought back (explorerMode off). The order is WinRust's:
//   ended     as Task Manager ends it, with exit code 1, after which Windows does not start it again. Asked to close
//             it may take its desktop and taskbar down and stay as a process: that is how two of them came to run
//             beside each other on a real PC, each new one hanging
//   back      nothing stands in its place any more, no Explorer runs that is not the shell, and only then one is
//             started. It counts as back once the desktop and the taskbar are its own and answer
// GiveExplorerBack is the only place that starts Explorer.
#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace wuyou {

// Started without a folder: "explorer.exe", also with plain switches. With a path, a "/select,..." or as a COM server
// ("/factory,{...} -Embedding") it shows folder windows and is no shell.
bool IsShellCommandLine(std::wstring_view commandLine);

// What the steps below need of Windows; the tests play it.
class ShellWorld {
public:
    virtual ~ShellWorld() = default;
    virtual bool AnyExplorer() = 0;                 // one that is the shell or was started to be
    virtual bool EndExplorers(DWORD patience) = 0;  // all of those. False: one of them is still there
    virtual bool Ready() = 0;                       // the desktop and the taskbar are one Explorer's, and it answers
    virtual void EndStandIns() = 0;                 // our desktop; the Store apps' shell, unless Explorer is the shell
    virtual bool StartExplorer() = 0;
    virtual bool SigningOut() = 0;
    virtual bool Pause(DWORD ms) = 0; // false: no time left, stop here
};

inline constexpr DWORD kExplorerEndMs = 10000;    // for its process to be gone
inline constexpr DWORD kExplorerOwnMs = 10000;    // one that somebody else started may take to become the shell
inline constexpr DWORD kExplorerStartMs = 30000;  // and ours
inline constexpr DWORD kExplorerSteadyMs = 1000;  // ready without a break
inline constexpr DWORD kWindowsRestartMs = 2000;  // Windows' own restart of a shell that ended
inline constexpr int kExplorerStarts = 3;

// False: it is not back yet. Then none was started beside one that will not go; to be tried again later.
bool GiveExplorerBack(ShellWorld& world);

// The process of the desktop, if that is Explorer's: another shell the user chose is none of WuYou's business.
DWORD ExplorerPid();
bool ExplorerThere(); // an Explorer that is the shell or was started to be, ready or not
// How long Explorer has started no program that still runs, ms: it starts the apps of the sign-in one after the other.
ULONGLONG ExplorerQuietMs(DWORD pid);

// Of this session.
std::vector<DWORD> ProcessesNamed(const wchar_t* name);
void EndProcessesNamed(const wchar_t* name);

// Windows' frame around Store apps belongs to the shell it was started under, and so does what sleeps in it, Settings
// above all: under the next shell none of it shows. Ended while no Store app has a window, Windows starts them anew.
void EndIdleStoreApps();

// A key of this session under Explorer's own; Windows forgets it at the sign-out.
bool MarkSession(const wchar_t* name);

// The word that WuYou has ended Explorer: in the registry, in a key that Windows forgets at the sign-out, where the
// next one starts Explorer anyway.
bool NoteExplorerOut(bool out);
bool ExplorerNotedOut();

// The real thing, one process at a time (WuYou, its guard, a WuYou that starts). `stop`: set, it ends early.
bool EndExplorer();
bool ReturnExplorer(HANDLE stop = nullptr);
// As ReturnExplorer, if WuYou has ended it and it is still out: a run that did not end as it should.
void StartExplorerIfLeftOut();

} // namespace wuyou
