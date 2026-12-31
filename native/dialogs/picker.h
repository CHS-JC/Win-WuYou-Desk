// Asks the file manager (WuYouFiles.exe --pick, rust/explorer/src/pick.rs) for a file and waits as a dialog does.
#pragma once

#include <windows.h>

#include <atomic>
#include <string>
#include <utility>
#include <vector>

namespace wuyou::dialogs {

struct Request {
    HWND owner = nullptr;
    DWORD process = 0; // whose dialog it is: written on the file manager's window (native/core/ui/edge_dock.h)
    bool save = false;
    DWORD options = 0; // FILEOPENDIALOGOPTIONS
    std::wstring title, okLabel, nameLabel, name, extension, folder, defaultFolder;
    std::wstring app; // whose dialog: the file manager opens where this one was last
    std::vector<std::pair<std::wstring, std::wstring>> types; // name, patterns
    UINT type = 0;                                            // 1-based, as the dialog counts
};

struct Reply {
    bool answered = false; // false: no file manager, or it failed. Windows' own dialog then
    bool chosen = false;   // false: cancelled
    std::vector<std::wstring> paths;
    UINT type = 0;
};

// The message exchanged: "key=value" in UTF-8, each ended by a NUL, the last one empty.
std::string Encode(const Request& request);
Reply Decode(const std::string& text);

// The file manager this library was registered with; empty: it is gone.
std::wstring ProgramPath();
// `closing`: set by IFileDialog::Close while the dialog is up.
Reply Ask(const std::wstring& program, const Request& request, const std::atomic<bool>& closing);

} // namespace wuyou::dialogs
