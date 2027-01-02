// Work&Flow, after macOS's: the window in front stays on the stage, the others wait in a strip at the side of the screen,
// on cards standing at an angle in perspective, with their shadows and their apps' icons, nothing behind them. Each app is
// there once: its windows share a card, unless the user has put them together with another app's (ui/stage_sets.h). A click
// on a card brings the window seen on it, with its set; a click on the icon spreads the app's windows side by side
// (ui/stage_fan.h), to click one or to drag it out. Shift and a click, or
// the card dragged out onto the stage, brings it onto the stage beside the windows there. A window dragged onto a
// card joins its set (they come back together); dragged onto the strip anywhere else, it leaves the stage's set and waits on a
// card of its own. Activating a window any other way (the bar, Alt+Tab, a notification) changes the stage too.
//
// Waiting windows are minimized without activation: Windows' own state, so nothing is lost if
// WuYou goes away. A minimized window has no picture, so one is taken just before
// (ui/window_snapshot.h). The window then goes at once (its own minimize animation turned off) and
// its picture flies from where it was into its place in the strip; picked there, the picture flies
// back and the window comes up under it as it lands. Which windows WuYou put away is kept in %LOCALAPPDATA%\WuYou\stage.json,
// so that a restart picks them up again; turning Work&Flow off or quitting WuYou brings them
// all back.
//
// Windows brought together (Shift and a click, a card or a window dragged) are laid out beside each other
// (stageArrange; ui/stage_arrange.h, stage_tiles.cpp), and go back to the size they had once they are alone again.
//
// Only the selected desktop display is managed. Always shown, a window taking the stage over the
// strip's place moves beside it (so that the strip stays out; stageAvoid off, it stays where it is); the strip steps aside while a window
// covers its place anyway (maximized, or put there), and comes out over it while the pointer rests on
// that edge. Auto-hidden, it only comes out that way.
#pragma once

#include "bar_edge.h"
#include "motion.h"
#include "shell/task_model.h"
#include "shell/window_border.h"
#include "ui/stage_arrange.h"
#include "ui/stage_displays.h"
#include "ui/dock_pace.h"
#include "ui/live_window.h"
#include "ui/stage_catch.h"
#include "ui/stage_fan.h"
#include "ui/stage_glide.h"
#include "ui/stage_merge.h"
#include "ui/stage_motion.h"
#include "ui/stage_scroll.h"
#include "ui/stage_open.h"
#include "ui/stage_peek.h"
#include "ui/stage_watch.h"
#include "ui/stage_way.h"
#include "stage_excluded.h"
#include "ui/surface.h"
#include "ui/window_snapshot.h"

#include <shobjidl.h>
#include <winrt/base.h>

#include <array>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace wuyou {

template<class Writer> [[nodiscard]] bool SaveStageState(const std::wstring& text, std::wstring& saved, Writer&& write)
{
    if (text == saved)
        return true;
    if (!std::forward<Writer>(write)(text))
        return false;
    saved = text;
    return true;
}

class StageManager {
public:
    StageManager(HINSTANCE instance, TaskModel& tasks, std::wstring displayId = {});
    ~StageManager();
    StageManager(const StageManager&) = delete;
    StageManager& operator=(const StageManager&) = delete;

    // While a call into a stage is on the stack, stages are not replaced or destroyed (StageHost defers
    // that): a cross-process COM call inside one (the virtual desktop check) pumps sent messages, a
    // display going away (WM_DISPLAYCHANGE) among them. UI thread.
    class BusyScope {
    public:
        BusyScope() { ++g_busyDepth; }
        ~BusyScope() { --g_busyDepth; }
        BusyScope(const BusyScope&) = delete;
        BusyScope& operator=(const BusyScope&) = delete;
        static bool Any() { return g_busyDepth > 0; }

    private:
        static inline int g_busyDepth = 0;
    };

    const std::wstring& DisplayId() const { return displayId_; }
    HMONITOR Monitor() const { return monitor_; }
    bool OnRight() const { return onRight_; }
    void LoadState(const StageDisplaySavedState& state);
    StageDisplaySavedState ExportState() const;
    void ReleaseWindow(HWND window);
    RECT OwnPlace(HWND window) const; // where it was before it was laid out in a set; empty: it is not, or was maximized
    std::function<void()> onStateChanged;
    std::function<void(HWND)> onWindowClaimed;

    void SetEnabled(bool on);
    bool Enabled() const { return Active(); }
    void SetSuspended(bool suspended);
    bool Suspended() const { return suspended_; }
    // Apps Work&Flow leaves alone (screenshot tools and anything the user lists).
    void SetExcluded(std::vector<std::wstring> apps);
    bool Excluded(const std::wstring& app) const { return StageAppExcluded(excluded_, app); }
    // launch: how to start it when none of its windows is up (else the task model starts it by its key).
    void OpenInCurrentGroup(const std::wstring& app, const std::function<void()>& launch = nullptr);
    // The shortcut (stageShortcut) with `window` in front. In a group: it alone stays, the others wait on one card.
    // Alone: the set put away last comes beside it, so a second press undoes the first.
    void ToggleGroup(HWND window);
    void SetOnRight(bool onRight);
    void SetBarEdge(BarEdge edge);
    void SetAutoHide(bool autoHide);
    // A window minimized on the stage goes to the strip (setting stageMinimize), onto its app's card. A window the
    // stage puts away itself (a pick in the strip, a click on the desktop) is its own whether or not minimized
    // windows go to the strip; the user's minimize of a stage window only when they do.
    // Ownership inputs for StageHost's per-display minimize dispatch (SelectStageMinimizeOwner).
    StageMinimizeCandidate MinimizeCandidate(HWND window) const
    {
        return {monitor_, Active(), parked_.contains(window), Flying(window), minimizeToStrip_, up_.contains(window) || InStage(window), HasItem(window)};
    }
    void SetMinimizeToStrip(bool on);
    // EVENT_SYSTEM_MINIMIZESTART (its hook while the option is on): at once, not when the task model next reports.
    void Minimized(HWND window);
    // The user minimizes a window on the stage (its minimize button through the genie's gate, the bar's
    // click), with stageMinimize: its picture covers it first and `release` then lets the minimize go, so
    // the window goes down under its picture, never a frame before. False: not one of the stage's windows,
    // or no picture of it as it is (the minimize goes on as it would).
    bool CoverMinimize(HWND window, std::function<void()> release);
    // The pointer is at `window`'s minimize button (null: at none): its cover is drawn ahead on the flight layer,
    // unseen, so a minimize shows it at once instead of after the layer's next frame (or its slow first).
    void PrimeCover(HWND window);
    // The user maximizes a window of the stage, or makes it an ordinary one again (its button, a double click on its title
    // bar): its picture covers it, `release` lets the click go, and the picture grows or shrinks with what it does. False:
    // no picture of it as it is, or not one of the stage's: Windows animates it.
    // guess: a click among the buttons a docked window draws itself; it may as well change nothing.
    bool CoverZoom(HWND window, std::function<void()> release, bool guess = false);
    // The bars are about to leave another work area (`release` lets them): the maximized window in front grows or shrinks
    // into it as smoothly. False: there is none.
    bool CoverRefit(std::function<void()> release);
    // The area another one than the windows were laid out in, on the same screen: they, and those that wait in the strip,
    // go along, each keeping its part of it. `now`: it is known to be the last word (else it must have stood a moment).
    void Refit(bool now) { Refit(now, false); }
    // The same before Windows knows of it: `release` tells it, once the pictures of all that go are over them, or at once.
    void RefitAhead(std::function<void()> release);
    void ZoomedAhead();
    // The same for a maximized window under its picture: it takes its new size beside the screens, and `release` tells Windows
    // once all of it is there, or at once where no frames of it are to be had.
    void AreaAfter(std::function<void()> release);
    bool OnTheWay() const { return !flights_.empty() || !slides_.empty(); }
    void AreaSoon(); // it may come any moment: the pictures of all that would go, taken now
    // A window docked at the edge until now, on the stage already: its picture grows to `to` while it draws itself in that size
    // under it. False: not one of the stage's, or only moved.
    bool Grow(HWND window, const RECT& to);
    // Win+Left, Win+Right while Explorer is closed: into that half of the screen, or in place of the window there.
    bool ToSide(HWND window, const RECT& half);
    // "Show the desktop" and back again, the stage's windows staying together (Win+D while Explorer is closed).
    bool ToDesktop(std::vector<HWND>& open);
    bool FromDesktop();
    // One docked at the screen's edge (ui/stage_slide.cpp). SlideAway: false, no picture of it; Sliding until it is there.
    bool SlideAway(HWND h, const RECT& docked, const RECT& away, std::function<void()>& release);
    RECT StopAway(HWND h); // called back meanwhile: where it is seen. Empty: it had not set off
    bool Sliding(HWND h) const { return Moving(h); }
    // A docked window is dragged over the stage: its place beside the windows there shows, where the pointer is (null: no more).
    // False: there is none for it. Join: let go there, it gets that as it comes onto the stage (Update).
    bool Welcome(HWND window, POINT at);
    void Join(HWND window, POINT at) { guest_ = Guest{window, at, GetTickCount64() + 1500}; }
    bool SlideGone(HWND window, const RECT& from, const RECT& docked, const RECT& away); // it is minimized already
    void PictureDocked(HWND window);
    void Reveal(); // the flight layer seen (its region the whole layer again)
    // The picture kept of `window` (put away, or on the stage), the large one if there is one; none if none.
    std::shared_ptr<const WindowPicture> KeptPicture(HWND window) const
    {
        const auto it = pictures_.find(window);
        if (it == pictures_.end())
            return nullptr;
        if (it->second.large && it->second.large->ok)
            return it->second.large;
        return it->second.picture && it->second.picture->ok ? it->second.picture : nullptr;
    }
    // The bar's click on a window waiting in the strip: its set comes back as when its card is clicked,
    // the pictures flying out of the card. False: not one of the strip's windows.
    bool BringBack(HWND window);
    // A window dragged onto a group in the strip joins it (stageDragMerge).
    void SetDragMerge(bool on);
    void SetAvoid(bool on) { avoid_ = on; } // stageAvoid: a window taking the stage over the strip moves beside it
    void SetReserve(bool on); // stageReserve: always shown, it keeps its edge of the screen; maximized windows end beside it
    bool Reserved() const { return reserved_; }
    void OnTaskbarCreated();
    void SetCloseButton(bool on); // stageCloseButton: a card under the pointer shows a cross that closes its windows
    void SetScrollWrap(bool on);  // stageScrollWrap: scrolling the strip wraps past the last card back to the first
    void SetNotFullscreen(bool on) { notFullscreen_ = on; } // stageNotFullscreen: the flight layer a pixel short (Launch)
    void SetArrange(bool on) { arrange_ = on; } // stageArrange: windows brought together are laid out beside each other
    void SetLive(bool on) { liveOn_ = on; } // stageLive: windows going to another size show what is in them meanwhile
    void LiveSoon(HWND window);             // a button of its is pressed that will change its size
    void LiveSoon(std::span<const HWND> windows, UINT ms); // these, for so long, and no others
    // A docked window's place at the edge, and where it goes from there (EdgeDock). False: it is not one that slides.
    std::function<bool(HWND, RECT& docked, RECT& away)> dockedAway;
    void SetAdjust(bool on); // stageAdjust: windows laid out keep the borders between them as one is sized or moved
    void SetPace(float in, float out) { inMs_ = kStageInMs * in, outMs_ = kStageOutMs * out; } // stageInSpeed, stageOutSpeed
    // A window coming back from the strip will fill this monitor (maximized): the bar may go at once.
    std::function<void(HWND, std::function<void()> minimize)> bringDown; // turned off: a window goes into the taskbar
    // The picture another animation (the genie) has of a window, newer than `than` (GetTickCount64); `full`: the window's size then.
    std::function<std::shared_ptr<const WindowPicture>(HWND, ULONGLONG than, SIZE& full)> keptElsewhere;
    std::function<void(HMONITOR)> onCoverSoon;
    // The window the flight layer goes right under (the lowest of the bars), so a window flying to its place
    // passes behind the bars as it then lies; HWND_TOPMOST: over everything.
    std::function<HWND()> underBars;
    std::function<RECT(HMONITOR)> freeArea; // the part of a screen the bars leave (windows laid out keep to it)
    std::function<bool(HWND)> docking; // the window dragged is at the edge where it is docked, let go
    bool MoveSize(HWND window, bool start); // EVENT_SYSTEM_MOVESIZESTART/END
    void LetGo(HWND window);                // of the drag, as if it had never been
    void SetMonitor(HMONITOR monitor, bool refresh = false);
    // The task model changed (every group, also those the bar does not show).
    void Update(const std::vector<TaskItem>& items);
    // Everything put away comes back: at once (on exit), or with `fly` (Work&Flow turned off) their
    // pictures flying from the cards to the windows' places, as when a card is picked.
    void RestoreAll(bool down = false); // down: none comes up, all go to the taskbar (SetEnabled)
    void SignalSnapshotStop() { snapshots_.SignalStop(), moreSnapshots_.SignalStop(); }
    bool WaitSnapshotStop(DWORD timeoutMs) const { return snapshots_.WaitStop(timeoutMs) && moreSnapshots_.WaitStop(timeoutMs); }
    static std::wstring WindowKey(const std::wstring& app, HWND h);

private:
    struct Parked {
        std::wstring key;
        uint64_t seq = 0; // when it was put away
        ULONGLONG since = 0;
        bool down = true; // minimized (it waits for its picture first)
        RECT frame{};     // where it was on the screen, px (it comes back there)
        RECT seen{};      // put away on its way to another size: where its picture was then
    };
    struct Picture {
        std::shared_ptr<const WindowPicture> picture;
        std::shared_ptr<const WindowPicture> large; // near the window's size, its own corners (flights)
        unsigned gen = 0;          // its images' cache keys change with it
        unsigned shrinkingGen = 0; // gen currently queued/running for background downsampling
        ULONGLONG taken = 0;       // when it was taken (or asked for)
        ULONGLONG seen = 0;        // when it was taken
        SIZE full{};               // the window's size then, px
        int misses = 0;            // consecutive failed/blank captures before a picture exists
        bool old = false;          // from before Work&Flow was turned off
    };
    struct Placeholder {
        std::shared_ptr<const WindowPicture> picture;
        bool hasIcon = false, dark = false;
        float scale = 0;
    };
    struct Action {
        // Shift: a window down comes back at `to` instead of `frame` (px). Place: a window down comes back as
        // an ordinary window (not maximized) with its frame at `to` (screen px); up, it goes there; with `maximize`
        // it is maximized, `frame` its restored place (WINDOWPLACEMENT's). Down: minimized, without activation.
        enum class Kind { MoveBeside, Activate, ShowQuietly, ShowUnseen, Shift, Place, Down } kind = Kind::MoveBeside;
        HWND window = nullptr;
        RECT frame{}, zone{}, workArea{};
        bool onRight = false;
        RECT to{};
        bool maximize = false;
        RECT border{}; // Place: OrdinaryBorderOf it
    };
    // A picture in perspective: `rect` (DIP) turned `angle` degrees about the upright axis through
    // (cx, cy), `z` towards the eye, seen from in front of (ox, oy).
    struct Pose {
        D2D1_RECT_F rect{};
        float cx = 0, cy = 0, ox = 0, oy = 0, angle = 0, z = 0;
    };
    // What a window shows right now, made a picture on the graphics card (ui/stage_seen.cpp).
    struct AsSeen {
        HWND hwnd = nullptr;
        std::shared_ptr<LiveWindow> window; // none: it changes no more
        LiveWindow::Frame frame;            // the last one
        std::wstring key;                   // of the picture made of it (made)
        RECT whole{}, at{};                 // the window's frame, and as far as it is on the screen, px
        POINT from{};                       // where that begins in what is captured
        SIZE size{};
        float corner = 0;
        double newAt = -1e12; // Canvas::now of the last new one
        bool fits = false, proved = false, loose = false, made = false;
        bool asked = false; // of the graphics card, to be kept
        bool smallToo = false; // its flight's small picture shows the same (SeenKept)
    };
    // A window's picture on its way between the window's place and the strip, on the flight layer
    // (DIP from the monitor's top left).
    struct Flight {
        HWND window = nullptr;
        std::shared_ptr<const WindowPicture> picture;
        std::wstring key;
        std::shared_ptr<const WindowPicture> large; // the picture becomes this near the window's place
        std::wstring largeKey;
        bool toStrip = true;
        Pose from;        // fromStrip: where it was in the strip
        Pose place;       // the window's place
        double elapsed = 0, last = 0; // ms of the flight drawn, and when the last frame was
        bool restored = false, activate = false;
        bool back = false; // a card carried out of the strip and let go there again, falling back into it
        // Into the strip: the picture waits on the window's place until the window is down under it, so
        // that no frame shows neither (down: it is minimized once a frame with the picture is shown).
        bool hold = false, down = false, drawn = false;
        unsigned shown = 0; // the frame it was first drawn in (Surface::Presents); down once the one after it is done (FlightShown)
        double held = 0; // ms waited so
        double unseenMs = 0; // SeenStep
        double up = -1;  // back: the flight's elapsed when the window was first seen up under it
        // The user's minimize (CoverMinimize): it waits on the window's place until the window is down
        // (AdoptMinimized flies it on), `release` letting the minimize go once it is on the screen.
        bool cover = false;
        std::function<void()> release;
        ULONGLONG since = 0; // cover: when the minimize was held
        double letAt = -1;   // ClockMs: `release` was let go (AdvanceFlight)
        unsigned batch = 0; // back: flights of one pick land and fade as one
        double fadeAt = 0;  // back: its elapsed when its picture may fade (AdvanceFlight)
        bool cut = false;   // PaintFlights: it ends this frame
        RECT to{};             // back: the window's place it flies to, px
        Pose at;               // where it was drawn last: turned round, it goes on from there
        // `large` is a picture of another size (SetLarge), made of this one on the graphics card (MakeGrown): the small
        // one, stretched, goes sooner.
        std::shared_ptr<const WindowPicture> other;
        // How large what is in it is drawn, against its own size: as on the card there, 1 at its place, evenly in between, the
        // frame drawing in or out around it (MoveFlight). had: its own size, px; begun: at the start, where it is turned on its way.
        SIZE had{};
        float scale = 0, begun = 0, madeOf = 0;
        float fades = 1; // into the screen's edge it fades on its way
        std::optional<AsSeen> seen; // cover: `large` is what the window showed as it went
        bool soft = false;          // cover: an older picture: it comes softly over the window (kSoftMs)
        // back: the window in that size, pictured unseen as it has drawn itself there, over it on the way.
        std::shared_ptr<const WindowPicture> after;
        std::wstring afterKey;
        double afterAt = -1; // Canvas::now
        bool looked = false;
        unsigned lookGen = 0;
        float shade = -1;     // of its shadow (StageFlightShade)
        double shadeAt = 0;   // Canvas::now
        bool bare = false;    // a maximized window's
        double clearAt = -1;  // back: its elapsed when its window was wholly given back under it (StageGlide::ClearFor)
        bool look = false;    // back: its picture is an old one, a small one or none: how it is now comes over it in any case
        int looks = 0;        // asked for so often
        double lookAt = 0;    // its elapsed then
        // No picture of the window: a plain panel in its card's look grows into its place, its app's icon in the middle (MakeStand).
        bool stand = false;
        std::wstring standKey;
        IconImage icon;
        std::wstring iconKey;
        bool unseen = false;   // back: told to come up unseen as it sets off (Action::Kind::ShowUnseen)
        float edge = -1;       // into the strip: 1 into the screen's edge, the strip not being out, 0 to its card; softly from one to the other
        double edgeAt = 0;
        Pose placed;      // back: the one before, and since when it is another one (Canvas::now): softly from one to the other
        double placedAt = -1;
    };
    // A window on its way that is seen with what it shows right then (ui/stage_follow.cpp).
    struct Live {
        std::shared_ptr<LiveWindow> window;
        LiveWindow::Frame frame; // the last one
        StageDrawn drawn;
        StageElastic elastic;
        StageAsidePlace place;
        // What is seen of it, against its frame and against its window rectangle: where it begins in them, and how much larger
        // they are (a maximized one lies over the screen's edges). One of the two is what is captured.
        POINT fromFrame{}, fromWhole{};
        SIZE overFrame{}, overWhole{};
        bool zoomed = false;
        bool blind = false;  // it was unseen before it went aside: frames made up to blindTo are empty
        double blindTo = 1e300;
        bool aside = false, there = false; // told to go beside the screens; there
        bool good = false; // what it shows in its new size is seen, in place of how it was
        bool gap = false;  // a part of it is not drawn yet
        bool unzoom = false; // it was maximized, and is made an ordinary window first
        bool over = false;   // changed by something else on its way: only drawn on, as its picture fades
        double asideAt = 0, thereAt = 0, arrived = -1, landing = -1; // Canvas::now
        int frames = 0;
        // A frame is seen once it is known to show something: each of the first ones after the window was put aside, then a
        // look now and then. next: taken, not known yet.
        LiveWindow::Frame next;
        StageLines was; // what its picture shows
        bool waiting = false, loose = false, compared = false;
        double blankAt = -1, lookedAt = 0, drewAt = -1; // drewAt: all of its new size, the first time
        // Turned on its way: how it was then, instead of its picture.
        winrt::com_ptr<ID2D1Bitmap1> base;
        SIZE baseSize{};
        bool turned = false;
        SIZE asked{}; // its new size
        double askedAt = 0;
    };
    // A window of the stage going to another size there, its picture on the way (ui/stage_slide.cpp).
    struct Slide {
        HWND window = nullptr;
        std::shared_ptr<const WindowPicture> picture, large; // the small one for its shadow
        std::shared_ptr<const WindowPicture> spare; // `large` is on the graphics card alone (AsSeen): the one there was before
        std::wstring spareKey;
        std::wstring key, largeKey;
        D2D1_COLOR_F tone{}; // the window's background, where the picture does not reach
        RECT from{}, to{};
        StageCarry carry;   // of its movement before it was turned
        StageWay way;       // set as it sets off, with those it goes with (`fresh`: not yet)
        bool fresh = false;
        bool bar = false; // the taskbar goes or comes: in its time, and as it does (motion::BarSlide)
        StageGlide::End end;
        double ms = 1, elapsed = 0, last = 0, held = 0, revealed = -1, fadeAt = -1;
        double notYet = 0; // on its way before Windows knows where to: for so long
        double knownAt = -1; // Canvas::now as Windows had the area it goes to (AreaComes)
        bool comes = false;  // it has not: what size its window has by now says nothing
        bool ahead = false;  // and is told only once it is there (AreaAfter)
        ULONGLONG since = 0; // told to go: it waits for its picture
        unsigned shown = 0; // as a flight's
        bool asked = false, going = false, drawn = false, under = false, moving = false;
        unsigned askedGen = 0;   // the picture there was as another was asked for
        // The window in its new size, pictured unseen once it has drawn itself: it comes over the old picture on the way.
        std::shared_ptr<const WindowPicture> after;
        std::wstring afterKey;
        double afterAt = -1; // Canvas::now
        bool looked = false;
        unsigned lookGen = 0;
        // SlideOver: the window changes itself, once `release` lets it. waits: where to is not known before.
        bool itself = false, waits = false, docked = false;
        bool guess = false; // whether it changes at all is not known: seen again soon if not
        double gone = -1;   // Canvas::now as it was hidden: some apps hide while they change
        int frames = 0;     // drawn
        std::optional<Live> live; // what it shows right now, instead of `large` and `after`
        bool tried = false;       // Follow
        double unseen = 0;        // ms its way waited for its frames to be on the screen (SeenStep)
        float shade = -1, shadeFrom = 1; // of its shadow, and as it set off (StepShade)
        // SlideOver, its button clicked: what it is to do (SC_MAXIMIZE, SC_RESTORE), let do so at letAt (ClockMs). Some do not
        // get the click while they are unseen (an app from the Store): then it is asked for it (AskZoom).
        UINT want = 0;
        double letAt = -1;
        bool told = false;        // its new size, to the watch
        bool adopts = false;      // minimized: its picture stands until it flies into the strip
        POINT guessAt{};          // where the click was, from its top right corner
        std::optional<RECT> by; // SlideAway: as narrow as that first (DockLeaveAt)
        std::shared_ptr<const WindowPicture> narrow; // how it looked when it last was
        std::wstring narrowKey;
        std::function<void()> release;
    };
    using Set = std::vector<std::wstring>; // windows (WindowKey) that come and go together
    struct Entry {
        Set keys;
        std::vector<HWND> windows; // front first, at most kStack
        motion::Follow hover, drop, press;
        motion::Follow dim; // another card has the light: this one a little darker and fainter
        motion::Follow icons; // its icons come up once its pictures have landed
        // Cards glide to their place (a spring) and come and go with a fade and a little scale.
        float y = 0, vy = 0, targetY = 0;
        float appear = 0, va = 0, targetAppear = 1;
        D2D1_POINT_2F closeAt{-1e6f, -1e6f}; // its close button, content DIP, as last painted
        std::vector<std::pair<Set, D2D1_POINT_2F>> spots; // its icons: whose they are, and where, content DIP, as last painted
        motion::Follow pluck; // one of them under the pointer
    };

    static constexpr UINT_PTR kWatchTimer = 0x5C01, kDownTimer = 0x5C02, kRaiseTimer = 0x5C03, kHideTimer = 0x5C04, kFlightTimer = 0x5C05, kSlideTimer = 0x5C06,
                              kHeldTimer = 0x5C07, kSoonTimer = 0x5C08, kPaceTimer = 0x5C09, kKeptTimer = 0x5C0A;
    static constexpr UINT kGlidedMessage = WM_APP + 0x5D; // windows gliding or sliding on the stage are there
    static constexpr UINT kZoomedMessage = WM_APP + 0x5E; // one of them has just been maximized or restored: TendAlone
    static constexpr UINT kWatchActiveMs = 30, kWatchHandMs = 33, kWatchIdleMs = 250, kDownMs = 700, kClearedMs = 1000, kRaiseMs = 220, kHeldMs = 160,
                          kKeptMs = 60'000;
    static constexpr ULONGLONG kPendingMs = 1200, kFreshMs = 4000, kFreshDockedMs = 20'000, kSettleMs = 2000, kDownLateMs = 400,
                               kClosedMs = 400; // unseen for so long: its app has closed it (as kEdgeDockClosedMs)
    double inMs_ = kStageInMs, outMs_ = kStageOutMs; // a flight onto the stage, into the strip
    double FlightMs(const Flight& f) const { return f.toStrip ? outMs_ : inMs_; }
    static constexpr float kBoxW = 172, kBoxH = 112, kTilt = 22, kPictureScale = 1.25f, kPictureRadius = 8, kIcon = 38;
    // Made twice as large as it is drawn: sharp as it grows, too.
    static int IconPx(float scale) { return std::min(256, 2 * int(std::lround(kIcon * scale))); }
    static float IconSize(float scale) { return float(std::lround(kIcon * scale)) / scale; } // whole px of the screen
    static constexpr uint64_t kSeenLook = 2;   // WindowSnapshots::RequestOf: as it was seen last (AsSeen)
    static constexpr uint64_t kUnseenLook = 1; // WindowSnapshots::Request: of a window that is unseen (Slide::after)
    static constexpr int kLargeOld = 1440, kLargeMax = 4096;
    static constexpr size_t kLargeKept = 4, kStack = 4;

    static bool Transient(HWND h);
    static void SetTransitions(HWND h, bool on);
    static bool OnMonitor(HWND h, HMONITOR m) { return m != nullptr && WindowDisplayMonitor(h) == m; }
    static std::wstring AppKeyOf(const std::wstring& key);
    static bool HasKey(const Set& set, const std::wstring& key);
    static void CollectEntryIconKeys(const std::vector<std::wstring>& keys, int iconPx, size_t maxIcons, std::unordered_set<std::wstring>& out);
    static int NearestWindowDepth(const std::unordered_map<HWND, int>& depth, const std::unordered_map<HWND, Parked>& parked, const Set& set);
    // A window being dragged (stage_manager.cpp): which group it is over, and what happens where it lands.
    void BeginDrag(HWND window);
    void StepDrag(POINT screen);
    bool FinishDrag(HWND window);
    void CancelDrag();
    // Dragged to the strip, off its cards: the window leaves the stage's set for a card of its own, and
    // comes back to where it was taken from. Let go over a card: it goes into that card's set and waits
    // there with it (JoinCard), the stage keeping its other windows.
    bool CanLeave(const std::wstring& key) const { return HasKey(stage_, key) && stage_.size() > 1; }
    void LeaveStage(HWND window, const std::wstring& key, const RECT& startRect, const RECT& nowRect);
    void JoinCard(HWND window, const std::wstring& key, Set card, const RECT& startRect, const RECT& nowRect);
    void KeepHome(HWND window, const RECT& startRect, const RECT& nowRect); // moved, not resized: it comes back where it was taken from
    // A card let go over another card in the strip: one set, where the other card was.
    void MergeCards(const Set& from, const Set& into);
    // The windows of a set beside each other (stage_tiles.cpp).
    struct Own { // a window's place before it was laid out
        RECT frame{}, normal{}; // normal: its WINDOWPLACEMENT's, for one that was maximized
        RECT border{};          // OrdinaryBorderOf it
        bool maximized = false;
    };
    struct Tile {
        RECT rect{};
        Set group;            // the windows laid out together, sorted
        bool settled = false; // seen up there: rect is what the window made of it
        bool free = false;    // moved by the user since: left alone
        int tries = 0;
        RECT slot{};          // its part of the stage, up to the others'
        RECT was{};           // the rect before this one
        bool sized = false;   // the user has moved its borders: they count from then on
    };
    struct Spot {
        RECT to{}, slot{}; // the window's place, in its part of the stage (a small one does not fill it)
    };
    using Tiles = std::unordered_map<HWND, Spot>;
    static Set Sorted(Set keys)
    {
        std::ranges::sort(keys);
        return keys;
    }
    bool Sizable(HWND h) const;
    // Windows an app opened over its work (a picture out of a chat, another folder, a second document), each with the window it
    // lies over: they are on the stage as well, but where and as large as their app has them, and none of the others makes room.
    HWND BaseOf(const TaskItem& item, HWND window) const;
    bool LiesOn(HWND window, HWND base) const;              // over it, or over one that is
    std::vector<HWND> Ground(std::vector<HWND> windows) const; // those laid out: all but these, unless there are no others
    void TendAbove();
    HWND Overhead() const; // Launch
    bool SeveralWindows(const std::wstring& app) const;
    bool BoxOf(HWND h) const;
    RECT ArrangeArea() const;
    RECT FreeArea() const; // as it is right now
    RECT PlaceOf(HWND h) const;          // where a window is, or comes back to, px
    RECT NormalOf(HWND h, const WINDOWPLACEMENT& wp) const;
    // One window of a set on the stage maximized (ui/stage_zoom.cpp): the others wait in the strip, on a card, and come back
    // to their places as it is an ordinary window again.
    struct Alone {
        HWND window = nullptr;
        Set others; // sorted
        std::optional<Tile> tile;
        std::optional<Own> own;
    };
    void TendAlone();
    void TendStrays();
    void LeaveAlone(HWND h);
    void BackTogether(const Alone& was);
    void LookAgain(ULONGLONG now); // looks_
    void TakeMinimized(); // turned on: those minimized already wait on cards too, so that they come back out of these
    void AllDown(const std::unordered_map<HWND, Own>& homes); // turned off: each into the taskbar, its own place in mind
    static void SendDown(HWND window, const Own* own);
    // Turned off and on again (ui/stage_turn.cpp).
    struct Middle {
        RECT to{}, was{}; // where it comes back to; where it was in its set
    };
    std::unordered_map<HWND, Middle> middle_; // together with others as it was turned off, not back on the stage since
    RECT InMiddle(HWND h, const RECT& own) const;
    void ToMiddle(std::unordered_map<HWND, Own>& homes); // turned off
    void TendMiddle();                                   // ... and on
    void ComeToMiddle(HWND h);                           // it comes, alone
    struct Kept {
        std::shared_ptr<const WindowPicture> large;
        SIZE full{};
        unsigned gen = 0;
    };
    std::unordered_map<HWND, Kept> kept_; // the genie's pictures, a card's made of each
    void KeepPictures(); // turned off: the cards' pictures stay for when it is on again, the large ones for kKeptMs
    void ThinPictures();
    void AskKept(HWND h);
    bool TakeKept(WindowSnapshots::Result& r);
    void MakeStand(Flight& f);
    void DrawStandIcon(Canvas& c, const Flight& f, float grown, float opacity);
    void TendZoomed(ULONGLONG now); // maximized, but not as large as that is: put right (the button only made it small)
    bool Empty(const WindowSnapshots::Result& r); // a picture of a window with nothing in it: nudged, the picture not kept
    std::vector<HWND> WindowsOf(const Set& keys) const; // those to lay out, the front one first
    std::wstring KeyOf(HWND h) const;
    // Where the windows would lie; `held`: a card carried, its windows wanted at `at`.
    StageTile TileFor(HWND h) const;
    std::optional<Tiles> PlanCloseUp(const std::vector<HWND>& windows) const; // one has gone: only those next to it grow
    Tiles PlanTiles(const std::vector<HWND>& windows, const std::vector<HWND>& held = {}, POINT at = {}) const;
    // `whole` comes together on the stage: the places its windows get (none: they stay as they are). `made`: the user
    // has just brought them together.
    Tiles LayOut(const Set& whole, bool made);
    void KeepTiles(const Tiles& tiles);  // remembers them, and the places the windows had before
    bool GoHome(HWND h);                 // alone again: back to the place it had (true: it had one)
    void PlaceParked(HWND h, const RECT& to, const Own* own); // a window waiting comes back there
    // A window up on the stage glides there, itself (ui/stage_glide.h); `part` of the time that takes.
    void MoveTo(HWND h, const RECT& to, const Own* own = nullptr, double part = 1);
    void GlideDone();                    // kGlidedMessage
    static Pose PlaceAt(const Flight& f, double now);
    bool Redirect(HWND h, const RECT& to); // false: it is on no way back
    bool SlideTo(HWND h, const RECT& to, const StageGlide::End& end, double part);
    bool SlidePicture(Slide& s, bool about = false);
    bool SeenFrame(HWND h, RECT& frame, RECT* all = nullptr) const; // of a window up, px; all: over the screen's edges, too
    bool SlideOver(HWND h, const RECT& to, bool waits, std::function<void()>& release, bool docked = false);
    bool SlideAgain(Slide& s, std::function<void()>& release);
    bool SlideBack(Slide& s, const RECT& to, std::function<void()>& release); // it changes its size again before it is there
    void TurnOnTitle(POINT at); // its title bar clicked twice on its way
    bool SlideInTheWay(const Slide& s) const;
    bool SlideLate(const Slide& s, ULONGLONG now) const;
    void TendSlides(ULONGLONG now);
    void FitAgain(ULONGLONG now);
    ULONGLONG fitAt_ = 0;
    void LetChange(Slide& s);
    bool AreaComes(Slide& s, double now) const;
    bool AreaUnknown(const Slide& s) const; // to Windows, still
    void StartSlides();                  // kSlideTimer
    void SlidesShown();
    void PaintSlides(Canvas& c);
    void PaintSlide(Canvas& c, const Slide& s, const D2D1_RECT_F& at, float opacity);
    void PaintLeaving(Canvas& c, const Slide& s, const D2D1_RECT_F& at);
    struct Look { // how a window looked, or looks now: drawn so, and as large as that
        std::function<void(float opacity)> draw;
        SIZE size{};
    };
    static void PaintLooks(Canvas& c, const D2D1_RECT_F& at, float corner, const D2D1_COLOR_F& tone, const Look& was, const Look& now, const SIZE& to,
                           bool there, bool loose);
    static SIZE LookSize(const Slide& s);
    static bool ShowsOld(const Slide& s);
    static float AcrossOf(const Canvas& c, const Slide& s, const D2D1_RECT_F& at, LONG wide);
    static float AcrossWas(const Canvas& c, const Slide& s, const D2D1_RECT_F& at, const StageCalm*& calm);
    std::optional<StageCalm> CalmOf(const Slide& s) const; // where how it looked can give way, none: nowhere
    static bool GivesWay(const StageCalm* calm, SIZE is, SIZE want);
    static SIZE SeenSize(const Canvas& c, const Slide& s, const StageCalm* calm, const D2D1_RECT_F& at);
    bool NewLookDue(const Slide& s) const;
    StageCalm OpensAt(const Slide& s) const;
    static const WindowPicture& Taken(const Slide& s) { return s.spare ? *s.spare : *s.large; } // its picture whose px are at hand
    void SetWays();
    void Leaves(Slide& s, const RECT& docked);
    void StopMove(HWND h);
    void LeaveMove(HWND h); // the same for one about to be minimized: unseen until it is, its picture goes on elsewhere
    void StopSlides();
    Slide* SlideOf(HWND h);
    StageCarry CarryOf(const Slide& s, const RECT& to) const;
    RECT SlideRect(const Slide& s, double ahead = 0) const; // where it is now, or in `ahead` ms, px
    void TurnTo(Slide& s, const RECT& to); // on its way, from where it is, elsewhere
    void WentDown(Slide& s);
    double SeenStep(bool drawn, unsigned shown, double& waited, double step);
    // ui/stage_follow.cpp
    // ui/stage_seen.cpp
    void SeenSoon(HWND window);
    void DropSeen(const AsSeen& a);
    static bool TakeSeen(Canvas& c, AsSeen& a);
    static std::shared_ptr<const WindowPicture> SeenPicture(const AsSeen& a);
    static std::shared_ptr<const WindowPicture> SeenStandIn(const AsSeen& a);
    std::optional<AsSeen> Seen(HWND window, const RECT& whole);
    void StepSeen(Canvas& c, Flight& f);
    void SeenKept(HWND window, const std::shared_ptr<const WindowPicture>& picture, unsigned gen);
    static bool SeenGoesOn(const AsSeen& a, double now);
    std::optional<AsSeen> primedSeen_; // of the window whose caption buttons the pointer is near
    unsigned seenNth_ = 0;
    bool CanFollow(HWND h);
    void Follow(Slide& s);
    void Unfollow(Slide& s, PCWSTR why);
    static void AgainLive(Live& l);
    bool PutAside(Slide& s, const std::optional<RECT>& to, double now);
    bool TakeLive(Canvas& c, Slide& s);
    static SIZE DrawnOf(const Live& l, SIZE frame);
    static void ShowLive(Slide& s, LiveWindow::Frame frame, double now);
    double StepLive(Canvas& c, Slide& s, double step);
    void PaintLive(Canvas& c, const Slide& s, const D2D1_RECT_F& at);
    std::array<bool, kStageCorners> TakenCorners(HWND h) const;
    void CatchClicks();
    void Pace(bool on);
    void PaceAhead();
    static double BarMs(const RECT& had, const RECT& has);
    double barAt_ = 0; // ClockMs: it set off
    double barMs_ = 0; // while the windows are told to go along with the taskbar: how long it takes
    bool Moving(HWND h) const;           // gliding or sliding
    LONG Gap() const;                    // between them, px
    SIZE LeastOf(HWND h) const;
    RECT OwnFrame(HWND h, const RECT& place) const;
    const Own* OwnOf(HWND h, const RECT& place) const; // of one at `place`: known from before it got that; null: that is its own
    StageTile TileOf(HWND h) const;
    void ChangePlaces(HWND window, HWND over); // `over` goes at once
    bool TileUp(HWND h) const;
    // stageAdjust: a window laid out is sized or moved by the user (MoveSize).
    void BeginLink(HWND window);
    void BeginGrab(HWND window);
    void StepLink(POINT p);
    void EndLink(bool keep);
    bool Crowded(const Tiles& tiles) const; // they cannot stand beside each other, for the least sizes they take
    void LayBeside(const std::vector<HWND>& windows, const Set& up, PCWSTR why, bool closeUp = false);
    void PartWindows();                  // stageAdjust: none lies over another, whatever put it there
    void TendTiles();
    ULONGLONG SinceWorked();                    // a set that lost a window closes up; what the windows made of their places
    bool TurnBack(HWND h, const std::wstring& key); // on its way onto the stage: back into the strip from where it is
    bool TilesOpen() const;              // some not looked at since they came up
    struct Guest { // docked until now, let go beside the windows on the stage
        HWND window = nullptr;
        POINT at{};
        ULONGLONG until = 0;
    };
    Guest guest_;
    HWND welcomed_ = nullptr;            // Welcome: its place is shown
    void PlanCarry();                    // where a card carried would go (carryPlan_)
    SIZE CarriedSize(HWND h, float aspect) const;
    void PaintPlaceIcon(Canvas& c, HWND window, const D2D1_RECT_F& place, float opacity);
    bool ComesUp(HWND window) const;
    bool Settling() const;               // windows are on their way: the desktop in front means nothing
    void PaintPreview(Canvas& c);        // a card carried over the stage: where its windows would go
    void RaiseSet(HWND front);
    HWND FrontOf(const Set& keys, HWND skip) const; // the highest of their windows up on the screen
    // A card carried out of the strip with the pointer: let go over the stage, its windows join it there;
    // over another card, the two become one set; anywhere else on the strip (or Esc), it falls back.
    bool CarryInput(UINT m, WPARAM w, POINT pt);
    void BeginCarry();
    void HoldCarry(); // carryWindows_ in hand: how each would lie on the stage
    void DropCarry(POINT screen, bool cancel);
    void CancelCarry();
    // One window of a card taken out by its icon (ui/stage_pluck.cpp): carried as a card is, onto another card it joins
    // that one, elsewhere on the strip it gets a card of its own.
    std::vector<Set> IconSets(const Entry& e) const; // an icon for each app of a card, the front one first: its front window
    Set LeadSet(const Entry& e) const;               // what a click on it brings: the window seen on it, with its set
    HWND WindowOfKey(const std::wstring& key) const; // of those waiting; none: null
    Set IconAt(POINT pt) const;                      // the icon under the pointer (none: empty)
    void HoverIcon(POINT pt);
    // An icon clicked: all of its app's windows side by side (ui/stage_fan.h). False: there is only this one.
    bool OpenFan(const Set& icon, POINT pt);
    std::vector<std::pair<HWND, std::wstring>> FanWindows(const Set& icon) const; // with their keys, the card's own first
    void PickFromFan(HWND window, const RECT& picture, bool add);
    // One dragged out of them, carried as a card is; the mouse stays the fan's until it is let go.
    bool CarryFromFan(HWND window, const RECT& picture);
    bool CarryByFan(UINT m, WPARAM w);        // false: let go
    std::vector<HWND> Pluck(const Set& keys); // carryKeys_ set to them; their windows, the front one first
    void PaintPlucked(Canvas& c);
    void DropPlucked(const Set& keys, int onto, bool alone); // onto a card, or a card of its own
    float CarryLift() const; // 0 over the strip, 1 well off it
    Pose CarryPose(size_t j, const WindowPicture& p) const;
    Pose CardCarryPose(size_t j, const WindowPicture& p) const; // its picture as on the card, under the pointer
    static Pose Between(const Pose& a, const Pose& b, float e);
    static Pose Flown(const Pose& a, const Pose& b, const StageStep& s);
    bool Carried(HWND window) const { return carrying_ && std::ranges::find(carryWindows_, window) != carryWindows_.end(); }
    void PaintCarry(Canvas& c);
    // The cards' close buttons (stage_paint.cpp / stage_manager.cpp): painted at `corner` (the front picture's top right, the
    // card's own coordinates) and kept for the pointer at `at` (where it shows); the pointer's messages.
    void PaintClose(Canvas& c, Entry& e, int index, D2D1_POINT_2F corner, D2D1_POINT_2F at, float shown);
    int CloseAt(POINT pt) const;
    bool CloseInput(UINT m, POINT pt);
    void CloseEntry(int index);
    void BuildTaskItems(const std::vector<TaskItem>& items, HWND root);
    bool BoxBeside(HWND h, const TaskItem& app);
    void UpdateIconVersions(const std::vector<TaskItem>& items);
    void ReleaseExcludedUpWindows();
    void Stage(const Set& keys, bool add, HWND front, bool activate, const std::unordered_map<HWND, Pose>* fly = nullptr, bool made = false);
    void ParkReplacedWindows(const Set& keys, Set& left, Set& others);
    void RemoveKeysFromRecent(const Set& keys);
    void Park(HWND window, const std::wstring& key);
    void Unpark(const Set& keys, HWND front, bool activate, const std::unordered_map<HWND, Pose>* fly = nullptr, bool moveBeside = true);
    // again: they come back beside those on the stage, as they lay there, the keys left where they are.
    void Pick(const Set& keys, bool add, HWND front = nullptr, const std::unordered_map<HWND, Pose>* fly = nullptr, bool again = false);
    void PictureTaken();       // WM_STAGE_PICTURE
    void ApplyShrinkResult(const WindowSnapshots::Result& r);
    void ScheduleOldLargeShrinks();
    void Launch(bool shown = true); // the flight layer, up for a flight (not shown: drawn on unseen, PrimeCover)
    void Foresee(ULONGLONG age = kFreshMs / 2); // pictures of the stage's windows, ahead of a pick: older ones anew
    void PutDown(HWND window, bool fly); // minimizes a window put away, once; its picture flies to the strip
    Set SetOf(const std::wstring& key) const; // the set in the strip `key` belongs to, or just it
    std::unordered_map<HWND, Pose> CardPoses(const Set& keys, HWND skip); // where their pictures stand in the strip
    void Prune(const std::wstring& keep = {}); // keep: a window that came back from the strip keeps its place in its set
    void PruneSurfaceCaches();
    void RecordActiveIconKeys();
    bool IsHigherIntegrity(HWND window, const std::wstring& appKey);
    static bool IsAuxiliaryUpdaterWindow(HWND window);
    void ReleaseUp();          // the stage's windows get their own minimize animation back
    bool AdoptMinimized();     // the stage's apps whose windows were all minimized go to the strip
    bool CollectAdoptedForTask(const TaskItem& t, ULONGLONG now, std::unordered_map<HWND, RECT>& up, std::vector<HWND>& flyIn);
    bool NeedsAdopt(ULONGLONG now) const;
    void UnparkDirect(HWND h, bool showQuietly, ULONGLONG now);
    void KeepPicture();        // a picture of the window in front, ready for when it is minimized
    void RequestPicture(HWND window, bool urgent = false, uint64_t id = 0);
    WindowSnapshots& SnapshotsOf(HWND window); // two at work, each window always with the same
    // The flight's large picture, if the window has one; taken at another size than `frame` (laid out beside others, then
    // back at its own size), as it would lie in that, not stretched to it.
    void SetLarge(Flight& f, const RECT& frame);
    static void StepShade(Flight& f, float size, double now);
    static void StepShade(Slide& s, double step, double sized);
    void AskZoom(Slide& s);
    void MakeLarge(Canvas& c, Flight& f); // PaintFlights: before anything is drawn
    // The pointer is on a card: its pictures go onto the graphics card now, not in the first frame of their flight.
    void Warm(int entry);
    void PaintWarm(Canvas& c);
    bool PictureFits(HWND window, const RECT& frame) const; // taken at that size
    void GoDown(Flight& f);    // a held flight's window is minimized (or its own minimize let go), under its picture
    bool Cover(HWND window, std::function<void()>& release); // with the picture there is; false: none of it as it is
    void LetMinimize();        // heldMinimize_: under its picture if there is one now, else as it is
    struct Held;
    void LetZoom(Held held);
    void PictureStage();       // a window of the stage with no picture of it as it is gets one, one at a time
    // The window's picture as it is, to cover it at `frame` (its frame now): none if there is none of its size.
    std::shared_ptr<const WindowPicture> CoverPicture(HWND window, RECT& frame, std::wstring& cacheKey);
    // Flights ended early (`which`): a minimize held for its cover goes on (GoDown).
    size_t DropFlights(const std::function<bool(const Flight&)>& which);
    void RunReleases(); // the minimizes GoDown let go, off any pass over flights_
    static constexpr UINT kReleaseMessage = WM_APP + 0x5D; // to flight_: RunReleases
    void FlightShown();        // the flight layer showed a frame: held windows go down
    Pose EdgePose() const;     // off the screen's edge on the strip's side (the strip not out), flight DIP
    bool Beside(RECT& frame) const { return Active() && avoid_ && !autoHide_ && !IsRectEmpty(&rect_) && StageBesideRect(frame, Band(), WorkArea(), onRight_); }
    void MoveBeside(HWND window, bool allowCrossMonitor = false); // the window beside the strip (minimized: where it comes back)
    void ForgetImages(const std::wstring& key, bool large)
    {
        surface_.ForgetImage(key);
        surface_.ForgetImage(key + L"|s");
        flight_.ForgetImage(key);
        flight_.ForgetImage(key + L"|s");
        for (const wchar_t* faded : {L"|fd", L"|fd|s", L"|fu", L"|fu|s"})
            surface_.ForgetImage(key + faded);
        if (large)
            flight_.ForgetImage(key + L"|L");
        flight_.ForgetImage(key + L"|L|in");
    }
    void EnqueueAction(Action action)
    {
        if (action.kind == Action::Kind::Place)
            action.border = OrdinaryBorderOf(action.window);
        std::unique_lock lk(actionLock_);
        if (!actionStop_)
            actions_.push_back(action);
        lk.unlock();
        actionCv_.notify_one();
    }
    static void ShowQuietly(HWND h);
    // WINDOWPLACEMENT's rcNormalPosition for a frame at `to`.
    static RECT PlacementOf(HWND window, const RECT& to, const RECT& border);
    static void PlaceDown(HWND window, const Action& a);
    static void PlaceUp(HWND window, const Action& a);
    void SendHome(HWND window, const Own& own) const; // at once, and shown (RestoreAll)
    void ActionWorker();
    void NotifyStateChanged();
    void ReleaseMovedOffWindows();
    void NoteClosed(const std::vector<TaskItem>& before);
    void TendClosed();
    std::vector<HWND> ParkedInOrder() const; // put away first, first
    int Capacity() const;

    // The strip.
    void Rebuild(bool keepAnchor = true);
    bool Active() const { return enabled_ && !suspended_; }
    void ForgetWindowPicture(HWND window);
    void ForgetPictures(bool keepFlying); // every window's picture, but those flying with keepFlying
    std::vector<Entry> BuildStripEntries() const;
    void Layout();
    void Show();
    void Hide();
    void Paint(Canvas& c);
    void PaintEntry(Canvas& c, Entry& e, int index, bool live, int fade = 0); // fade: 1 away down, -1 away up (stage_fade.h)
    static void PaintShade(Canvas& c, const Pose& pose, float dark);
    bool Message(UINT m, WPARAM w, LPARAM l, LRESULT& result);
    bool OnTimerMessage(WPARAM w);
    void ProcessOpenIntent();
    void SyncUpTransitions(const std::unordered_map<HWND, RECT>& up);
    void FlyAdopted(const std::vector<HWND>& flyIn);
    bool Animate(double nowMs);                  // steps the cards; true while any moves
    float Reveal(int index, double nowMs) const; // how far a card is out of the screen's edge, 0..1
    void UpdateRegion(bool moving);              // clicks around the cards reach what is under them
    void Watch();                                // the strip's timer: is it covered, does the pointer ask for it
    void UpdateAutoHidePeek(POINT p, bool dragging, ULONGLONG now);
    StageEdgeResult EdgeAt(POINT p, bool dragging) const;
    void LetGoStale(POINT p, bool dragging, ULONGLONG now); // what a message that never came left behind
    bool WatchActive(ULONGLONG now) const;
    void SyncWatchTimer(ULONGLONG now);
    bool Covered();                              // a window on the stage is where the strip goes
    RECT Zone() const;                           // where the strip goes, to the screen's edge, px
    RECT WorkArea() const;  // the part of the screen that is the stage's, its strip included
    RECT ZoomArea() const;  // what a maximized window takes: beside a strip that is always there
    RECT StripRoom() const; // the same with the margin round the windows (shell/screen_air.h): the strip is at the edge itself
    RECT Band() const; // Zone() as far as the cards reach: where no window lies while the strip is out
    void UpdateReserve();
    static UINT ReserveNotice(); // the app bar's callback message
    static constexpr UINT kReserveMessage = WM_APP + 0x5B; // to surface_: UpdateReserve
    MONITORINFO MonitorInfo() const;
    D2D1_RECT_F Box(const Entry& e) const { return StageBoxRect(size_.width, e.y, onRight_); } // the windows' room, content DIP
    int EntryAt(POINT pt) const;
    std::shared_ptr<const WindowPicture> PictureOf(HWND window, const std::wstring& app, std::wstring& cacheKey);
    // Where window j of a card stands at rest, strip DIP; `angle` its turn.
    Pose PoseOf(const Entry& e, size_t j, const WindowPicture& p, float angle) const;
    bool StripPose(HWND window, Pose& pose, bool now = false); // in the strip, flight DIP: where its card is going, or is now
    Pose PlacePose(const RECT& frame) const;  // a window's place on the screen, flight DIP
    D2D1_POINT_2F StripOffset() const;        // strip DIP to flight DIP
    // Come back and up, its picture only fading any more: a minimize may take it.
    bool Landed(HWND window) const
    {
        return std::ranges::any_of(flights_, [window](const Flight& f) { return f.window == window && !f.toStrip && f.restored; });
    }
    bool Flying(HWND window) const
    {
        return std::ranges::any_of(flights_, [window](const Flight& f) { return f.window == window; });
    }
    bool FlyingFromStrip(HWND window) const
    {
        return std::ranges::any_of(flights_, [window](const Flight& f) { return f.window == window && !f.toStrip; });
    }
    bool IsRestoring(HWND window, ULONGLONG now) const;
    void PruneRestoring(ULONGLONG now); // one still down after kSettleMs is told once more
    bool HasPicture(HWND window) const
    {
        auto it = pictures_.find(window);
        return it != pictures_.end() && it->second.picture && it->second.picture->ok;
    }
    bool HasItem(HWND window) const
    {
        return std::ranges::any_of(items_, [window](const TaskItem& t) { return std::ranges::find(t.windows, window) != t.windows.end(); });
    }
    bool InStage(HWND window) const
    {
        return std::ranges::any_of(items_, [this, window](const TaskItem& t) {
            return std::ranges::find(stage_, t.key) != stage_.end() && std::ranges::find(t.windows, window) != t.windows.end();
        });
    }
    bool AdvanceFlight(double now, Flight& f);
    void LookAhead(double now, Flight& f);
    void MoveFlight(double now, Flight& f);
    bool DrawFlight(Canvas& c, Flight& f, double fadeAt, bool layered);
    void PaintFlights(Canvas& c);
    void PaintEntryIcons(Canvas& c, Entry& e, const Pose& front, D2D1_RECT_F box, float slide, float k, float hv, int index, bool live, bool icons = true);
    void DrawPicture(Canvas& c, const WindowPicture& p, const std::wstring& key, const Pose& pose, float opacity, float shadow = 1, bool image = true,
                     int fade = 0);
    static void DrawWithin(Canvas& c, const WindowPicture& p, const std::wstring& key, const Pose& pose, SIZE had, float scale, float opacity);
    void DrawFaded(Canvas& c, const WindowPicture& p, const std::wstring& key, const Pose& pose, const D2D1::Matrix4x4F& m, float opacity, float shadow,
                   int fade);

    TaskModel& tasks_;
    Surface surface_;
    Surface flight_; // over the whole screen while pictures fly
    WindowSnapshots snapshots_, moreSnapshots_;
    std::unordered_map<HWND, bool> snapshotsOf_;
    winrt::com_ptr<IVirtualDesktopManager> desktops_; // the strip shows the current virtual desktop's windows
    bool enabled_ = false, suspended_ = false, onRight_ = false, autoHide_ = false, minimizeToStrip_ = false, dragMerge_ = true, closeButton_ = true,
         scrollWrap_ = true, avoid_ = true, notFullscreen_ = true;
    StageDisplaySavedState suspendedState_;
    int closeHot_ = -1, closePressed_ = -1; // the card whose close button is under the pointer, pressed
    BarEdge barEdge_ = BarEdge::Bottom;
    static constexpr float kBandGap = 14; // from the cards to a window beside them, DIP
    static constexpr float kOverStrip = 10; // a window reaching over the strip by more than that covers it, DIP
    bool reserve_ = true, reserved_ = false, reserving_ = false, reservedRight_ = false; // UpdateReserve
    RECT reservedRect_{}, reservedWant_{}; // granted, and asked for, screen px
    HMONITOR reservedMonitor_ = nullptr;
    std::unordered_map<HWND, RECT> up_; // the stage's windows up on this screen at the last look, and where (px)
    std::unordered_map<HWND, ULONGLONG> restoring_; // unparked without a picture, waiting to finish restoring
    HWND dragWindow_ = nullptr;
    std::wstring dragKey_;
    RECT dragStart_{};
    bool dragOut_ = false;                // the window dragged is over the strip, off its cards: it leaves the set
    motion::Follow outCue_;               // the strip lit for it
    bool arrange_ = true;
    std::unordered_map<HWND, Tile> tiles_;
    std::unordered_map<HWND, Own> own_;
    struct Left {
        Own own;
        RECT rect{}, slot{}, was{}; // as its Tile's
    };
    std::unordered_map<HWND, Left> left_; // out of a set: the size it has of its own, until it has gone back to it
    std::unordered_map<HWND, int> short_; // took less than its place, however often it was put right: so many times
    std::unordered_map<HWND, ULONGLONG> unseen_; // windows their app has hidden, since: closed, once they stay so
    std::unordered_map<HWND, SIZE> least_; // the smallest a window took when it was given less, px
    bool adjust_ = true;
    ULONGLONG overSince_ = 0, partedAt_ = 0; // PartWindows
    bool tightAgain_ = false;              // TendTiles: one takes more room, but not all are there yet
    int parted_ = 0;                       // so often in a row
    RECT laidArea_{}, nextArea_{}, laidScreen_{}; // Refit: FreeArea() as the windows know it, as last seen, and its screen
    POINT laidWork_{};                     // the work area's corner then: WINDOWPLACEMENT counts from it
    double areaTold_ = 0;                  // ClockMs as Windows had been told: another one than expected is soon taken for its last word
    std::function<void()> turnLater_;      // CoverRefit, while the window was just coming back from the last turn of the bars
    bool areaAfter_ = false;               // AreaAfter: nothing is to move as it is
    std::function<void()> areaRelease_;    // RefitAhead: Windows is to know it (LetArea)
    std::vector<std::pair<HWND, RECT>> refitParked_; // and those minimized get their places in it only then: Windows counts them from it
    ULONGLONG areaSince_ = 0;
    void Refit(bool now, bool ahead);
    bool AreaWaits(ULONGLONG now);
    bool AreaFirst() const;
    void KeepArea(std::function<void()> release);
    void TurnLater();
    bool Arrived(const Slide& s) const;
    void LetArea();
    RECT worked_{};         // the work area as last seen, and since when
    ULONGLONG workedAt_ = 0;
    HWND linked_ = nullptr;                // the window laid out the user has hold of
    RECT linkFrame_{};                     // where it was then
    HWND linkOver_ = nullptr;              // whose place it is held over
    ULONGLONG linkOverSince_ = 0;
    Alone alone_;
    std::unordered_map<HWND, bool> tall_;  // the stage's windows up: maximized at the last look
    struct Misfit {
        ULONGLONG since = 0;
        RECT work{};
        int tries = 0;
    };
    std::unordered_map<HWND, Misfit> misfits_; // TendZoomed
    std::unordered_map<HWND, ULONGLONG> looks_; // back from the strip: looked at then, whether there is anything in them
    std::unordered_map<HWND, int> empty_;  // so often in a row there was nothing
    static constexpr ULONGLONG kLookMs = 350;
    HWND lastFront_ = nullptr;             // Watch: the window of the stage in front last
    std::unordered_set<HWND> asked_;       // told twice to come up (PruneRestoring)
    std::unordered_map<HWND, HWND> above_; // LiesOn
    std::vector<HWND> dockedOut_;          // docked at the edge, and seen, at the last look
    std::vector<HWND> dropped_;            // DropCarry: the windows let go, wanted at droppedAt_
    POINT droppedAt_{};
    struct Preview {
        float v[4] = {}, speed[4] = {}; // left, top, right, bottom, flight DIP
        bool carried = false;
    };
    Tiles carryPlan_;
    std::unordered_map<HWND, Preview> preview_;
    double previewShown_ = 0; // 0..1
    D2D1_RECT_F previewBoard_{}; // round all the places, flight DIP
    double previewLast_ = 0;
    std::unordered_map<HWND, RECT> home_; // windows dragged to the strip: their places to come back to, px
    bool carrying_ = false;               // a card carried out of the strip
    Set carryKeys_, carryFrom_;           // what is carried, and the card it is from (all of it, or one icon's)
    Set iconHot_, iconPressed_;           // the icon under the pointer, pressed
    StageFan fan_;
    Set fanIcon_, fanAgain_;              // the icon it is open for; pressed again meanwhile: that closes it
    motion::Follow plucked_;              // taken out: from its place in the card to under the pointer
    float carryDepth_ = 0;                // how far back it lay in the card
    std::optional<D2D1_RECT_F> carrySeen_; // taken out of the fan: its picture there, from the pointer, flight DIP
    std::vector<HWND> carryWindows_;      // front first, as on the card
    POINT pressAt_{};                     // where the card was pressed, content px
    POINT carryAt_{};                     // the pointer, screen px
    D2D1_POINT_2F carryGrab_{};           // the pointer from the front picture's middle, DIP
    // A card carried: each window as it would join the stage (StageDropRect), and where on the front picture
    // the pointer holds it (a fraction of its size from its middle).
    struct CarryWindow {
        SIZE size{};          // its frame's, px (maximized: the size it comes back to)
        bool maximized = false;
        float aspect = 0;     // its picture's
        POINT offset{};       // its frame's middle from the front window's, px
    };
    std::vector<CarryWindow> carryInfo_;
    D2D1_POINT_2F carryGrabFrac_{};
    std::vector<RECT> CarryTargets() const; // where each carried window goes if let go on the stage now, px
    RECT StageArea() const;                 // the work area beside the strip, px
    bool StageHasWindows() const;           // a window of the stage is up on this display
    HWND front_ = nullptr;    // the stage's window in front at the last look
    ULONGLONG frontSince_ = 0; // since when (its picture waits until it has drawn itself)
    bool applied_ = false;             // the settings have said once whether it is on
    std::wstring displayId_;
    HWND raise_ = nullptr;             // to put back on top once the windows coming back have
    bool raiseActivate_ = false;
    HMONITOR monitor_ = nullptr;
    HMONITOR desktopFgMonitor_ = nullptr;
    std::vector<TaskItem> items_;
    Set stage_;                        // the apps on the stage
    std::vector<Set> recent_;          // waiting sets, most recent first
    bool clearing_ = false;           // SetEnabled: no window takes the stage
    ULONGLONG goneUntil_ = 0;         // all put away (SetEnabled, Win+D): the one in front till then is no window asked for
    Set went_, beforeDesktop_;         // minimized last, all at once; on the stage before Win+D
    ULONGLONG wentAt_ = 0;
    std::unordered_map<HWND, Parked> parked_;
    std::unordered_map<HWND, Picture> pictures_;
    std::unordered_map<std::wstring, Placeholder> placeholders_; // by app
    std::unordered_set<std::wstring> issuedWindowKeys_;
    std::unordered_set<std::wstring> issuedPlaceholderApps_;
    std::unordered_set<std::wstring> issuedIconKeys_;
    std::unordered_map<std::wstring, uint64_t> iconVersions_;
    bool shrinkAfterFlight_ = false;
    unsigned pictureGen_ = 0;
    UINT watchMs_ = 0;
    uint64_t seq_ = 0;
    unsigned batch_ = 0; // Flight::batch of the last pick
    std::vector<HWND> warm_; // Warm: still to go
    HWND primed_ = nullptr; // PrimeCover: the window whose cover is drawn ahead
    RECT primedFrame_{};
    std::shared_ptr<const WindowPicture> primedPicture_;
    std::wstring primedKey_;
    // The flight layer is up but unseen (an empty region), and the cover its last frame drew there (none: an
    // empty frame). Shown with another cover on it, it would show that one for a frame: it waits for the
    // flights' own frame (revealOnPresent_).
    bool flightUnseen_ = false, revealOnPresent_ = false, flightsPainted_ = false;
    HWND primedShown_ = nullptr;
    struct Held { // the user's minimize, waiting a moment for a picture of the window
        HWND window = nullptr;
        std::function<void()> release;
        bool zoom = false, docked = false; // maximized or restored instead (CoverZoom)
    } heldMinimize_;
    ULONGLONG downSoon_ = 0, picturedAt_ = 0; // Minimized: looked at often until then; PictureStage: last
    std::vector<std::function<void()>> releases_; // GoDown: minimizes to let go (RunReleases)
    Set pending_;                      // picked in the strip, not in front yet
    ULONGLONG pendingUntil_ = 0;
    StageOpenIntent openIntent_;
    std::unordered_set<HWND> beside_;     // BoxBeside
    std::vector<HWND> excludedWindows_; // windows of excluded apps: never staged, still covering the strip
    std::vector<std::wstring> excluded_ = DefaultStageExcluded();
    std::unordered_set<HWND> higherIntegrityLogged_;

    std::vector<Entry> entries_;
    std::vector<Entry> leaving_;       // cards fading out (picked, or their windows gone)
    std::vector<Flight> flights_;
    LiveWindows lives_; // outlives the slides
    std::unordered_map<HWND, std::shared_ptr<LiveWindow>> soon_; // LiveSoon
    struct Narrow { // one docked at the screen's edge that has been made larger: how it looked before
        HWND window = nullptr;
        std::shared_ptr<const WindowPicture> look;
        std::wstring key;
    } narrow_;
    std::unordered_map<HWND, int> liveBad_;                      // nothing was in its frames, so often
    bool liveOn_ = true, bright_ = false;
    ULONGLONG brightAt_ = 0;
    std::unique_ptr<DockPace> pace_;
    StageCatch catch_;
    std::unordered_map<HWND, std::vector<POINT>> guessMiss_; // clicks that changed nothing (CoverZoom, guess), from its top right corner
    std::vector<Slide> slides_;
    double lastStep_ = 0;
    ULONGLONG lookedAt_ = 0; // TendSlides
    RECT region_{};                    // the window region last set, client px
    RECT rect_{};                      // the strip, screen px: room for Capacity() cards
    D2D1_SIZE_F size_{};               // DIP
    int hover_ = -1, pressed_ = -1, dragHover_ = -1;
    StageScroll scroll_;
    size_t scrollCount_ = 0;
    bool tracking_ = false, inside_ = false;
    // Out (or on its way out) of the screen's edge; the cards slide out one after the other.
    bool shown_ = false;
    float revealFrom_ = 0;
    double revealStart_ = 0;
    // A window called over the strip's place (auto-hidden, or the window is maximized): from its landing on the strip is under
    // it, and slides away there, not over it.
    void YieldStrip(HWND window);
    void YieldStripToStage(); // to those that stand there already, or came without a flight
    void StripOnTop();
    ULONGLONG yields_ = 0; // till when a pick makes it yield
    bool sunk_ = false;
    StagePeek peek_;                   // shown over the stage because the pointer asked
    ULONGLONG watchedAt_ = 0, buttonAt_ = 0; // Watch: last, and with a button down last
    StageDesktopStowState desktopStow_{};
    bool pressSeen_ = false, pressOnDesktop_ = false; // Watch: a mouse button held, and pressed on the desktop
    bool covered_ = false;
    ULONGLONG coveredAt_ = 0;
    ULONGLONG sunkAt_ = 0, snapAt_ = 0, straysAt_ = 0; // Watch: stage_order::SinkDesktop, window_snap::Look, TendStrays
    std::mutex actionLock_;
    std::condition_variable actionCv_;
    std::deque<Action> actions_;
    bool actionStop_ = false;
    std::thread actionWorker_;
    StageGlide glide_; // last: its thread ends first
};

} // namespace wuyou
