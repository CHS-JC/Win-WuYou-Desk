# The Rust programs: files and search

Atrium's core is C++ and its settings app C#. Two parts are Rust programs of their own, in `rust/`, and lie next to
`Atrium.exe` in the package. Each can be deleted: Atrium then falls back to File Explorer, or the start menu finds
apps only.

| Program | Source | What it does | When it runs |
| --- | --- | --- | --- |
| `AtriumFiles.exe` | `rust/explorer` | The file manager: tabs, search while typing, ZIP and 7z, preview | While one of its windows is open |
| `AtriumSearch.exe` | `rust/search` | Knows the name of every file on the PC's own drives | While Atrium runs (`fastSearch`) |

`rust/common` is shared by both. The file manager and `common` are derived from WinRust; what was taken over and what was
left out is in [rust/NOTICE.md](../rust/NOTICE.md). The search was written for Atrium.

## Where they are used

- **Folders** Atrium opens itself (Win+E, the bar, folder stacks, the start menu, "open file location"): in the file
  manager, setting `filesExplorer`. A folder already shown in a window brings that window to the front (`--reuse`).
- **Folders other programs open**: File Explorer, unless `filesDefault` is turned on. Then `open` for `Directory` and `Drive`
  is set under `HKCU\Software\Classes` in volatile keys and named as their default action, for Windows names none. Both
  are deleted when the setting is turned off, when Atrium quits and, should it crash, by its guard process; Windows
  itself drops the keys at sign-out, and the name alone leads to File Explorer. An entry another file manager made is
  left as it is.
- **Files in the start menu**: below the apps, while typing.

## The search

- No service, no administrator rights. It reads the folders as the user does, so it finds what the user may see, and
  follows changes as Windows reports them. Network drives and removable drives are not read; there the file manager
  walks the folder.
- What it knows is kept in `%LOCALAPPDATA%\Atrium\search`, so the next start is quick. The uninstaller deletes it.
- Asked over the pipe `\\.\pipe\atrium-search-<session>`, which only this user may open, and only from this PC. A request is
  the words, then optional lines `limit 50`, `in C:\folder`, `only files` or `only folders`. The answer has a line
  for each hit, `F` or `D` and the path, and ends with `# total names ready` (or `building`).
- By hand: `AtriumSearch.exe --find words`.

## Building and testing

`tools/build.ps1` builds them with cargo (Rust from https://rustup.rs). Alone, from `rust/`:

```powershell
cargo test --workspace
cargo build --release --workspace
```

`tests/desktop-lab` drives the whole program on a real Windows desktop with real input; the workflow `desktop-lab`
runs it and puts pictures and logs in the job's log (`unpack-log.py` takes them out).
