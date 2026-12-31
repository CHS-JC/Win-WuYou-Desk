// The genie effect, as macOS minimizes (setting genieMinimize): a window going down pours into its icon on
// the bar, its sides bending towards the icon while the picture slides down into it, the rows nearest the
// bar first; one the bar restores pours back out of its icon the same way and dissolves into the window.
// A minimized window has nothing to show, so a picture of the window in front is taken once it has settled
// there (at each size it takes), fresher ones while the pointer is near its caption buttons (where a
// minimize comes from), at its monitor's resolution, as Work&Flow keeps its pictures, and one as its
// minimize button is pressed unless one was taken a moment ago; otherwise one every few seconds while it is
// used, as each one has the app draw itself once more. Win+Down goes as the bar's click does (OnKey); a window
// that goes down any other way (Win+M, its menu, the app itself) pours from the picture there is. While a window is in front, the press and the release of its
// minimize button (WM_NCHITTEST says HTMINBUTTON) go through KeyboardHook's left-button gate, whatever the window's size: the release waits, a frame or two,
// until the picture covers the window, and only then reaches the app, so the window goes down under its picture, never a frame before. Windows' own minimize
// animation is turned off (DWMWA_TRANSITIONS_FORCEDISABLED) for that window just then and back on once it is down, so its other animations (maximize, snap,
// restore) stay Windows' own. Apps drawing their own caption buttons (no HTMINBUTTON) are held while the pointer is at their buttons, as there is no telling
// which one is pressed. The bar's own click takes a fresh picture first. Windows Work&Flow flies itself are left to it.
#pragma once

#include "render/genie_mesh.h"
#include "render/genie_renderer.h"
#include "ui/surface.h"
#include "ui/window_snapshot.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace wuyou {

// Ref-counted DWM transition-disable lease so nested holds/flights preserve the prior DWM state.
class GenieTransitionLeases {
public:
    template<class QueryFn, class SetFn> void Acquire(HWND window, QueryFn&& queryDisabled, SetFn&& setDisabled)
    {
        if (!window)
            return;
        Lease& lease = leases_[window];
        if (lease.count++ == 0) {
            BOOL prior = FALSE;
            if (!std::forward<QueryFn>(queryDisabled)(window, prior))
                prior = FALSE;
            lease.priorDisabled = prior;
            std::forward<SetFn>(setDisabled)(window, true);
        }
    }

    template<class IsValidFn, class SetFn> void Release(HWND window, bool restoreAttribute, IsValidFn&& isValid, SetFn&& setDisabled)
    {
        if (!window)
            return;
        const auto it = leases_.find(window);
        if (it == leases_.end())
            return;
        if (--it->second.count > 0)
            return;
        const BOOL priorDisabled = it->second.priorDisabled;
        leases_.erase(it);
        if (restoreAttribute && std::forward<IsValidFn>(isValid)(window))
            std::forward<SetFn>(setDisabled)(window, priorDisabled != FALSE);
    }

    template<class SkipFn, class IsValidFn, class SetFn> void Clear(SkipFn&& skip, IsValidFn&& isValid, SetFn&& setDisabled)
    {
        for (const auto& [window, lease] : leases_)
            if (!skip(window) && isValid(window))
                setDisabled(window, lease.priorDisabled != FALSE);
        leases_.clear();
    }

    bool Contains(HWND window) const { return leases_.contains(window); }
    int Count(HWND window) const
    {
        const auto it = leases_.find(window);
        return it == leases_.end() ? 0 : it->second.count;
    }
    bool Empty() const { return leases_.empty(); }

private:
    struct Lease {
        int count = 0;
        BOOL priorDisabled = FALSE;
    };
    std::unordered_map<HWND, Lease> leases_;
};

// Drains pending restore callbacks and flight transition leases once before clearing flights.
template<class FlightRange, class IsValidFn, class ForgetFn, class ReleaseLeaseFn>
std::vector<std::function<void()>> DrainGenieShutdownRestores(FlightRange& flights, IsValidFn&& isValid, ForgetFn&& forgetImage, ReleaseLeaseFn&& releaseLease)
{
    std::vector<std::function<void()>> restores;
    for (auto& f : flights) {
        forgetImage(f.key);
        if (f.restore) {
            std::function<void()> restore = std::exchange(f.restore, nullptr);
            if (f.window && isValid(f.window))
                restores.push_back(std::move(restore));
        }
        if (f.restoreTransitions) {
            f.restoreTransitions = false;
            releaseLease(f.window);
        }
    }
    flights.clear();
    return restores;
}

// Prepares overlay and timer resources before queuing a hardware flight; on failure, releases the window and runs `cb` once.
template<class EnsureOverlayFn, class StartTimerFn, class ReleaseFn, class LogFn> inline bool
PrepareHardwareFlightLaunch(std::function<void()>& cb, EnsureOverlayFn&& ensureOverlay, StartTimerFn&& startTimer, ReleaseFn&& release, LogFn&& logFailure)
{
    if (!std::forward<EnsureOverlayFn>(ensureOverlay)()) {
        std::forward<LogFn>(logFailure)(L"genie: overlay creation failed; completing flight callback immediately");
        std::forward<ReleaseFn>(release)();
        if (cb)
            std::exchange(cb, nullptr)();
        return false;
    }
    if (!std::forward<StartTimerFn>(startTimer)()) {
        std::forward<LogFn>(logFailure)(L"genie: state timer setup failed; completing flight callback immediately");
        std::forward<ReleaseFn>(release)();
        if (cb)
            std::exchange(cb, nullptr)();
        return false;
    }
    return true;
}

class GenieMinimize {
public:
    // target: the icon of the window's app on a bar (screen px), else none; skip: a window another
    // animation owns.
    GenieMinimize(HINSTANCE instance, std::function<std::optional<RECT>(HWND)> target, std::function<bool(HWND)> skip);
    ~GenieMinimize();
    GenieMinimize(const GenieMinimize&) = delete;
    GenieMinimize& operator=(const GenieMinimize&) = delete;

    void SetHardwareHost(GenieHost* host);
    void SetEnabled(bool on);
    void SetTiming(double flightMs, double dissolveMs);
    // genieQuality. Sharp (a desktop's): the pictures of windows not in front, the minimized ones among them,
    // kept whole, at the screen's resolution (a 4K window's came back out of its icon from a 2560 px picture,
    // soft for a moment), in a larger budget, and a sharper stand-in. Otherwise (a laptop's) smaller ones, in
    // less memory.
    void SetSharp(bool sharp);
    void Minimizing(HWND window); // EVENT_SYSTEM_MINIMIZESTART
    void CameUp(HWND window);     // EVENT_SYSTEM_MINIMIZEEND: one not poured out of its icon is noted in the log
    void Foreground() // EVENT_SYSTEM_FOREGROUND: the new front window held at once, not on the next watch
    {
        if (enabled_)
            Watch();
    }
    // The bar's click (TaskModel::SetWindowSteps): `minimize` runs once a fresh picture of the window is at
    // hand; `restore` runs when the window has poured back out of its icon. False: not for the genie.
    bool Minimize(HWND window, std::function<void()> minimize);
    // A window starts pouring into its icon or out of it: `rise(window, holdMs, pourMs)` brings an
    // auto-hidden bar up for the flight (`holdMs`, the flight and a moment after), so it never pours into
    // thin air, and raises the icon a little while the window pours (`pourMs`), so the eye finds which one.
    void SetRise(std::function<void(HWND, double, double)> rise) { rise_ = std::move(rise); }
    // A window has poured out of its icon and is about to come up: `land(window)` has a bar it will lie
    // over go now (the ms it takes; 0: none), and its picture stays over it until then.
    void SetLand(std::function<double(HWND)> land) { land_ = std::move(land); }
    // The edge of the screen the bar with `window`'s icon sits on: its window pours that way, as macOS pours
    // every window down into a Dock at the bottom (GenieDirectionToward). None: guessed from where it lies.
    void SetDock(std::function<std::optional<GenieDirection>(HWND)> dock) { dock_ = std::move(dock); }
    // `icon(window, px)`: its app's icon about `px` across (empty: none at hand), for the stand-in a window with
    // no picture of it pours out with (StandIn).
    void SetStandInIcon(std::function<IconImage(HWND, int)> icon) { standInIcon_ = std::move(icon); }
    // A window `skip` names (another animation owns it) still has the gate on its caption buttons: its
    // minimize button's release waits until `handOff(window, release)` has it covered, which then runs
    // `release` (false: it goes at once). Work&Flow covers its windows this way. `prime(window)`: the pointer
    // is near that window's minimize button (null: near none), for the cover to be made ready ahead.
    void SetHandOff(std::function<bool(HWND, std::function<void()>)> handOff, std::function<void(HWND)> prime = {})
    {
        handOff_ = std::move(handOff);
        handPrime_ = std::move(prime);
    }
    // Its maximize button's release, and the second click of a double click on its title bar, wait likewise until `zoom` has
    // that window covered (false: they go at once).
    // soon: a button that may do that is pressed, its release is still to come.
    void SetZoom(std::function<bool(HWND, std::function<void()>, bool guess)> zoom, std::function<void(HWND)> soon = {})
    {
        zoom_ = std::move(zoom);
        zoomSoon_ = std::move(soon);
    }
    bool Restore(HWND window, std::function<void()> restore);
    // The bar's click on an app whose window is open behind others: a fresh picture of it pours out of the
    // icon to where the window is, and `raise` brings it to the front as it lands (as a restore does), so it
    // grows out of its icon. False: not for the genie (a game, no icon), raised at once by the caller.
    bool Forward(HWND window, std::function<void()> raise);
    void SignalSnapshotStop() { snapshots_.SignalStop(); }
    bool WaitSnapshotStop(DWORD timeoutMs) const { return snapshots_.WaitStop(timeoutMs); }
    // Another animation brings `window` back itself (Alt+Tab: its picture grows out of its card to its place):
    // Windows' own animations off for it while `on`, counted with the genie's own holds so neither undoes the other.
    void Quiet(HWND window, bool on);
    // The picture of `window` kept for its minimize (as it last looked in front), if there is one.
    std::shared_ptr<const WindowPicture> KeptPicture(HWND window)
    {
        const auto hit = window ? LookupCachedPicture(window) : std::nullopt;
        return hit ? hit->picture : nullptr;
    }
    // ... if it is newer than `than` (GetTickCount64). `full`: the window's size then, px.
    std::shared_ptr<const WindowPicture> KeptPicture(HWND window, ULONGLONG than, SIZE& full)
    {
        const auto meta = pictureMeta_.find(window);
        if (meta == pictureMeta_.end() || meta->second.taken <= than)
            return nullptr;
        const auto hit = LookupCachedPicture(window);
        if (!hit)
            return nullptr;
        full = SIZE{hit->frame.right - hit->frame.left, hit->frame.bottom - hit->frame.top};
        return hit->picture;
    }

private:
    friend struct GenieMinimizeTestAccess;
    struct PictureMeta {
        WindowSnapshotKey key;
        ULONGLONG taken = 0; // asked for or taken
        RECT frame{};        // where the window was, screen px
        uint64_t pictureId = 0;
        bool poured = false; // went down into its icon (else it went down another way: Windows animated it)
        RECT probed{};       // the frame its caption buttons were hit-tested at (ProbeButtons)
        ULONGLONG probedAt = 0;
        bool hitButtons = false; // its minimize button answers WM_NCHITTEST (HTMINBUTTON): the gate knows it (minButton)
        // Its minimize button as the probe found it, px from the frame's top right (left and right below 0):
        // empty if none answered so. A press there counts as on it when the app is slow to say (File Explorer).
        RECT minButton{};
        ULONGLONG resizedAt = 0; // its size last changed (a picture waits until it has settled)
        unsigned tries = 0;      // pictures asked for in a row without one of its size coming
        uint64_t shrunkFrom = 0; // the picture (pictureId) last looked at for keeping smaller (Watch)
        bool higherIntegrity = false, integrityChecked = false; // the app runs as administrator
        unsigned shrinkGen = 0;  // the smaller copy of it asked for (WindowSnapshots::RequestShrink)
    };
    // KeyboardHook's left-button gate, shared with the hook thread (which may still be in it as it is
    // cleared): a press in `zone` is posted, and a release in it after one waits for OpenGate.
    struct ButtonGate {
        std::mutex lock;
        HWND notify = nullptr; // surface_: WM_GENIE_PRESS, WM_GENIE_RELEASE
        RECT zone{};           // the window's caption buttons, screen px
        RECT title{};          // its title bar beside them: a second click there is held as well (empty: none)
        POINT titleAt{};       // hook thread: the last press there, and when
        ULONGLONG titleMs = 0;
        bool pressedIn = false; // hook thread: the last press was in the zone
        uint32_t seq = 0;      // the release waiting (OpenGate)
        uint32_t zoneGen = 0;  // bumped as the zone moves to another window
        uint32_t pressGen = 0; // zoneGen at the last press
        POINT pressAt{};       // where the last press was
        HANDLE released = nullptr;
        ButtonGate() = default;
        ButtonGate(const ButtonGate&) = delete;
        ButtonGate& operator=(const ButtonGate&) = delete;
        ~ButtonGate()
        {
            if (released)
                CloseHandle(released);
        }
    };
    struct CachedPictureHit {
        std::shared_ptr<const WindowPicture> picture;
        RECT frame{};
        uint64_t pictureId = 0;
    };
    struct Flight {
        std::shared_ptr<const WindowPicture> picture;
        std::wstring key;
        RECT from{}, to{}; // screen px
        double startMs = 0; // 0: from its first frame on screen
        HWND window = nullptr;
        std::function<void()> restore; // set: out of the icon, then this
        bool restoreDue = false;
        bool restoreTransitions = false;
        double flightMs = kGenieFlightMs;
        double dissolveMs = kGenieDissolveMs;
        std::optional<GenieDirection> dock; // SetDock, at launch
    };
    struct HardwareFlight {
        uint64_t id = 0;
        uint64_t pictureId = 0;
        std::shared_ptr<const WindowPicture> picture;
        RECT from{}, to{};
        HWND window = nullptr;
        bool isRestore = false;
        bool restoreTransitions = false;
        bool holdPrimed = false;
        double phaseStartMs = 0.0;
        double flightMs = kGenieFlightMs;
        double dissolveMs = kGenieDissolveMs;
        bool turned = false; // a minimize turned back into a restore (#300): it holds the window as a minimize does
        double launchedMs = 0.0; // for the log: its first frame, how long after
        bool framed = false;
        bool gated = false;     // over its window, unbent, until it goes down (its minimize button's release, the bar's click)
        bool confirmed = false; // ... and the window went down (else it is dropped: the app did not minimize)
        double goingAtMs = 0.0; // ... Windows said that it goes down (Minimizing)
        double goneAtMs = 0.0;  // ... and it was first seen off the screen (SettleCovered)
        double clearAtMs = 0.0; // a restore's picture stays at least until then (a bar going from under it)
        std::optional<GenieDirection> dock; // SetDock, at launch
        // A restore: when its window was told to come up, and whether it has been seen drawn since (a
        // picture of it that is not blank: browsers come up blank for a moment), looked for every so often.
        double askedAtMs = 0.0;
        bool drawn = false, probing = false;
        double probeAtMs = 0.0;
        int probes = 0;
    };

    static LRESULT CALLBACK OverlayProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void EnsureOverlayWindow();
    void DestroyOverlayWindow();
    bool OnMessage(UINT m, WPARAM w, LPARAM l);
    bool OnTimer(UINT_PTR id);
    void DownByKey(HWND window, bool all);
    void TakeSmaller(WindowSnapshots::Result& r);
    void TakePicture(WindowSnapshots::Result& r); // WM_GENIE_PICTURE: kept, and whatever waited for it goes on
    void NoteFront(const wchar_t* why) const;
    HWND FrontWindow();
    void SetFront(HWND root, ULONGLONG now);
    void ForgetGone(HWND front);
    void WatchButtons(HWND root, PictureMeta& meta, bool settled, ULONGLONG now);
    void FreshPicture(HWND root, PictureMeta& meta, bool fits, ULONGLONG freshMs, bool nearButtons, ULONGLONG now);
    void DownUnderPicture(HWND window);
    void DownUnheld(HWND window);
    void Watch();                                              // kWatchTimer: the window in front, its picture, its animations
    void Release(HWND window, bool restoreTransitions = true); // its own animations back (unless another owner took it)
    void Hold(HWND window);                                    // its own animations off
    void AcquireTransitions(HWND window);
    void ReleaseTransitions(HWND window, bool restoreAttribute);
    std::optional<CachedPictureHit> LookupCachedPicture(HWND window);
    std::optional<CachedPictureHit> StandIn(HWND window); // a minimized window with no picture of it: its icon on a plain panel
    bool HasActiveHardwareMinimize(HWND window) const;
    RECT FlightBounds(const RECT& fallback) const;
    RECT HardwareFlightBounds() const;
    void Arm(const RECT& frame); // the layer on the flights' monitor(s), empty, for a while
    void Prime(HWND window);     // hardware: its flight's layer, swap chain and picture ready on the GPU, for a while
    void Unprime();
    void PlaceOverlay(const RECT& bounds);
    void Shutdown();
    void Launch(Flight f);
    void LaunchHardwareFlight(HWND window, const CachedPictureHit& hit, const RECT& to, std::function<void()> cb, bool isRestore, bool waitForCover,
                              double coverTimeoutMs = -1.0);
    PictureMeta& EnsureProcessMeta(HWND window, const WindowSnapshotKey& key);
    std::vector<std::function<void()>> DrainHardwareFlights();
    void PublishHardwareFlights();
    void TickHardwareFlights(double nowMs);
    void LookAtRestored(const std::vector<GenieFlightFrame>& frames, double nowMs);
    void SettleCovered(double nowMs);
    void NewPhase(HardwareFlight& hf, GenieFlightPhase phase, double nowMs, std::vector<uint64_t>& landed);
    void NoteAsked(const std::vector<uint64_t>& landed, double nowMs);
    bool DropLanded(const std::vector<GenieFlightFrame>& frames);
    void OnHardwareFramePresented(uint64_t flightId, uint64_t epoch, bool pourFinished);
    void OnHardwareDeviceLost(uint64_t epoch);
    void CancelHardwareFlights();
    void RunPending();            // the bar's minimize, its picture taken (or not in time); then the next queued
    void RunPendingOne();
    void Rise(HWND window) const; // its bar up for the flight (rise_)
    void SetGate(HWND window, const RECT& zone); // the left-button gate on `window`'s caption buttons; nullptr: none
    void OnTitleClick(uint32_t seq, POINT pt);   // WM_GENIE_TITLE: the second click on the title bar
    void OnPress(POINT pt);                      // WM_GENIE_PRESS
    void OnRelease(uint32_t seq, POINT pt, bool late = false); // WM_GENIE_RELEASE: cover the window, then let the release go
    bool CoverForRelease(HWND window, uint32_t seq); // its picture over it, the release let go once it shows
    void RunDeferredCover();                     // the picture asked for at the press came (or kDeferTimer: not in time)
    bool PictureFits(HWND window);               // a picture of `window` at hand, of its size now
    // `pt` is on `window`'s minimize button: as it says (`live`, CaptionHit), or, where it gives no other
    // caption button (no answer in time, or one from the wrong window of its own), where the probe found it.
    bool OnMinButton(HWND window, POINT pt, int live);
    // A release at `pt` after a press on the minimize button is on it too (Windows minimizes only then): where
    // the probe found it, not asked again (the release waits on this); else as the app says.
    bool ReleasedOnMin(HWND window, POINT pt);
    static bool AmongOwnButtons(HWND window, POINT pt);
    void OpenGate(uint32_t seq) const;
    void ProbeButtons(HWND window, PictureMeta& meta);
    void HandOffGate(HWND window, PictureMeta& meta, bool settled, ULONGLONG now);
    void Pace(bool nearButtons); // the watch timer: quick with the pointer near the buttons, slow elsewhere
    void RunRestores();           // flights out of the icon that have landed
    void Paint(Canvas& c);
    bool PaintOne(Canvas& c, Flight& f); // true: done
    void PaintFlight(Canvas& c, const Flight& f, float t, float alpha);

    HINSTANCE instance_ = nullptr;
    Surface surface_; // D2D fallback layer when no hardware GenieHost is attached
    HWND hwOverlay_ = nullptr;
    GenieHost* hardwareHost_ = nullptr;
    uint64_t hardwareEpoch_ = 1;
    WindowSnapshots snapshots_;
    std::function<std::optional<RECT>(HWND)> target_;
    std::function<bool(HWND)> skip_;
    std::function<bool(HWND, std::function<void()>)> handOff_;
    std::function<bool(HWND, std::function<void()>, bool guess)> zoom_;
    std::function<void(HWND)> zoomSoon_;
    std::function<void(HWND)> handPrime_;
    HWND handPrimed_ = nullptr; // the window handPrime_ was last told of
    bool HandedOff(HWND window) const { return window && handOff_ && skip_ && skip_(window); }
    void PrimeHanded(HWND window);
    std::function<void(HWND, double, double)> rise_;
    std::function<double(HWND)> land_;
    std::function<std::optional<GenieDirection>(HWND)> dock_;
    std::function<IconImage(HWND, int)> standInIcon_;
    bool enabled_ = false;
    bool sharp_ = false; // SetSharp
    int LargeMax(HWND h) const; // a picture of `h` at most this many px either way
    HWINEVENTHOOK hook_ = nullptr, fgHook_ = nullptr;
    HWND front_ = nullptr, held_ = nullptr; // the window in front; the one whose animations are off
    HWND wasFront_ = nullptr;               // the one in front before it
    static bool OnKey(void* context, DWORD vk, DWORD scan, bool extended, bool down, bool injected, ULONG_PTR extraInfo);
    void EndAllDown();
    HWND allDown_ = nullptr; // in front as Win+M was pressed
    std::atomic<HWND> keyWindow_{nullptr};  // Win+Down on it is the genie's (OnKey); the hook thread reads it
    bool keyKept_ = false;                  // the arrow is down, kept from Windows; the hook thread's
    int keyToken_ = 0;
    HWND seen_ = nullptr;                   // the window last seen in front, whichever (NoteFront)
    bool newSeen_ = false;                  // ... since the last watch
    ULONGLONG frontSince_ = 0;
    WindowPictureCache pictureCache_;
    std::unordered_map<HWND, PictureMeta> pictureMeta_;
    uint64_t nextPictureGen_ = 0;
    uint64_t nextPictureId_ = 0;
    std::vector<Flight> flights_;
    std::vector<HardwareFlight> hwFlights_;
    GenieFlightStateMachine stateMachine_;
    unsigned flightGen_ = 0;
    HWND pending_ = nullptr; // the bar's minimize, waiting for its picture
    HWND primed_ = nullptr;  // Prime()d, until primedUntil_ (GetTickCount64)
    uint64_t primedPicture_ = 0;
    RECT primedBounds_{};
    ULONGLONG primedUntil_ = 0;
    std::function<void()> pendingMinimize_;
    uint64_t nextSnapshotRequestId_ = 0, pendingRequestId_ = 0; // the picture pending_ waits for
    std::vector<std::pair<HWND, std::function<void()>>> queued_; // the bar's minimizes after the pending one (an app's windows)
    unsigned nextShrinkGen_ = 0;
    ULONGLONG backScanAt_ = 0; // PictureBackground: when open windows are looked at next
    bool InFlight(HWND window) const;
    void KeepSmaller(HWND front);
    void PictureBackground(HWND front);
    HWND forward_ = nullptr;           // Forward: the window waiting for its fresh picture
    std::function<void()> forwardStep_; // ... and what brings it to the front
    void RunForward();
    GenieTransitionLeases transitionLeases_;
    double flightMs_ = kGenieFlightMs;
    double dissolveMs_ = kGenieDissolveMs;
    double eventMs_ = 0; // when the last minimize came, for the log
    std::shared_ptr<ButtonGate> gate_;
    HWND gateWindow_ = nullptr; // the gate is set on its buttons
    int pressHit_ = HTNOWHERE;  // what the last press in the gate's zone hit
    double pressPictureMs_ = 0; // a picture asked for at that press (none at hand), ClockMs
    struct DeferredCover {
        HWND window = nullptr;
        uint32_t seq = 0;
        double atMs = 0;
    };
    DeferredCover deferred_; // a release waiting for the picture asked for at its press
    UINT watchMs_ = 0;          // the watch timer's interval now: quicker with the pointer near the buttons
};

} // namespace wuyou
