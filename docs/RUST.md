# The Rust programs: files, search, task manager and phone link

WuYou's core is C++ and its settings app C#. Four parts are Rust programs of their own, in `rust/`, and lie next to
`WuYou.exe` in the package. Each can be deleted: WuYou then falls back to File Explorer or Windows' Task Manager, or
the start menu finds apps only, and WorkDesk has no phone. The settings' page **Rust tools** (`--page tools`) turns each on or off, says what that
changes and shows the memory each takes.

| Program | Source | What it does | When it runs |
| --- | --- | --- | --- |
| `WuYouFiles.exe` | `rust/explorer` | The file manager: tabs, search while typing, ZIP and 7z, preview | While one of its windows is open |
| `WuYouSearch.exe` | `rust/search` | Knows the name of every file on the PC's own drives | While WuYou runs (`fastSearch`) |
| `WuYouTasks.exe` | `rust/taskmanager` | The task manager: processes, performance, startup apps, what slows the PC down | While its window is open |
| `WuYouLink.exe` | `rust/link` | Brings a phone to WorkDesk, by Wi-Fi or by cable, without an app on the phone | While a phone is being connected or is connected |

`rust/common` is shared by them. The file manager, the task manager and `common` are derived from WinRust; what was taken over and what was
left out is in [rust/NOTICE.md](../rust/NOTICE.md). The search and the phone link were written for WuYou.

## Where they are used

- **Folders** WuYou opens itself (Win+E, the bar, folder stacks, the start menu, "open file location"): in the file
  manager, setting `filesExplorer`. A folder already shown in a window brings that window to the front (`--reuse`).
- **Folders other programs open**: File Explorer, unless `filesDefault` is turned on. Then `open` for `Directory` and `Drive`
  is set under `HKCU\Software\Classes` in volatile keys and named as their default action, for Windows names none. Both
  are deleted when the setting is turned off, when WuYou quits and, should it crash, by its guard process; Windows
  itself drops the keys at sign-out, and the name alone leads to File Explorer. An entry another file manager made is
  left as it is.
  Some programs ask Explorer itself to show a file in its folder (Chrome's "Show in folder"); no key is asked then. With
  the same setting on, a new Explorer window is kept unseen for a moment, its folder and the marked file are read, shown in
  the file manager, and the window is closed (`native/core/shell/folder_takeover.h`). Places that are no folders (This PC, a
  ZIP, a phone) and windows that were open before stay Explorer's.
- **Other programs' open and save dialogs**, setting `filesDialogs` (on, while `filesExplorer` is). `WuYouDialogs.dll`
  (`native/dialogs`) stands in for the two classes `FileOpenDialog` and `FileSaveDialog`, for this user only. The keys below
  `HKCU\Software\Classes\CLSID` are volatile, too, and go as those above do (`native/core/shell/file_dialogs.h`); another program's
  entry is left as it is. The library wraps Windows' own dialog and asks `WuYouFiles.exe --pick` through two pipes. If anything
  fails, Windows' dialog comes up instead. It does so at once for a program that adds buttons of its own to it, and always in
  32-bit programs, those run as administrator and Store apps. The library stays loaded in the programs that used it,
  so what is registered is a copy in `%LOCALAPPDATA%\WuYou\dialogs`, one for each version. The uninstaller deletes the folder.
  A program that names no window for its dialog gets the one of its own that is in front, and the dialog's window says whose it is
  (`WuYou.PickFor`): a window docked at the edge stays while its dialog is open, and Work&Flow gives the dialog no stage.
- **Files in the start menu and Spotlight**: below the apps, while typing. Atrium Desktop 3.3.0 brought a search service of its
  own for Spotlight, which runs as LocalSystem; here Spotlight asks `WuYouSearch.exe` instead, so nothing needs an administrator.
- **Task manager**, setting `taskManager`: Ctrl+Shift+Esc (`shell/tasks_program.h`) and WuYou's menus. While a window that runs as
  administrator is in front, Windows' own Task Manager opens, for WuYou does not see that key then.

## Explorer meanwhile

Explorer draws the desktop, Windows' taskbar and its flyouts, so Windows keeps it running without any folder window. The setting
`explorerMode` (`native/core/shell/explorer_rest.h`) says what WuYou does about it: `normal` nothing, `light` (the default) has it
give back memory it has not used lately whenever input rests, and `off` (experimental) ends it while WuYou runs.

The order is WinRust's, and each step waits for the one before it:

1. Explorer has been the shell for 90 seconds and has started no program for 35 (it starts the apps of the sign-in), WuYou's bar is
   on, and no folder, copy or Store app is open. An elevated WuYou leaves it alone, for it starts apps through Explorer.
   While one of these is missing, `core.log` says which, and a card tells the user what they can do about it.
2. Our own desktop comes up over Explorer's and has to stand for a few seconds. If it does not, nothing else happens.
3. The guard process runs, and Explorer's process is ended with exit code 1, as Task Manager
   does it; Windows does not start it again then. Processes that only show folder windows stay.
   Its taskbar stays hidden as WuYou had it: shown for that moment, it would have every window laid out anew twice.
4. What else Explorer did is done in its place, see below.
5. The first time, and again after each Windows update, WuYou asks whether everything works. Without an answer Explorer comes back
   after 30 seconds and the setting goes to `light` (`explorer_question.h`).

It comes back when the setting changes, when WuYou quits, when the bar is turned off or our desktop keeps ending, and when an Explorer
turns up that somebody else started. The guard process brings it back if WuYou crashes or does not answer for about 20 seconds. All of
them go through `GiveExplorerBack` (`native/core/shell/shell_handover.h`), one process at a time: everything of ours goes first, an
Explorer that runs but does not become the shell is ended, and only when none is left is a new one started. One that cannot be ended
means trying again later. It counts as back once desktop and taskbar belong to one Explorer and answer.

**Why so strict:** the first version asked Explorer to close through the Restart Manager. On a real PC it took its desktop and taskbar
down, but its process did not end (`RmShutdown` returned 351 after 30 seconds). A look for the shell's window found none, and a second
Explorer was started beside the first. That one hung, as did the two after it, until the first crashed three minutes later. Meanwhile
the desktop and the taskbar were black and windows were lost. `native/tests/shell_handover.cpp` plays this and other bad turns.

No setting of Windows is written for it. That the taskbar hides itself (`hideTaskbar`) is put back when WuYou quits, in Explorer's own
value (`StuckRects3`) if Explorer is not there to be told, and by the guard or the next start after a crash. Two keys mark this session, both volatile, so Windows forgets them at the sign-out:
`SessionInfo\<session>\RunStuffHasBeenRun` and `StartupHasBeenRun`, Explorer's own notes that the apps of the sign-in have run, or they
would start twice. A third, `WuYouExplorerOut`, tells the guard and the next WuYou that Explorer is out.

While it is closed, `native/core/shell/shell_stand_in.h` stands in its place:

- **The desktop**: `WuYouFiles.exe --desktop <process id of WuYou>`. A window of the class `Progman` titled `WuYou desktop` with
  the icons, the wallpaper of each display and the menu. It ends with that process, or when asked by the registered message
  `WuYou.Desktop.Quit`; a copy still running finishes without a window. WuYou starts it again if it ends by itself, four starts at most.
  In `%LOCALAPPDATA%\WuYou\files` lie `desktop-explorer.txt` (where Explorer had the icons, noted as it closes),
  `desktop-icons.txt` (where they are here) and `desktop-clear.txt` (where the bar comes up). Explorer's own arrangement is only read.
- **The wallpaper for other programs** (`rust/explorer/src/wallpaper_service.rs`): Windows' class `DesktopWallpaper` is offered by Explorer
  only while it runs. Without it (`0x80040154`), Windows' Settings show an empty frame beside the PC's name and cannot set a
  picture. Our desktop announces the class to COM meanwhile, with nothing in the registry for it, and withdraws it as it goes.
  A picture for one of several displays and slide shows stay Explorer's.
- **Store apps**: Windows' `ShellAppRuntime.exe`, which offers them the services of a shell. It is in a job that ends with WuYou, for
  Explorer takes the desktop only where no other shell is. It may end by itself and is looked for every 30 seconds.
- **Windows' Settings** (`native/core/shell/windows_settings.h`): a Store app that keeps a sleeping process, which under another shell
  than its own swallows every start and shows nothing. It and Windows' frame around Store apps are ended whenever the shell changes and
  no Store app is open. Whatever WuYou starts of Settings is then looked for on the screen. If it does not come up within some seconds,
  Explorer is brought back for it, with a card that says so, and closes again by itself, within some two seconds of
  Settings being closed. For the rest of WuYou's run it comes back at once for them then. `core.log` has a line `settings:` for each time.
- **Games**: WuYou pausing for one (`pauseDuringGames`) brings Explorer back, for otherwise there would be no taskbar at all. A
  taskbar that comes up while the game already fills the screen is told so (`ITaskbarList2`), else it would lie over the game. After
  the game it goes again as after Settings.
- **The edges of the screen**: Explorer keeps them free for bars otherwise. `native/core/shell/own_app_bars.h` answers WuYou's own
  bars and sets the work area, which Windows does not keep beyond the session. Bars of other programs get no place meanwhile.
  Maximized windows are laid over the new work area, as Explorer does it.
- **Windows, shortcuts and media keys** (`native/core/shell/shell_duties.h`): minimized windows go out of sight, dialogs come up on
  the screen, and Win+D, M, R, I, P, E, Win+arrows and the media keys work. A shortcut that another program has stays its own.
- **Screenshots**: Windows' own capture does not come up without Explorer. `WuYouFiles.exe --snip region|screen|window` puts a PNG into
  Pictures\Screenshots and the picture into the clipboard: Win+Shift+S, PrtSc, Win+PrtSc, Alt+PrtSc and the control centre.
  PrtSc lets a region be chosen or takes the whole screen, as Windows' own setting for that key says.
- **The keyboard layouts**: Win+Space and the list that Windows shows for it are Explorer's. `shell/keyboard_layouts.h` asks the window in front
  to take the next layout or input method (Shift: the one before), and `ui/layout_panel.h` lists them at the bottom of the display. A
  window with administrator rights cannot be asked.
- **Tray icons**: WuYou collects them, whatever `trayHost` says.

Missing meanwhile: Windows' notifications, its volume and network flyouts, the clipboard history (Win+V), screen recording with the
Snipping Tool and Snap layouts.

By hand: `WuYouFiles.exe --desktop` beside a running Explorer lies over its desktop; `Alt+F4` does not close it, Task Manager does.

## A narrow window

The file manager's window goes down to 360 x 260 (logical px), and nothing in it lies over anything else. As it gets
narrower, the address keeps at least 150 px, and the buttons give way in this order (`Shows::fit` in `ui.rs`): the copy,
paste, rename and delete buttons, the word "New", the details pane, Refresh, the view, New, Forward. What has gone from
the toolbar is in the folder menu ("..."). In the list, Type goes first, then Size, then Date modified, each whole.

## The search

- No service, no administrator rights. It reads the folders as the user does, so it finds what the user may see, and
  follows changes as Windows reports them. Network drives and removable drives are not read; there the file manager
  walks the folder.
- What it knows is kept in `%LOCALAPPDATA%\WuYou\search`, so the next start is quick. The uninstaller deletes it.
  It is written after the first full read, every four hours if something changed, and at the end; between, only memory changes.
- Asked over the pipe `\\.\pipe\wuyou-search-<session>`, which only this user may open, and only from this PC. A request is
  the words, then optional lines `limit 50`, `in C:\folder`, `only files` or `only folders`. The answer has a line
  for each hit, `F` or `D` and the path, and ends with `# total names ready` (or `building`).
- By hand: `WuYouSearch.exe --find words`.

## The phone link

WorkDesk (`native/core/work_desk_host.h`) starts it, and talks to it in lines over stdin and stdout (`rust/link/src/main.rs`
lists them). It ends with WuYou, when it is told to, when no phone came within five minutes, and when the phone has been
gone for fifteen.

- **By Wi-Fi**: the phone button in WorkDesk shows a code. It opens a page that the PC itself serves (port 47811, on the
  address of its own Wi-Fi or Ethernet adapter alone, private networks only) in the phone's own browser. There one takes a photo or
  chooses files, pastes a text, and sees what was copied on the PC and what lies on WorkDesk.
- **Safety**: the code holds a key of 256 bits that only this PC has (kept with Windows' data protection in
  `%LOCALAPPDATA%\WuYou\link.key`). Each request and answer is sealed with it (ChaCha20-Poly1305), a request counts once and in
  one session only. Without the key one gets the page, which holds nothing, and no answer. The page itself comes by plain
  http, as no one gives a PC in a home network a certificate: somebody who can change what goes through that network
  could change the page on its way. In a network of strangers use the cable. "New code" locks out every phone that was there before.
- **What a page cannot do**: see the phone's gallery or clipboard by itself. Browsers allow that to no page, so by Wi-Fi a photo is
  taken or chosen on the page, and a text is pasted there. New photos come by themselves over the cable.
- **By cable** (setting `workDeskCable`): while a phone is plugged in and lets Windows see its files, what its camera adds to
  `DCIM` or `Screenshots` is copied, read only, up to 300 MB a file. What was there before is left alone. A phone that only
  charges, or is locked, shows nothing.
- What was copied on the PC goes to the phone only if it is a text, was copied while the phone is connected, and its program did not
  mark it as private (password managers do).
- To try it without WuYou: `WUYOU_DATA_DIR` names a folder of its own, `WUYOU_LINK_ADDRESS` the address; type `lan`, a tab, `on`.

## Building and testing

`tools/build.ps1` builds them with cargo (Rust from https://rustup.rs). Alone, from `rust/`:

```powershell
cargo test --workspace
cargo build --release --workspace
```

`tests/desktop-lab` drives the whole program on a real Windows desktop with real input; the workflow `desktop-lab`
runs it and puts pictures and logs in the job's log (`unpack-log.py` takes them out).
