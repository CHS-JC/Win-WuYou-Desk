# The Rust programs: files, search and task manager

WuYou's core is C++ and its settings app C#. Three parts are Rust programs of their own, in `rust/`, and lie next to
`WuYou.exe` in the package. Each can be deleted: WuYou then falls back to File Explorer or Windows' Task Manager, or
the start menu finds apps only. The settings' page **Rust tools** (`--page tools`) turns each on or off, says what that
changes and shows the memory each takes.

| Program | Source | What it does | When it runs |
| --- | --- | --- | --- |
| `WuYouFiles.exe` | `rust/explorer` | The file manager: tabs, search while typing, ZIP and 7z, preview | While one of its windows is open |
| `WuYouSearch.exe` | `rust/search` | Knows the name of every file on the PC's own drives | While WuYou runs (`fastSearch`) |
| `WuYouTasks.exe` | `rust/taskmanager` | The task manager: processes, performance, startup apps, what slows the PC down | While its window is open |

`rust/common` is shared by them. The file manager, the task manager and `common` are derived from WinRust; what was taken over and what was
left out is in [rust/NOTICE.md](../rust/NOTICE.md). The search was written for WuYou.

## Where they are used

- **Folders** WuYou opens itself (Win+E, the bar, folder stacks, the start menu, "open file location"): in the file
  manager, setting `filesExplorer`. A folder already shown in a window brings that window to the front (`--reuse`).
- **Folders other programs open**: File Explorer, unless `filesDefault` is turned on. Then `open` for `Directory` and `Drive`
  is set under `HKCU\Software\Classes` in volatile keys and named as their default action, for Windows names none. Both
  are deleted when the setting is turned off, when WuYou quits and, should it crash, by its guard process; Windows
  itself drops the keys at sign-out, and the name alone leads to File Explorer. An entry another file manager made is
  left as it is.
- **Files in the start menu and Spotlight**: below the apps, while typing. Atrium Desktop 3.3.0 brought a search service of its
  own for Spotlight, which runs as LocalSystem; here Spotlight asks `WuYouSearch.exe` instead, so nothing needs an administrator.
- **Task manager**, setting `taskManager`: Ctrl+Shift+Esc (`shell/tasks_program.h`) and WuYou's menus. While a window that runs as
  administrator is in front, Windows' own Task Manager opens, for WuYou does not see that key then.

## Explorer meanwhile

Explorer draws the desktop, Windows' taskbar and its flyouts, so Windows keeps it running without any folder window. The setting
`explorerMode` (`native/core/shell/explorer_rest.h`) says what WuYou does about it: `normal` nothing, `light` (the default) has it
give back memory it has not used lately whenever input rests, and nothing else.

**Closing it (`off`) was withdrawn.** On a real PC the desktop and the taskbar went black and windows were lost. WuYou's log and
Windows' event log show how: asked to close, Explorer took its desktop and taskbar down, but its process did not end (`RmShutdown`
returned 351 after 30 seconds). `StartExplorerIfLeftOut` looks for the shell's window, found none and started a second Explorer beside
the first. That one hung, as did the two after it, until the first process crashed three minutes later; the next start was fine. Why
the first did not end is not known. A new attempt has to make sure that the old process is gone before anything takes its place.

The value is read as `light`, and no page offers it. What follows describes the code as it stands, which nothing starts now.
Explorer was asked to close through the Restart Manager and started again when the setting changed, when WuYou quit and, after a
crash, by the guard process.

While it is closed, `native/core/shell/shell_stand_in.h` puts three things in its place, all of them gone before it starts again:

- **The desktop**: `WuYouFiles.exe --desktop <process id of WuYou>`. A window of the class `Progman` titled `WuYou desktop` with
  the icons, the wallpaper of each display and the menu. It ends with that process, or when asked by the registered message
  `WuYou.Desktop.Quit`; a copy still running finishes without a window. WuYou starts it again if it ends by itself, four starts at most.
  In `%LOCALAPPDATA%\WuYou\files` lie `desktop-explorer.txt` (where Explorer had the icons, noted as it closes),
  `desktop-icons.txt` (where they are here) and `desktop-clear.txt` (where the bar comes up). Explorer's own arrangement is only read.
- **Store apps**: Windows' `ShellAppRuntime.exe`, which offers them the services of a shell. It is in a job that ends with WuYou, for
  Explorer takes the desktop only where no other shell is. The one thing written is Explorer's note that this session's startup apps
  have run (`SessionInfo\<session>\RunStuffHasBeenRun`, volatile, normally there already), or they would start twice.
- **The edges of the screen**: Explorer keeps them free for bars otherwise. `native/core/shell/own_app_bars.h` answers WuYou's own
  bars and sets the work area, which Windows does not keep beyond the session. Bars of other programs get no place meanwhile.

By hand: `WuYouFiles.exe --desktop` beside a running Explorer lies over its desktop; `Alt+F4` does not close it, Task Manager does.

## The search

- No service, no administrator rights. It reads the folders as the user does, so it finds what the user may see, and
  follows changes as Windows reports them. Network drives and removable drives are not read; there the file manager
  walks the folder.
- What it knows is kept in `%LOCALAPPDATA%\WuYou\search`, so the next start is quick. The uninstaller deletes it.
- Asked over the pipe `\\.\pipe\wuyou-search-<session>`, which only this user may open, and only from this PC. A request is
  the words, then optional lines `limit 50`, `in C:\folder`, `only files` or `only folders`. The answer has a line
  for each hit, `F` or `D` and the path, and ends with `# total names ready` (or `building`).
- By hand: `WuYouSearch.exe --find words`.

## Building and testing

`tools/build.ps1` builds them with cargo (Rust from https://rustup.rs). Alone, from `rust/`:

```powershell
cargo test --workspace
cargo build --release --workspace
```

`tests/desktop-lab` drives the whole program on a real Windows desktop with real input; the workflow `desktop-lab`
runs it and puts pictures and logs in the job's log (`unpack-log.py` takes them out).
