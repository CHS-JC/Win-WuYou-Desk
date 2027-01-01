<p align="center">
  <img src="assets/wuyou-256.png" alt="WuYou" width="96">
</p>

<h1 align="center">Win-WuYou-Desk</h1>

<p align="center">
  <b>A faster and better-looking Windows desktop.</b><br>
  Work&Flow (windows in groups, neatly side by side), files found as you type, a fast file manager and a taskbar made of glass.
</p>

<p align="center">
  <a href="#install"><b>Install</b></a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="#the-first-five-minutes"><b>First steps</b></a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="#uninstall"><b>Uninstall</b></a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="README.md"><b>Deutsch</b></a>&nbsp;&nbsp;·&nbsp;&nbsp;<a href="README_ZH.md"><b>简体中文</b></a>
</p>

<p align="center">
  <img src="docs/images/readme/hero.jpg" alt="The desktop with WuYou" width="100%">
</p>

The program is called **WuYou**, its files and folders too. Up to version 3.2 they were still named after the project it grew out of; the first start of the new version takes over such an install with all its settings.

## Install

**You need:** Windows 11 (recommended) or Windows 10 version 2004 (build 19041) or later, 64-bit (x64). WuYou needs no administrator rights.

There are two ways. Take way A if there is a ZIP file under [Releases](https://github.com/CHS-JC/Win-WuYou-Desk/releases). If that page is empty, take way B.

If there is only `WuYou-Einrichtung-<version>.zip`, that file does way B for you: download it, **Extract all…**, then double-click **`START.cmd`**. It installs the missing developer tools, builds WuYou and starts it (its messages are in German).

### Way A: the ready-made ZIP file

There is nothing else to install; everything needed is in the ZIP file.

1. Under [Releases](https://github.com/CHS-JC/Win-WuYou-Desk/releases), download `WuYou-<version>-win-x64.zip`. While this repository is private, you have to be signed in to GitHub for that.
2. Right-click the ZIP file › **Extract All…** Choose a folder the program can stay in, for example `C:\Users\<name>\Apps`. Do not start it from inside the ZIP file.
3. Open the extracted folder `WuYou` and start **`WuYou.exe`**.

The new taskbar appears at the bottom. On its first start it takes over the apps you pinned to the Windows taskbar. If Windows shows a warning, see [If Windows blocks the start](#if-windows-blocks-the-start).

### Way B: build it yourself

This needs a few developer tools once, about 10 GB of free space and some patience.

**1. Install the tools.** Open **PowerShell** (Start menu › "PowerShell") and run these lines one after another. Windows asks for administrator rights for Visual Studio.

```powershell
winget install Microsoft.VisualStudio.2022.BuildTools --override "--wait --passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended --add Microsoft.VisualStudio.Component.Windows11SDK.26100"
```

```powershell
winget install Microsoft.DotNet.SDK.10 --version 10.0.403
```

```powershell
winget install Rustlang.Rustup
```

```powershell
winget install Kitware.CMake
```

```powershell
winget install Ninja-build.Ninja
```

| Tool | What for |
| --- | --- |
| Visual Studio Build Tools with C++ and the Windows SDK | taskbar, Work&Flow and animations |
| .NET SDK 10.0.4xx, 10.0.403 or later | settings |
| Rust | file manager, file search, task manager and phone link |
| CMake and Ninja | run the build |

**2. Get the source.** At the top of this page, **Code** › **Download ZIP**, then extract it, preferably to a short path such as `C:\WuYou`.

**3. Build.** Open a **new** PowerShell window so that it knows the new tools. Go to the folder this README is in:

```powershell
cd C:\WuYou\Win-WuYou-Desk-main
```

```powershell
powershell -ExecutionPolicy Bypass -File .\tools\build.ps1 -Ninja -Zip
```

At the end it says `dist ready`. The finished program is in `dist\WuYou`, the ZIP file in `dist`.

**4. Start.** Extract the ZIP file from `dist` as in way A from step 2 on, and start `WuYou.exe`.

## The first five minutes

Open the settings with a **double-click on WuYou's icon** in the notification area, the small icons at the right of the bar. Some features are off at first:

| What you want | Where to turn it on | At first |
| --- | --- | --- |
| **Work&Flow** | Right-click an empty spot of the bar › Work&Flow | off |
| **Genie effect** when minimizing | Settings › Taskbar › Genie effect | off |
| **Windows key** opens WuYou's Start menu | Settings › System › Win key opens Start menu | off |
| **Menu bar** at the top of the screen | Settings › Menu bar | off |
| **Spotlight**: find apps, files and settings with **Alt+Space** | Settings › Spotlight | on |
| **WorkDesk**: a place for now, and the way to your phone | Settings › WorkDesk | on |
| **File search** in the Start menu and Spotlight | Settings › Rust tools › Find files at once | on |
| **WuYou's file manager** on Win+E | Settings › Rust tools › Open folders in WuYou's file manager | on |
| **WuYou's task manager** on Ctrl+Shift+Esc | Settings › Rust tools › Use WuYou's task manager | on |
| **“Show in folder”** and folders from other programs in WuYou's file manager | Settings › Rust tools › Folders from other programs too | off |

Not sure where something is? Type it into **Search settings** (**Ctrl+F**), such as “startup” or “design style”.

The page **Rust tools** says what each of these tools does and how much memory it takes right now. It is also where you choose what becomes of Windows Explorer, see [Less memory for Explorer](#less-memory-for-explorer).

WuYou speaks English, German, Chinese, Russian and Turkish. The taskbar, the menus, the file manager and the task manager follow the language of Windows. The settings window may have another one: Settings › System › Interface language.

## How to use it

### Work&Flow

<p align="center">
  <img src="docs/images/readme/stage.jpg" alt="Three windows side by side, the others as tilted cards at the left edge" width="100%">
</p>

The window you work with is in the middle. All others wait as small cards at the edge.

- **Switch:** click a card. The window you see on it comes. Every app has only one card, however many windows it has; two small dots below the icon mean that there are several. A window you have put together with other apps is on that group's own card.
- **Pick a window:** click the icon below a card and all windows of that app spread out side by side, each with its picture and title. Click the one you want, or drag it straight out: to the middle, and it lines up beside the windows there; onto another card, and it belongs to that group. With the keyboard: arrow keys and Enter; Esc closes.
- **Make a group:** drag a card to the middle, or a window onto a card. Shift-clicking a card works too. The windows line up side by side; they overlap only where there is no room for all. While you drag, the rest steps back: the place the window will get has a blue border, and an icon in each of the other places shows which app moves there. A card shows up to four of its windows; all of them come.
- **Move one window:** under a group's card, each app has its icon. Drag the icon onto another card, and the window belongs to that group; to the middle, and it joins the windows there; to a free spot beside the cards, and it gets a card of its own.
- **Resize:** make one window of the group larger or smaller and the others adapt at once. If that leaves room beside a window, it grows into it by itself as you let go. Close one and the rest fill the space.
- **Set the pace:** Settings › Work&Flow has one speed for windows coming in and one for windows going to the side.
- **Content in real time:** As a window grows or shrinks, its content is laid out for the new size while it is still on its way, not only at the end. If it also comes to another place, it moves there first and then opens up. This needs Windows 11. You can turn it off under Settings › Work&Flow.
- **Break the group up for a moment:** **Ctrl+Alt+G**. Pressed again, it comes back.
- **Close a card's windows:** point at the card and click the cross.

The taskbar stays where it is, as on the Mac: maximized windows end before it and keep a little distance from the left, right and top edges, too, so that they seem to float. When you want the whole screen for one window, click the button with the two arrows at the right of the bar (or right-click the bar › **Hide the taskbar for a full-size window**). Everything then reaches to the edges, and the windows of a group grow along. Point at the edge of the screen and the bar comes back; a second click on the button keeps it there, and the windows make room for it again. Videos and other full-screen apps (F11) get the screen without a click.

While Work&Flow is on, Windows does not split the screen itself: the bar at the top edge and snapping at the sides (with Win+arrow keys, too) are off, so that they do not get in your way while you drag. When you turn Work&Flow off or quit WuYou, whatever is set in Windows holds again. One exception: while a maximized window is in sight, Windows does react to Win+arrow keys, as you could not drag that window down by its title otherwise.

**Turning it on or off** always begins with an empty desktop: turn Work&Flow on, and all windows wait as cards at the edge. Turn it off, and all are minimized to the taskbar; from there they come back in their own size. Windows that were in a group come back in the middle of the screen, all others in their old place. When you quit WuYou, all windows are right back where they were.

### Chats at the screen's edge

For narrow windows such as WeChat or WhatsApp: drag the window with the mouse to the edge across from Work&Flow's cards. As you come near, WuYou shows you the place; let go, and the window is docked. It then waits outside the screen and takes no room.

- **Bring it in:** let the pointer rest on that edge for a moment, or click the app on the bar. You can also drag a file to the edge and drop it on the chat.
- **Away:** it stays while you use it and goes when you work elsewhere. When you attach a file, it also stays as long as the file dialog is open.
- **Resize:** drag its frame; WuYou remembers the size.
- **Undock:** drag the window away from the edge by its title bar. Point at the title bar and a note beside it says so; while you drag, it shows from where on letting go is enough. In the middle of the screen the window grows to its old size. Let go in the left or right third, and it takes a place beside the windows that are there; the note tells you beforehand which it will be.
- **Switch between several:** beside the window are the icons of all docked apps. Click one, or turn the wheel over them.
- **Without dragging:** right-click the app on the bar › **Dock at the Screen's Edge**. Click it again to undock.

With several docked apps, the one used last comes at the edge. Close a docked app with **X** and it is no longer docked, even if the app keeps running in the background: opened again, it is an ordinary window of its own size. The same goes for sets in Work&Flow. There is nothing to set up.

Docking is part of Work&Flow: turn it off, and docked windows become ordinary windows and wait on the taskbar like all others. Turn it on again, and those still open are docked again.

On the taskbar, docked apps have a place of their own: Start and Launchpad, then Work&Flow's apps, then the docked ones, then the rest, with a soft line between them. The line after Start and search is there without Work&Flow, too. When Work&Flow changes sides, the two groups swap places.

If you do not need Launchpad: right-click its icon › **Hide Launchpad**. Settings › Taskbar brings it back.

### WorkDesk: put down for now, share with the phone

WorkDesk is the tray symbol on the right of the bar. It holds what you need only for the moment. After a restart of Windows it is empty.

- **Put something there:** drag files, pictures or text onto the symbol. Your originals stay where they are; WorkDesk holds a copy. What you have just copied goes there with **Ctrl+V**. Screenshots come by themselves.
- **Use it:** a click on an item copies it, **Ctrl+V** pastes it into the next program. Or drag it straight there.
- **Only there:** under Settings › WorkDesk you can choose that screenshots do not stay in the folder “Screenshots” as well.

**Phone by Wi-Fi**, without an app and with any make: click the phone symbol in WorkDesk and scan the code with the phone's camera. A page opens that your PC itself serves. If Windows asks the first time, allow **WuYouLink** on private networks.

- Photos and files are sent with the page's buttons, a text by pasting it there. The PC shows a notification at once; a text is in the clipboard already, for a photo a click on the notification is enough.
- A text you copy on the PC appears on the phone's page. What password managers mark as private stays on the PC.
- By itself, without a tap, no web page can read a phone's gallery or clipboard. No phone allows that.

**Phone by cable:** while it is plugged in, unlocked and shares its files (Android: “File transfer”, iPhone: “Trust”), each new photo comes to WorkDesk by itself, with a notification. Older photos are left alone.

The part of WuYou that talks to the phone runs only while one is connected or being connected. Everything goes straight from device to device and is encrypted. In networks of strangers, such as a café's, use the cable all the same; why, is in [docs/RUST.md](docs/RUST.md#the-phone-link).

### Find and open files

- **Search:** press **Alt+Space** for Spotlight, or open WuYou's Start menu and just type. Below the apps, matching files from all built-in drives appear. After the first start, WuYou needs a while to learn all file names.
- **File manager:** **Win+E** opens it. It has tabs, searches as you type and opens ZIP and 7z.
- **Back to File Explorer:** Windows' File Explorer stays installed and unchanged. The switch in the table above gives Win+E back to it.

The search stays on your PC; the file names never leave it.

### Performance and battery

WuYou draws with the graphics card your screen is connected to; on most laptops that is the frugal built-in one. Under **System** › **Effects and power use** you choose:

| Level | What it does |
| --- | --- |
| **Economical** | The same animations at about 60 frames a second, fewer window pictures in memory. |
| **Balanced** (chosen at first) | Full frame rate while plugged in, economical on battery and with the energy saver. |
| **Best effects** | Always the full frame rate and full sharpness. |

Next to it you see how much memory and processor WuYou takes right now.

### Less memory for Explorer

Windows Explorer runs even when no folder is open, because it draws the desktop and Windows' notifications. Settings › Rust tools › Windows Explorer gives you three choices:

| Choice | Effect |
| --- | --- |
| **As usual** | Explorer runs as always. |
| **Saves memory** (chosen at first) | It keeps running but gives back the memory it does not need each time you pause. Everything works as before. |
| **Closed** (experimental) | WuYou ends it and does its work: the desktop with its icons and wallpaper, Store apps, screenshots and its shortcuts. Meanwhile there are no Windows notifications, no volume and network flyouts, no clipboard history (Win+V) and no Snap layouts. |

With **Closed**, WuYou asks the first time and after each Windows update whether everything works. If you do not answer, Explorer is back after 30 seconds. It also comes back when you choose another option and when WuYou quits, crashes or hangs, at the latest when you next sign in. With "Pause WuYou during games" on (Settings › System) it is also back for as long as a game runs, with Windows' own taskbar.

### Taskbar and desktop

- Point at an app to see its windows as previews. A right-click shows recent files and more commands.
- **Alt+Tab** and **Win+Tab** open views of their own with live pictures of the windows.
- Click the ring at the right for Wi-Fi, Bluetooth, volume, the weather and each display's brightness.
- **Touch:** a tap and a long press act as a left and a right click. Swipe inward from the bar for the Start menu, outward for the notifications.
- Add widgets with a right-click on the bar: **Add Widgets…**

## What WuYou changes in Windows

WuYou replaces no system files, does not reach into other programs and installs no services. It changes things for your user account only, and each of them can be undone:

| Change | When it goes away |
| --- | --- |
| Windows' taskbar is hidden | as soon as you quit WuYou |
| System banners for notifications are silenced | as soon as you quit WuYou |
| Starts with Windows (can be turned off) | when turned off or uninstalled |
| Entry in the Start menu and in the list of installed apps | when uninstalled |
| Folders from other programs open in WuYou (only if you turn it on) | when turned off, on quitting or signing out |
| Windows Explorer is closed (only if you choose **Closed**) | as soon as you change it back or quit WuYou |
| Open and save dialogs of other programs come from WuYou (can be turned off) | when turned off, on quitting or signing out |
| Snapping windows at the screen's edges is off | as soon as you turn Work&Flow off or quit WuYou |
| Windows' own three- and four-finger swipes are off (only with WuYou's touchpad gestures) | when turned off or on quitting |
| Laptops with two graphics cards: Windows remembers the power-saving one for `WuYou.exe` | when put back or uninstalled |
| Firewall rule for `WuYouLink.exe` (made by Windows if you agree when connecting a phone) | by hand in Windows' firewall; without the program it does nothing |

Settings, the file index and WorkDesk are in `%LOCALAPPDATA%\WuYou`.

### Back to plain Windows

One click makes Windows what it was before WuYou: **Settings › System › Back to plain Windows › Put back**. If the settings no longer open, double-click `RestoreWindows.cmd` in WuYou's folder.

WuYou then quits (even if it hangs), undoes everything in the table except the entries in the Start menu and the list of apps, and no longer starts with Windows. This works after a crash, too. Your windows stay open and your settings are kept: start WuYou again and all is as before.

What you have set in Windows itself through WuYou, such as dark mode, night light or a wallpaper, stays. Those are your settings, and Windows lets you change them at any time. Hidden desktop icons and the energy saver from the control center are put back.

**Quit:** right-click an empty spot of the bar or WuYou's icon › **Quit WuYou**. Windows' own taskbar is then back.

## Update

WuYou looks for new versions under [Releases](https://github.com/CHS-JC/Win-WuYou-Desk/releases) by itself. That works only while this repository is public. While it is private, update by hand:

1. Quit WuYou.
2. Extract the new ZIP file to a new, empty folder.
3. Start `WuYou.exe` there. Your settings are kept.
4. Delete the old folder.

## Uninstall

Open **Windows Settings › Apps › Installed apps › WuYou › Uninstall** and confirm.

First, everything WuYou has changed in Windows is put back (see [Back to plain Windows](#back-to-plain-windows)). Then the program, the start with Windows, all of WuYou's registry entries and the file index are removed. Your settings stay for a later installation, unless you tick **Delete my settings too** as you confirm.

## Troubleshooting

### If Windows blocks the start

WuYou is not digitally signed, so Windows does not know its files. Only start a file that came from this repository or that you built yourself.

- **"Windows protected your PC":** **More info** › **Run anyway**.
- **"An Application Control policy has blocked this file":** this is Smart App Control or a policy of your company. Smart App Control can be turned off under Windows Security › App & browser control. On some versions of Windows, only reinstalling Windows turns it back on, so think it over first.

### Other cases

| Problem | What to do |
| --- | --- |
| Windows' taskbar is missing although WuYou no longer runs | Double-click `RestoreWindows.cmd` in WuYou's folder. If that does not help, restart "Windows Explorer" in Task Manager. |
| WuYou is missing in remote control or screen recordings | Turn on Settings › System › Remote control compatibility |
| `build.ps1` says `Rust is missing` or cannot find `cmake` | Close PowerShell, open it again and restart the build |
| `build.ps1` says `dist/WuYou is in use` | WuYou is running from the `dist` folder. Quit it first, then build. |
| Something else | [Open an issue](https://github.com/CHS-JC/Win-WuYou-Desk/issues) and describe what happened. The file `%LOCALAPPDATA%\WuYou\logs\core.log` helps. Look through it first in case it holds anything private. |

## Known limits

- Not checked enough yet: several displays, HDR, high refresh rates and sleep.
- WorkDesk with a phone on the cable has not been checked with real devices yet.
- Network drives and USB sticks are not in the file index. There the file manager searches the open folder directly.
- When a program minimizes itself, Windows' own animation may show through for a moment under the genie effect.
- On laptops with two graphics cards, WuYou has to be restarted once after its first start.

## For developers

The core is C++20 (Win32, Direct3D 11, DirectComposition), the settings are C# with WinUI 3, the file manager, the file search, the task manager and the phone link are Rust.

- [CONTRIBUTING.md](CONTRIBUTING.md): structure, rules and tests
- [docs/RUST.md](docs/RUST.md): file manager and search
- [docs/DESIGN.md](docs/DESIGN.md): design
- [SECURITY.md](SECURITY.md): reporting security problems

## Origin and licence

Licence: [MIT](LICENSE).

- It is based on [Atrium Desktop](https://github.com/wynter-yaxley/atrium-desktop) (MIT), as of 3.3.0.
- The file manager and the task manager come from [WinRust](https://github.com/HuhDept/WinRust) (MIT / Apache-2.0). What was taken over and changed is in [rust/NOTICE.md](rust/NOTICE.md).
- [CueStage](https://github.com/XXLDinosaur/CueStage-releases) was an inspiration for Work&Flow. None of its code is included.

WuYou is not affiliated with Apple or Microsoft. <sub>The pictures are drawn to show what WuYou looks like; icons and contents in them are made up.</sub>
