// Windows docked at the screen's edge, across from Work&Flow's strip: chats and other narrow windows. Such a
// window is outside the screen and takes no room; it slides in over the others while the pointer rests on that edge,
// stays while it is used, and slides out again.
//
// A window is docked by dragging it to that edge (a hint shows as it comes near, ui/edge_dock_hint.h), or in its app's
// menu on the bar, and stays docked until it is closed (EdgeDockGone): its app has no window any more, or has hidden it in
// the tray. Nothing is kept of it then. Opened again, it is an ordinary window, as large as it was before it was docked.
// edgeDockApps are the apps with a docked window now; WuYou started anew docks those windows again that have been up all
// the while (they carry a mark, kStays), not one that has been opened since.
//
// Each app has one window docked, its others stay ordinary ones. Several docked at one edge take turns there: the one used
// last comes, and the icons of all of them beside it bring another one (ui/edge_dock_tabs.h). Work&Flow leaves a docked
// window out (EdgeDocked: another mark, by which one left outside by a WuYou that ended just then is brought back).
//
// Docking is part of Work&Flow: with that turned off nothing is docked (Pause).
#pragma once

#include "shell/task_model.h"
#include "ui/dock_pace.h"
#include "ui/dock_slide.h"
#include "ui/edge_dock_handle.h"
#include "ui/edge_dock_hint.h"
#include "ui/edge_dock_rules.h"
#include "ui/edge_dock_tabs.h"
#include "ui/stage_glide.h"

#include <windows.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace wuyou {

bool EdgeDocked(HWND window); // docked now, by its mark

class EdgeDock {
public:
    explicit EdgeDock(HINSTANCE instance);
    ~EdgeDock();
    EdgeDock(const EdgeDock&) = delete;
    EdgeDock& operator=(const EdgeDock&) = delete;

    bool SetApps(std::vector<std::wstring> apps); // true: others than before (Update is to follow)
    void Update(const std::vector<TaskItem>& items);
    // On: those docked are ordinary windows, minimized, until it is off again; then the ones still there are docked with the
    // next Update, straight at the edge. True: it changed.
    bool Pause(bool on);
    void SyncDisplays();
    void Foreground(); // another window is in front: seen at once, not on the next watch
    // The bar's click on the one in front: it slides out first, and `release` minimizes it once nothing is seen of it (the
    // keys go to the next window then). False: not a docked window, or not in sight.
    bool Minimize(HWND window, std::function<void()> release);
    // Where it is docked, and where it goes from there. False: not one, or it does not slide.
    bool AwayOf(HWND window, RECT& docked, RECT& away) const;
    // Its own minimize button: its picture goes over the edge, `release` lets the app minimize it under that. False: at once.
    bool CoverMinimize(HWND window, std::function<void()> release);
    // It was minimized with no word of it before (the keyboard, a button its app draws itself): what it looked like goes over the
    // edge all the same, at once.
    void WentDown(HWND window);
    // The bar's click on one that is away: it slides in from its edge, in the place of the one that is out there, and `raise`
    // gives it the keys. False: not a docked window.
    bool Call(HWND window, const std::function<void()>& raise);
    // Those the user dragged away from the edge get as large as they were, once Work&Flow knows of them (its Update).
    void Grow();
    // Any window, by the keys: it glides to `frame`.
    bool Glide(HWND window, const RECT& frame);
    // The user takes hold of an ordinary window (start) and lets go of it. True: let go at the edge, it is docked now.
    bool Drag(HWND window, bool start);
    bool Taking(HWND window) const { return drag_.window == window && drag_.pull == EdgeDockPull::In; } // were it let go now
    void RestoreAll(); // on the screen again, ordinary windows: WuYou ends

    std::function<bool(HMONITOR)> onRight;       // the side they are docked at there
    std::function<RECT(HMONITOR)> freeArea;      // what the bars leave of a screen
    std::function<RECT(HWND)> taken;             // docked from now on: Work&Flow lets go of it. Its own place, had a set given it another
    std::function<void(HWND, std::function<void()> minimize)> bringDown; // paused: one in sight goes into the taskbar
    std::function<bool()> staged;                // Work&Flow finds a place for one no longer docked
    std::function<IconImage(const std::wstring& key, int px)> icon; // an app's
    std::function<void(HWND)> focus;             // gives a window of an app the keys
    // From maximized Work&Flow draws its way: as narrow as it is docked (`docked`), then over the edge to `away`. The
    // window goes there unseen; or minimizes itself, once `release` lets it. False: it cannot (StageManager::SlideAway).
    std::function<bool(HWND, const RECT& docked, const RECT& away, std::function<void()>& release)> slideAway;
    // The same for one that is minimized already, seen at `from` until then. False: there is no picture of it.
    std::function<bool(HWND, const RECT& from, const RECT& docked, const RECT& away)> slideGone;
    std::function<void(HWND)> arrived;           // it is out and stands, and again every few seconds: a picture of it is to be there
    std::function<bool(HWND)> sliding;           // its picture is on its way there, or over it as it changes its size
    std::function<RECT(HWND)> stopAway;          // it is called back: where it is seen, or empty
    std::function<void(const std::wstring&)> undocked; // the user dragged this app's window away from the edge, or closed it
    std::function<bool(HWND, const RECT&)> grow; // Work&Flow lets it grow to that frame; false: it is none of its windows
    // One dragged away with the pointer at `at`: Work&Flow shows the place it would have beside the windows on the stage
    // (null: nowhere now). False: it would have none. And let go there it gets it, as it is undocked.
    std::function<bool(HWND, POINT at)> welcome;
    std::function<void(HWND, POINT at)> join;
    std::function<void(const std::wstring&)> dock;     // or one to it: its app is to be remembered, and Update to follow

private:
    enum class Way { None, Slide, Cover, Unfold, Away }; // Away: slideAway
    struct Docked {
        HWND window = nullptr;
        std::wstring key;
        RECT before{};     // where it was as an ordinary window
        std::optional<RECT> border; // its invisible one, as it was seen
        POINT at{};        // a point of the screen it is docked at
        RECT from{};       // where it was let go at the edge: its first way starts there
        EdgeDockSize size;
        bool out = false, here = false; // here: among the windows of the last Update
        bool closed = false; // forgotten: it goes with the next Update
        bool hidden = false; // it was, for a moment: it is put back at its edge
        ULONGLONG unseenAt = 0; // its app hides it since
        bool fitted = false, held = false, wasTop = false, leave = false;
        bool sent = false; // away by the user's will though it still has the keys, until another window has them
        bool keys = false; // it is to have them once it is up again
        Way way = Way::None;
        RECT rest{};       // its frame once it had arrived
        RECT asked{};      // where it was sent, seen
        ULONGLONG since = 0;              // of its way
        ULONGLONG usedAt = 0;             // it came
        ULONGLONG picturedAt = 0;         // arrived
        ULONGLONG showUntil = 0, frontAt = 0, tuckAt = 0;
        EdgeDockStay stay;
        HWND dialog = nullptr; // one of its app's that is a window by itself (DialogOf)
        bool asks = false;     // a dialog of its is open
        HWND over = nullptr;   // a window its app opened out of it (TendOver)
        std::function<void()> release;
    };

    struct Dragged {
        HWND window = nullptr;
        std::wstring key;
        RECT before{}, at{}; // where it was, and is
        POINT pointer{};
        EdgeDockPull pull = EdgeDockPull::None;
        ULONGLONG since = 0; // pull
        bool seam = false;
    };

    static LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM w, LPARAM l);
    void Watch();
    void Step(Docked& d, bool called, ULONGLONG now);
    void Arrive(Docked& d, ULONGLONG now);
    void Settle(Docked& d); // the user moved or sized it
    void Go(Docked& d, bool out);
    void Dock(const TaskItem& item, HWND window);
    void StepDrag(ULONGLONG now);
    void DockDragged();
    void Undock(Docked& d, bool leave, bool pause = false);
    void GoBack(Docked& d); // to where it was, over the others or, from outside, under the one in front
    void TendBack();
    void Forget(const std::wstring& key);
    void TendClosed(ULONGLONG now);
    void TendOpened(HWND window, const std::wstring& key);
    bool InUse(const Docked& d) const;
    bool PointerOn(const Docked& d, POINT p) const;
    bool OwnPopup(const Docked& d, HWND root) const;
    bool DialogOf(const Docked& d, HWND root) const;
    void TendDialog(Docked& d, ULONGLONG now);
    void TendOver(Docked& d, ULONGLONG now);
    void Switch(HWND to);
    void SyncTabs(POINT p, ULONGLONG now);
    void LetGo();
    void LookAtKeys(ULONGLONG now);
    void KeepPace(ULONGLONG now);
    bool Sliding(HWND window) const { return sliding && sliding(window); }
    void SyncHandle(POINT p, ULONGLONG now);
    float Leaves(const Docked& d, const RECT& is) const; // EdgeDockLeaves
    bool Shares(const Docked& d) const; // another one is docked at the same edge: their icons are beside it
    RECT Seen(const Docked& d) const;   // its frame as it is on the screen, or will be once it has arrived
    bool Lost(const Docked& d, ULONGLONG now) const; // out, but not to be seen
    int Called(HMONITOR monitor, POINT p, std::vector<Docked*>& there, ULONGLONG now);
    RECT Out(const Docked& d) const;
    EdgeDockAway Away(const Docked& d) const;
    HMONITOR Monitor(const Docked& d) const;
    RECT Free(HMONITOR monitor) const;
    void SyncTimer();
    void Load();
    void Save() const;

    HWND host_ = nullptr;
    HINSTANCE instance_ = nullptr;
    std::unique_ptr<StageGlide> glide_;
    std::unique_ptr<DockSlide> slide_;
    std::unique_ptr<EdgeDockHint> hint_;
    std::unique_ptr<EdgeDockTabs> tabs_;
    std::unique_ptr<EdgeDockHandle> handle_;
    ULONGLONG titleSince_ = 0, titleSeen_ = 0; // the pointer on the title bar of the one that is out
    bool pulledFar_ = false, slot_ = false, joins_ = false; // of the one being dragged: it was undocked, had it been let go; its place is shown
    struct Freed {
        HWND window = nullptr;
        RECT to{};
    };
    std::vector<Freed> freed_;
    std::vector<Freed> back_; // no longer docked, on their way to where they were
    bool paused_ = false, tidy_ = false; // tidy_: docked anew, at once away
    void SendDown(Docked& d);
    std::vector<std::pair<HWND, ULONGLONG>> downs_; // minimized unseen since: their own animations are back on once they are
    HWND tabHeld_ = nullptr; // something is dragged onto this tab
    ULONGLONG tabSince_ = 0;
    Dragged drag_, wanted_; // wanted_: let go at the edge, docked with the next Update
    std::vector<std::wstring> apps_;
    std::vector<std::wstring> asked_;    // of those: the user has just docked it, with whichever window it has
    std::vector<std::wstring> forgotten_; // their window was closed: to be told (WM_LEFT)
    bool told_ = false, looked_ = false; // the apps have been told once: those of the settings, as WuYou starts; and the windows
    std::vector<std::unique_ptr<Docked>> docked_;
    std::unordered_map<HWND, std::wstring> windows_; // the ordinary windows of all apps, and whose they are
    std::unordered_map<HWND, ULONGLONG> fresh_; // of those, the ones just opened, and when
    std::unordered_set<HWND> refused_; // ordinary windows of docked apps
    std::map<std::wstring, EdgeDockKept> kept_;
    EdgeDockCall call_;
    ULONGLONG restSince_ = 0; // the pointer at the edge, and none came: why not is said once (core.log)
    bool restNoted_ = false;
    HWND front_ = nullptr;
    struct Keys { // who has them, and had them before (never "no one", as it is for a moment between two)
        HWND window = nullptr;
        DWORD pid = 0;
        bool ordinary = false, switcher = false;
    };
    Keys now_, before_;
    HWND last_ = nullptr;     // the last ordinary window that had them, not a docked one
    ULONGLONG wentAt_ = 0;    // a window that had them went
    ULONGLONG givenAt_ = 0;   // the desktop was to have them
    bool passed_ = false;     // the docked one that has them, away, was not called for (EdgeDockPassed)
    std::unique_ptr<DockPace> pace_;
    UINT timerMs_ = 0;
};

} // namespace wuyou
