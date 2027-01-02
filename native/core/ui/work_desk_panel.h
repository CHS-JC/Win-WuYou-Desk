// WorkDesk's panel (shell/work_desk.h), opened from its entry on the bar: what lies there as pictures, texts and files.
// A click copies one, a double click opens it, dragging takes a copy out, the cross deletes it (until the next one goes it
// can be brought back). Whatever is dragged onto the panel or its entry is put there; while something is dragged over the
// entry the panel opens by itself. The pin keeps it open while other windows are used. Above the list the phone's card:
// the code to scan, or the phone that is connected.
#pragma once

#include "motion.h"
#include "shell/work_desk.h"
#include "ui/list_scroll.h"
#include "ui/surface.h"
#include "ui/work_desk_layout.h"

#include <windows.h>
#include <objidl.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace wuyou {

class GlassMenu;

struct DeskPhoneView {
    DeskPhone stage = DeskPhone::Off;
    std::wstring name;         // the phone's, or what went wrong
    bool away = false;         // its screen is off; by cable: it is locked
    int modules = 0;           // the code's side; 0: none yet
    std::vector<uint8_t> code; // modules * modules, 1: dark
    bool operator==(const DeskPhoneView&) const = default;
};

class WorkDeskPanel {
public:
    explicit WorkDeskPanel(HINSTANCE instance);
    ~WorkDeskPanel();
    WorkDeskPanel(const WorkDeskPanel&) = delete;
    WorkDeskPanel& operator=(const WorkDeskPanel&) = delete;

    // entry: WorkDesk's on the bar (screen px); bar: the bar's glass. dragging: opened by something held over the entry, so
    // without taking the keyboard from the window it comes from; it closes again when nothing is put there.
    void Open(RECT entry, RECT bar, bool dragging = false);
    void Close();
    bool Visible() const { return surface_.Visible(); }
    bool Pinned() const { return pinned_; }
    ULONGLONG LastClosed() const { return lastClosed_; }
    void Show(std::vector<DeskItem> items, int coming, bool canUndo);
    void Show(DeskPhoneView phone);
    void Copied(const std::wstring& path); // it is in the clipboard now
    void SetRadius(float dip) { radius_ = dip, surface_.SetRadius(dip); }

    std::function<void(const DeskItem&)> onCopy, onOpen, onRemove, onShowFile;
    std::function<void()> onPaste, onClear, onUndo;
    std::function<void(bool on)> onPhone;
    std::function<void()> onNewCode; // the code on show, and every one before, is no longer good
    std::function<void(IDataObject*)> onDrop;
    std::function<void()> onClosed;
    GlassMenu* menu = nullptr;

private:
    struct Tile {
        float x = 0, y = 0, alpha = 0;
        bool placed = false;
    };
    enum Id { kNone = -1, kPhone = -2, kPaste = -3, kPin = -4, kClear = -5, kUndo = -6, kPhoneEnd = -7, kNewCode = -8, kCross = 10000 };
    void Place(bool show, bool activate);
    DeskLayout Layout() const { return LayDesk(items_.size(), phone_.stage, undo_, room_); }
    void Paint(Canvas& c);
    void PaintHead(Canvas& c);
    void PaintPhone(Canvas& c, const D2D1_RECT_F& r);
    void PaintItems(Canvas& c, const DeskLayout& l);
    void PaintTile(Canvas& c, const DeskItem& item, int i, const D2D1_RECT_F& r);
    void Button(Canvas& c, const D2D1_RECT_F& r, const wchar_t* glyph, int id, bool on = false);
    void TextButton(Canvas& c, const D2D1_RECT_F& r, const std::wstring& text, int id);
    float Hover(Canvas& c, int id, bool on);
    bool Message(UINT m, WPARAM w, LPARAM l, LRESULT& result);
    bool Key(WPARAM key);
    void Click(int id);
    void Menu(int i, POINT screen);
    void Drag(int i);
    void DragOver(bool on);
    int HitAt(POINT pt) const;
    void Linger(); // opened for a drag: closed once nobody is at it any more

    Surface surface_;
    winrt::com_ptr<IDropTarget> drop_;
    std::vector<DeskItem> items_;
    std::map<std::wstring, Tile> tiles_;
    std::map<std::wstring, const void*> drawn_; // which picture of an item the surface has under its name
    DeskPhoneView phone_;
    ListScroll scroll_;
    RECT entry_{}, bar_{};
    float room_ = 600, radius_ = 24;
    int coming_ = 0;
    bool undo_ = false, pinned_ = false, over_ = false, dragging_ = false, byDrag_ = false, tracking_ = false;
    int hover_ = kNone, pressed_ = kNone, sel_ = kNone;
    POINT down_{};
    std::wstring copied_, clicked_;
    double copiedMs_ = 0, lastPaint_ = 0;
    ULONGLONG lastClosed_ = 0, clickedAt_ = 0, seenAt_ = 0;
    std::map<int, motion::Follow> hoverAnim_;
};

} // namespace wuyou
