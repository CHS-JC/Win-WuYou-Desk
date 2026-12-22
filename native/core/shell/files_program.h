// AtriumFiles.exe, the file manager beside Atrium.exe (rust/explorer): it opens where Atrium opened File Explorer
// (filesExplorer), and, if asked for, where other programs open a folder (filesDefault). Not there: Explorer as ever.
#pragma once

#include <string>
#include <string_view>

namespace atrium {

void UseFilesProgram(bool on);
// Its path while it is in use and there, else empty.
std::wstring FilesProgram();
bool IsFilesProgram(const std::wstring& exe);
// Windows' own File Explorer, by its app id or its program.
bool IsExplorerKey(std::wstring_view key);

// `target`: a folder, one of Windows' places ("shell:Downloads"), or nothing (This PC). reuse: a window that shows the
// folder already comes to the front instead. False: not in use, or a place only Explorer can show.
bool OpenInFilesProgram(const std::wstring& target = {}, bool reuse = false);
// A file or folder selected in its folder, in the file manager in use.
void ShowItemInFolder(const std::wstring& item);

// Folders and drives opened by other programs and on the desktop (the "open" verb, for this user only). The key is a
// volatile one: Windows forgets it at the next sign-out by itself, even if Atrium never runs again. Another file
// manager's own is left as it is.
void SetFolderVerb(bool on);

} // namespace atrium
