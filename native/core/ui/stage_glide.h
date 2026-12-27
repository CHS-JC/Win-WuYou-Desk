// Windows on the stage going to another place there, or following the one the user sizes: the windows themselves, a
// step each frame, so that each app lays itself out as it grows or shrinks, as when it is sized by hand.
//
// On a thread of its own, in step with the screen. The steps are posted to the apps, never waited for; a window gets its
// next one when it has taken the last (StagePace), straight to where it should be by then: a slow app takes fewer
// steps, and none lags behind a queue of old ones.
#pragma once

#include "ui/stage_arrange.h"
#include "ui/stage_live.h"

#include <windows.h>

#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>
#include <unordered_map>
#include <vector>

namespace wuyou {

// When a window may have its next step.
struct StagePace {
    static constexpr double kLeastMs = 7; // between two: an app draws only once nothing else waits for it
    static constexpr double kWaitMs = 60, kMostMs = 500;

    RECT before{}, sent{};
    double at = 0, cost = 0, wait = kWaitMs;
    bool waiting = false;

    // `is`: where the window is (its window rectangle), as `sent`.
    bool Ready(const RECT& is, double now)
    {
        if (waiting) {
            const bool taken = EqualRect(&is, &sent) || !EqualRect(&is, &before); // all of it, or as much as it takes
            if (!taken && now - at < wait)
                return false;
            waiting = false;
            wait = taken ? kWaitMs : std::min(wait * 2, kMostMs); // not answering: asked less and less
            cost = taken ? cost * 0.6 + (now - at) * 0.4 : cost;
        }
        return now - at >= std::max(kLeastMs, cost * 1.4); // a rest for the app, or what it still has to draw piles up
    }
    void Sent(const RECT& is, const RECT& to, double now) { before = is, sent = to, at = now, waiting = true; }
};

class StageGlide {
public:
    struct Linked {
        HWND window = nullptr;
        StageTile tile;
        RECT slot{};
    };
    // What comes after a glide, and before it: a maximized window is an ordinary one while it is laid out.
    struct End {
        bool maximize = false;
        RECT normal{}; // WINDOWPLACEMENT's rcNormalPosition of the maximized one
        std::optional<RECT> border; // of a maximized one, once it is an ordinary window again; none: as Windows gives them
    };

    static constexpr double kRevealMs = 60;
    static constexpr double kClearMs = 70; // after it has been given back wholly (ClearFor) Windows shows it for sure

    StageGlide(HWND notify, UINT message); // posted when all is still
    ~StageGlide();
    StageGlide(const StageGlide&) = delete;
    StageGlide& operator=(const StageGlide&) = delete;

    void To(HWND window, const RECT& frame, double ms, const End& end);
    void Stop(HWND window);
    void StopAll();
    bool Moving(HWND window) const;
    bool Any() const;
    bool Target(HWND window, RECT& frame) const;

    // Its picture is over it: unseen (shell/stage_veil.h), at its new place at once, until Reveal().
    void Under(HWND window, const RECT& frame, const End& end);
    void Unfold(HWND window, const RECT& frame); // minimized: up again there, unseen, without the keys; as Under() from then on
    void Hide(HWND window);           // unseen where it is: it is about to change its size itself (SizedFor: since it has)
    void Again(HWND window);          // the same for one that is on its way already, beside the screens or unseen: back at its place first
    void WasVeiled(HWND window);      // unseen already, by another thread: looked after from here
    // Where its frame is to be once it is up (none: wherever it comes): put right while nobody sees it yet.
    void Expect(HWND window, const std::optional<RECT>& frame);
    void Within(const RECT& area);    // one that takes more than it is given is moved so that it does not reach over this
    bool Veiled(HWND window) const;
    bool Unveilable(HWND window) const; // it was to be unseen and cannot be: no use waiting for it
    double SizedFor(HWND window) const; // ms it has had its new place; -1: not yet
    void Reveal(HWND window, bool atOnce = false);
    void RevealDown(HWND window);     // once it is minimized
    void RevealAll();
    double ClearFor(HWND window) const; // ms since it was given back wholly, nothing of ours on it any more; -1: not yet
    void Await(HWND window);            // Hide: it is about to do it only now, its time begins anew
    void Listen(HWND window);           // has it come to what it was sent (Listened)?
    bool Listened(HWND window) const;

    // Beside the screens but for a corner, and seen there, while what it shows is drawn elsewhere (ui/stage_follow.cpp):
    // `size` of its frame at once, others as they are asked for, until it goes to its place. to: where that is, its frame;
    // none: where it is now. One that is unseen (Hide, Under) is seen again once it is there.
    void Aside(HWND window, const StageAsidePlace& place, SIZE size, const std::optional<RECT>& to);
    void Size(HWND window, SIZE frame);
    void Home(HWND window, const RECT& to);
    void Land(HWND window, bool unseen = false); // to its place, its last size with it; unseen: as after Under()
    bool HomeOf(HWND window, RECT& frame) const; // while it is Away: its place
    bool Away(HWND window) const;       // it is, or it is back and not given back yet (Reveal)
    double AsideFor(HWND window) const; // ms it has been there, seen; -1: not yet
    double LandedFor(HWND window) const; // ms it has been back; -1: not yet
    bool PlaceMoved(HWND window, RECT& frame); // once: something else put it elsewhere meanwhile, where it belongs now

    // One pixel less, and back: an app built on Chromium that came back empty from being minimized (a known fault of
    // theirs) draws itself again only once its size changes. Done by itself for those coming back unseen.
    void Nudge(HWND window);
    static bool Chromium(HWND window);
    // Told to go down (minimized) or to come up: posted, so an app that is busy does it later. Until it has, whether it is
    // minimized says nothing about where it will be. For any thread.
    void Told(HWND window, bool up);
    bool ComingUp(HWND window) const;
    bool GoingDown(HWND window) const;
    // It draws all of itself once more. Beside the screens Windows leaves out what no screen shows, and tells nobody.
    static void Redraw(HWND window) { RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN); }

    // While the user sizes links[k]: the others follow each frame (StageResize).
    void Link(std::vector<Linked> links, size_t k, const RECT& from, const RECT& area, LONG gap);
    bool Unlink(); // true: it was sized (not only moved)

    // The user has hold of a maximized window's edge (x: -1 left, 1 right; y: -1 top, 1 bottom), at `at`: Windows sizes it only as
    // it is let go. It goes along from here, an ordinary window once the mouse has moved, until Drop(). True: it was sized.
    void Grab(HWND window, const RECT& frame, POINT at, int x, int y);
    bool Drop(HWND window);

    void Learn(HWND window); // asks for the least size it accepts, once
    SIZE Least(HWND window) const;
    SIZE Most(HWND window) const; // 0: any
    // It was asked for this size (of its frame) again and again on its way, and kept a larger one: no use asking once more.
    bool Refused(HWND window, SIZE frame) const;
    bool OneSize(HWND window) const; // it accepts no other than it has, whatever border it shows (a sign-in box)
    void Forget(HWND window);

private:
    struct Job {
        RECT from{}, to{};
        double start = -1, ms = 0;
        End end;
        bool follow = false;  // no way of its own: there as soon as it can
        bool opened = false;  // looked at (its borders), no longer maximized
        double openAt = -1, upAt = -1;
        bool last = false;    // its last step is sent
        double lastAt = 0;
        int asked = 0;        // and again, so often
        RECT border{};        // its window rectangle against its frame
        bool bordered = false;
        StagePace pace;
    };

    // Unseen windows, and what is to be done to them (off the lock: their apps are asked).
    struct Veil {
        double since = 0, sized = -1, reveal = -1;
        RECT to{}; // empty: any
        bool on = false, down = false, never = false;
        bool still = false; // Hide: `to` is where it was last
        bool came = false;  // from being minimized
        bool coming = false; // Again: not back at `to` yet
        int asked = 0;       // put right so often, the last time at askedAt
        RECT before{};       // where it was then
        double askedAt = 0, comesAt = 0; // came: since when it is on its way up
    };
    struct Order {
        HWND window = nullptr;
        bool under = false; // else: given back
        RECT to{};
        End end;
        bool unfold = false;
        bool still = false; // no other place
        bool home = false;  // from beside the screens: `to` is its window rectangle
    };
    struct Beside { // Aside
        StageAsidePlace place;
        SIZE want{};
        std::optional<RECT> to;
        RECT home{}, border{}; // its window rectangle where it belongs; against its frame
        RECT normal{};         // where it belongs as an ordinary window, if it was maximized
        double since = 0, at = -1, landing = -1, landed = -1;
        double told = 0; // when it was last asked for a size, or told to come back
        bool opened = false, given = false, zoomed = false, moved = false;
        LONG_PTR style = 0; // has it a title bar
        std::optional<std::pair<RECT, RECT>> windowed; // home and border before it went full screen
        int again = 0; // asked for the same size
        RECT work{};   // of its screen, as last seen
        double workedAt = -1e9; // and since when it is that
        RECT pulled{}; // where its app put it by itself (Pulled)
        double from = 0; // not before (Heed)
        StagePace pace;
    };
    struct Back { // minimized, maximized or restored beside the screens: looked after for a moment (stage_aside::Settle)
        RECT normal{};
        double since = 0, at = 0;
    };
    struct Push { // Nudge
        double at = -1, still = -1; // still: it has answered, and had the size `was` since
        double since = -1, next = 0;
        RECT was{};
    };
    // Has the app come to its messages (twice: what it was told lies among them) since it was asked? One that has not is
    // busy: it is waited for, not asked again and again.
    void Ask(HWND window, int answers = 2);
    void SendAsks(std::unique_lock<std::mutex>& lock);
    bool Heard(HWND window) const;
    static void CALLBACK OnHeard(HWND window, UINT message, ULONG_PTR self, LRESULT);
    static bool Pulled(HWND window, Beside& b, const RECT& is, double now);
    static bool Place(HWND window, const RECT& to, const End& end, bool unfold);
    void Cover(HWND window, const RECT& frame, const End& end, bool unfold);
    void ObeyNow(std::unique_lock<std::mutex>& lock);
    void HeedNow(std::unique_lock<std::mutex>& lock);
    void StepVeils(double now);
    bool PutRight(HWND window, Veil& veil, const RECT& is, double now); // false: as good as it gets
    void NoteTaken(HWND window, const RECT& asked, const RECT& is);     // frames
    void StepBeside(double now);
    bool StepOne(HWND window, Beside& b, double now); // false: no longer beside
    void StepBacks(double now);
    void StepNudges(std::unique_lock<std::mutex>& lock);

    void Run();
    void Tick(double now);
    bool Step(HWND window, Job& job, double now); // false: done
    void StepLink();
    void StepGrab();
    bool Leads() const { return !links_.empty() || grabbed_.window; } // more to come for those that follow
    void LearnNow(std::unique_lock<std::mutex>& lock);

    HWND notify_;
    UINT message_;
    mutable std::mutex lock_;
    std::condition_variable wake_;
    std::unordered_map<HWND, Job> jobs_;
    std::vector<Linked> links_;
    size_t held_ = 0;
    RECT heldFrom_{}, heldLast_{}, heldBorder_{}, area_{};
    LONG gap_ = 0;
    bool sized_ = false, stop_ = false;
    struct Grabbed {
        HWND window = nullptr;
        RECT frame{};
        POINT at{};
        int x = 0, y = 0;
        bool sized = false;
        double upAt = -1; // the button is up, and nobody has said it was let go
    } grabbed_;
    std::vector<HWND> ask_, heed_;
    std::unordered_map<HWND, Veil> veils_;
    std::unordered_map<HWND, Beside> beside_;
    std::vector<Order> orders_;
    std::unordered_map<HWND, Push> nudges_;
    std::unordered_map<HWND, Back> backs_;
    std::unordered_map<HWND, double> clear_; // ClearFor: -1 while it is being given back
    struct Takes { // what it said (WM_GETMINMAXINFO)
        SIZE least{}, most{};
        bool one = false;
    };
    std::unordered_map<HWND, Takes> takes_;
    std::unordered_map<HWND, SIZE> refused_;
    std::unordered_map<HWND, RECT> expects_;
    std::unordered_map<HWND, RECT> put_; // its window rectangle as it was told last, but for Beside's: a slow app takes it late
    struct Asked {
        int left = 0;        // answers to come
        bool under = false;  // one is on its way
        double since = 0;
    };
    std::unordered_map<HWND, Asked> asked_;
    std::unordered_map<HWND, bool> told_; // up; until it is heard
    RECT within_{};
    std::thread thread_;
};

} // namespace wuyou
