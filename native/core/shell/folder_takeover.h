// "Show in folder" of browsers, chat apps and others (filesDefault): they ask the shell for a folder with a file marked
// in it, and Windows opens a window of File Explorer for that itself, past the "open" verb of folders. Such a window is
// taken over: unseen from its first moment, asked which folder and file it was opened for, and closed once the file
// manager shows them. What only Explorer can show (This PC, a phone, the Control Panel, a ZIP file) stays with it, and
// so does every window that was open before.
#pragma once

#include <windows.h>

namespace wuyou {

// On only while the file manager is in use. `notify` is sent `msg`: wParam 1: a window was taken over, 0: one stays
// Explorer's after all and counts as a window from now on.
void SetFolderTakeover(bool on, HWND notify = nullptr, UINT msg = 0);
// Whether `window` is one being looked at or taken over: no window of an app meanwhile. Begins with one not seen before.
bool FolderWindowTaken(HWND window, const wchar_t* cls);

enum class FolderVerdict { Wait, Take, Leave };

// What is known of the window: where it is (once Explorer says so), whether a file is marked in it.
struct FolderLook {
    bool known = false;    // Explorer has said where it is
    bool folder = false;   // an ordinary folder or drive
    bool selected = false; // a file in it is marked
    ULONGLONG ageMs = 0, knownMs = 0; // since it came; since it is known
};

inline constexpr ULONGLONG kFolderPatienceMs = 4000; // for Explorer to say where the window is
inline constexpr ULONGLONG kFolderMarkMs = 500;      // for a mark to come; without one the folder alone was asked for

constexpr FolderVerdict JudgeFolderWindow(const FolderLook& look)
{
    if (!look.known)
        return look.ageMs >= kFolderPatienceMs ? FolderVerdict::Leave : FolderVerdict::Wait;
    if (!look.folder)
        return FolderVerdict::Leave;
    return look.selected || look.knownMs >= kFolderMarkMs ? FolderVerdict::Take : FolderVerdict::Wait;
}

} // namespace wuyou
