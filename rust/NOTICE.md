# Where the code in this folder comes from

`common/`, `explorer/` and `taskmanager/` are derived from **WinRust** (https://github.com/HuhDept/WinRust, commit
`a738dd7fc98dc1a595cc2331d3cba7a2ebfde7f2`), Copyright 2026 Lemxy, used under its licence "MIT OR Apache-2.0"
(texts: `LICENSE-MIT`, `LICENSE-APACHE`).

What was changed in this copy:

- Only the file explorer with its desktop and the task manager were taken over. The other parts of WinRust that replace the
  Windows shell (taskbar, settings window, file dialogs, power menu, key remapping, scheduled task) are not in it.
- The desktop is shown only while WuYou has Windows Explorer closed (`explorerMode` off), goes with the WuYou that started it
  and takes over the arrangement of Explorer's icons. Its layout history, tray, clock and "This PC" are left out.
- `explorer/src/snip.rs` takes screenshots meanwhile; it follows WinRust's `shot.rs` and `snip.rs`, without the editor, the upload and
  the other formats.
- It reads the registry (what Windows itself shows: file types, the "New" menu, light or dark) and never writes to it.
  Its own data lies in `%LOCALAPPDATA%\WuYou\files`.
- The task manager keeps its data in `%LOCALAPPDATA%\WuYou\tasks`. It writes to the registry only where the user turns a
  startup app on or off, in the place Windows' own Task Manager uses (`StartupApproved`), and it never installs itself in place
  of Windows' Task Manager.
- `common/src/style.rs`, `common/src/json.rs`, `common/src/shortcuts.rs` and `explorer/src/folder_menu.rs` are new or
  rewritten; the look follows WuYou and the Windows setting for light and dark apps.

`search/` and `link/` were written for WuYou.

The files of WinRust that this code comes from keep their comments; changes are in this repository's history.
