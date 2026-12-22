# Where the code in this folder comes from

`common/` and `explorer/` are derived from **WinRust** (https://github.com/HuhDept/WinRust, commit
`a738dd7fc98dc1a595cc2331d3cba7a2ebfde7f2`), Copyright 2026 Lemxy, used under its licence "MIT OR Apache-2.0"
(texts: `LICENSE-MIT`, `LICENSE-APACHE`).

What was changed in this copy:

- Only the file explorer was taken over. The parts of WinRust that replace the Windows shell (desktop, taskbar, settings
  window, file dialogs, power menu, key remapping, scheduled task) are not in it.
- It reads the registry (what Windows itself shows: file types, the "New" menu, light or dark) and never writes to it.
  Its own data lies in `%LOCALAPPDATA%\Atrium\files`.
- `common/src/style.rs`, `common/src/json.rs`, `common/src/shortcuts.rs` and `explorer/src/folder_menu.rs` are new or
  rewritten; the look follows Atrium and the Windows setting for light and dark apps.

The files of WinRust that this code comes from keep their comments; changes are in this repository's history.
