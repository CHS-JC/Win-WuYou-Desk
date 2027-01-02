// What goes into and out of WorkDesk by drag and drop and by the clipboard (shell/work_desk.h).
#pragma once

#include "shell/work_desk.h"

#include <windows.h>
#include <objidl.h>
#include <winrt/base.h>

#include <string>
#include <string_view>
#include <vector>

namespace wuyou {

// What a drag or the clipboard holds, taken over: files by their path, others as their bytes.
struct DeskCargo {
    struct File {
        std::wstring name;
        std::vector<uint8_t> bytes;
    };
    std::vector<std::wstring> paths;
    std::vector<File> files;    // what is no file on a drive: a mail's attachment, a picture from a page
    std::vector<uint8_t> dib;   // a picture without a name
    std::wstring text;
    bool Empty() const { return paths.empty() && files.empty() && dib.empty() && text.empty(); }
};

bool CanTake(IDataObject* data);
DeskCargo Take(IDataObject* data);
// Everything in it goes into the desk; `picture`: the name for a picture without one.
bool Put(WorkDesk& desk, DeskCargo cargo, const std::wstring& picture);

// The clipboard, `owner` a window of the calling thread. False: another program has it open.
bool TakeClipboard(HWND owner, DeskCargo& cargo, bool picture = false); // picture: that first, were there a file of it as well
// An item as a program would copy it: a picture as the picture and its file, a text as text, anything else as its file.
bool CopyToClipboard(HWND owner, const DeskItem& item);
bool CopyTextToClipboard(HWND owner, const std::wstring& text);
// An item to be dragged out: its file, a text as text too.
winrt::com_ptr<IDataObject> DragOf(const DeskItem& item);

// What is known of a picture that has just come into the clipboard.
struct ClipboardTrace {
    std::wstring program; // the file name of the program it is from, empty: Windows does not say
    bool picture = false, files = false, text = false, page = false; // page: a part of a web page or document
    bool shy = false;     // its program asks clipboard watchers to leave it alone (a password manager)
    bool here = false;    // it is not to go to other devices
    bool ours = false;    // WuYou put it there
};
ClipboardTrace LookAtClipboard();
// Whether it is a screenshot: of nothing but a picture, and not from a program that copies pictures of its own (pure).
bool IsScreenshot(const ClipboardTrace& t);

} // namespace wuyou
