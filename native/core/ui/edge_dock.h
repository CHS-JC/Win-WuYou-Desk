// Windows docked at the screen's edge, across from Stage Manager's strip: chats and other narrow windows. Such a
// window is outside the screen and takes no room; it slides in over the others while the pointer rests on that edge,
// stays while it is used, and slides out again.
//
// The apps are chosen in their menu on the bar or in the settings (edgeDockApps); each has one window docked, its
// others stay ordinary ones. Stage Manager leaves a docked window out (EdgeDocked). It carries a mark, so that one left
// outside by a WuYou that ended just then is brought back at the next start.
#pragma once

#include "shell/task_model.h"
#include "ui/edge_dock_rules.h"
#include "ui/stage_glide.h"

#include <windows.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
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
    void SyncDisplays();
    // The bar's click on the one in front: it slides out first, and `release` minimizes it once nothing is seen of it (the
    // keys go to the next window then). False: not a docked window, or not in sight.
    bool Minimize(HWND window, std::function<void()> release);
    void RestoreAll(); // on the screen again, ordinary windows: WuYou ends

    std::function<bool(HMONITOR)> onRight;       // the side they are docked at there
    std::function<RECT(HMONITOR)> freeArea;      // what the bars leave of a screen
    std::function<void(HWND)> taken;             // docked from now on: Stage Manager lets go of it
    std::function<bool()> staged;                // Stage Manager finds a place for one no longer docked
    std::function<void(const std::wstring&)> undocked; // the user dragged this app's window away from the edge

private:
    enum class Way { None, Slide, Cover, Unfold };
    struct Docked {
        HWND window = nullptr;
        std::wstring key;
        RECT before{};     // where it was as an ordinary window
        EdgeDockSize size;
        bool out = false, here = false; // here: among the windows of the last Update
        bool fitted = false, held = false, wasTop = false, leave = false;
        bool sent = false; // away by the user's will though it still has the keys, until another window has them
        Way way = Way::None;
        RECT rest{};       // its frame once it had arrived
        RECT asked{};      // where it was sent, seen
        ULONGLONG since = 0;              // of its way
        ULONGLONG showUntil = 0, frontAt = 0, tuckAt = 0;
        EdgeDockStay stay;
        std::function<void()> release;
    };

    static LRESULT CALLBACK Proc(HWND h, UINT msg, WPARAM w, LPARAM l);
    void Watch();
    void Step(Docked& d, bool called, ULONGLONG now);
    void Arrive(Docked& d, ULONGLONG now);
    void Settle(Docked& d); // the user moved or sized it
    void Go(Docked& d, bool out);
    void Dock(const TaskItem& item, HWND window);
    void Undock(Docked& d, bool leave);
    bool InUse(const Docked& d) const;
    bool PointerOn(const Docked& d, POINT p) const;
    bool OwnPopup(const Docked& d, HWND root) const;
    int Called(HMONITOR monitor, POINT p, std::vector<Docked*>& there, ULONGLONG now);
    RECT Out(const Docked& d) const;
    EdgeDockAway Away(const Docked& d) const;
    HMONITOR Monitor(const Docked& d) const;
    RECT Free(HMONITOR monitor) const;
    void SyncTimer();
    void Load();
    void Save() const;

    HWND host_ = nullptr;
    std::unique_ptr<StageGlide> glide_;
    std::vector<std::wstring> apps_;
    std::vector<std::unique_ptr<Docked>> docked_;
    std::unordered_set<HWND> windows_, refused_;
    std::map<std::wstring, EdgeDockSize> sizes_;
    EdgeDockCall call_;
    HWND front_ = nullptr;
    bool passed_ = false; // Windows gave it the keys, as the window in front went
    UINT timerMs_ = 0;
};

} // namespace wuyou
