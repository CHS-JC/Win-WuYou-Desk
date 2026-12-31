#include "shell/stage_order.h"
#include "shell/window_snap.h"
#include "ui/stage_peek.h"
#include "ui/stage_watch.h"

#include <gtest/gtest.h>

namespace {

TEST(StageWatchTest, OuterEdgeVsInteriorSeamReveal)
{
    const RECT primary{1920, 0, 3840, 1080};
    const RECT primaryWork{1920, 0, 3840, 1032};

    const wuyou::StageEdgeResult outerMiss = wuyou::EvaluateStageEdge(primary, primaryWork, POINT{1925, 400}, false, false, 1.0f, false, false, 40, 100, 14.0f);
    EXPECT_FALSE(outerMiss.atEdge) << "outer left edge stays tight at 2px";

    const wuyou::StageEdgeResult outerHit = wuyou::EvaluateStageEdge(primary, primaryWork, POINT{1921, 400}, false, false, 1.0f, false, false, 40, 100, 14.0f);
    EXPECT_TRUE(outerHit.atEdge) << "outer left edge triggers within 2px at 40ms dwell";
    EXPECT_EQ(outerHit.dwellMs, 40) << "outer left edge triggers within 2px at 40ms dwell";

    const wuyou::StageEdgeResult seamHit = wuyou::EvaluateStageEdge(primary, primaryWork, POINT{1932, 400}, false, true, 1.0f, false, false, 40, 100, 14.0f);
    EXPECT_TRUE(seamHit.atEdge) << "interior seam widens left trigger band and uses 100ms dwell";
    EXPECT_EQ(seamHit.dwellMs, 100) << "interior seam widens left trigger band and uses 100ms dwell";

    const wuyou::StageEdgeResult seamRightHit =
        wuyou::EvaluateStageEdge(primary, primaryWork, POINT{3825, 400}, true, true, 1.25f, false, false, 40, 100, 14.0f);
    EXPECT_TRUE(seamRightHit.atEdge) << "scaled interior right seam widens proportionally";
    EXPECT_EQ(seamRightHit.dwellMs, 100) << "scaled interior right seam widens proportionally";

    const wuyou::StageEdgeResult staggeredTight =
        wuyou::EvaluateStageEdge(primary, primaryWork, POINT{1932, 950}, false, false, 1.0f, false, false, 40, 100, 14.0f);
    EXPECT_FALSE(staggeredTight.atEdge) << "non-adjacent height on staggered dual display stays tight";

    const wuyou::StageEdgeResult belowWork = wuyou::EvaluateStageEdge(primary, primaryWork, POINT{1921, 1050}, false, true, 1.0f, false, false, 40, 100, 14.0f);
    EXPECT_FALSE(belowWork.atEdge) << "cursor below work area does not trigger Stage reveal";

    const wuyou::StageEdgeResult fileDragBlocked =
        wuyou::EvaluateStageEdge(primary, primaryWork, POINT{1921, 400}, false, false, 1.0f, true, false, 40, 100, 14.0f);
    EXPECT_FALSE(fileDragBlocked.atEdge) << "button drag without dragWindow does not auto-reveal edge";
}

TEST(StageWatchTest, DesktopDragDoesNotStowAndSelfResets)
{
    wuyou::StageDesktopStowState state{};
    const POINT start{500, 500};
    const POINT dragged{540, 500};

    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, true, start, 4, 4, 100, 250)) << "press on desktop file must not stow";
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, true, dragged, 4, 4, 450, 250)) << "dragging desktop file past 250ms must not stow";
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, false, dragged, 4, 4, 480, 250)) << "releasing drag on desktop must not stow";
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, false, dragged, 4, 4, 900, 250))
        << "remaining on desktop after drag drop/cancel must stay suppressed";

    // Next independent plain click on desktop must reset suppression cleanly and stow after 250ms.
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, true, dragged, 4, 4, 1000, 250)) << "plain click press starts fresh";
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, false, dragged, 4, 4, 1050, 250)) << "plain click release clears prior drag suppression";
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, false, dragged, 4, 4, 1200, 250)) << "plain click waits full 250ms before stowing";
    EXPECT_TRUE(wuyou::StepStageDesktopStow(state, true, false, dragged, 4, 4, 1310, 250)) << "next plain click stows after 250ms";
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, false, dragged, 4, 4, 1500, 250)) << "same desktop stay fires stow only once";

    // Window minimize dropping foreground onto desktop without mouse click still stows after 250ms.
    wuyou::StageDesktopStowState minState{};
    EXPECT_FALSE(wuyou::StepStageDesktopStow(minState, true, false, start, 4, 4, 2000, 250)) << "no-click desktop entry waits 250ms";
    EXPECT_TRUE(wuyou::StepStageDesktopStow(minState, true, false, start, 4, 4, 2260, 250)) << "no-click desktop entry stows after 250ms";
}

TEST(StageWatchTest, SetOnItsWayIsNotStowed)
{
    // A card picked: the replaced window goes down, Windows puts the desktop in front until the set has come. It stowed
    // the set before it had landed; its front window then came up alone.
    wuyou::StageDesktopStowState state{};
    const POINT at{100, 500};
    wuyou::HoldStageDesktopStow(state);
    for (ULONGLONG now = 1000; now <= 1900; now += 16)
        EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, false, at, 4, 4, now, 250, true)) << now;
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, false, at, 4, 4, 1916, 250, false)) << "landed, the desktop still in front";
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, false, at, 4, 4, 2400, 250, false));
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, false, false, at, 4, 4, 2416, 250, false)) << "the set's window in front";

    // Asked for from then on as ever: the desktop in front for a while, no click needed.
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, false, at, 4, 4, 5000, 250, false));
    EXPECT_TRUE(wuyou::StepStageDesktopStow(state, true, false, at, 4, 4, 5260, 250, false));
}

TEST(StageWatchTest, ClickOnTheDesktopCountsWhileASetComes)
{
    wuyou::StageDesktopStowState state{};
    const POINT at{900, 500};
    wuyou::HoldStageDesktopStow(state);
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, false, at, 4, 4, 1000, 250, true));
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, true, at, 4, 4, 1050, 250, true));
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, false, at, 4, 4, 1100, 250, true));
    EXPECT_TRUE(wuyou::StepStageDesktopStow(state, true, false, at, 4, 4, 1360, 250, true)) << "changed one's mind: put away";
}

TEST(StageWatch, DesktopInFrontByItselfKeepsTheStage)
{
    // The window in front was minimized, and Windows gave the desktop the front: the pointer is elsewhere, on a card or on
    // a window of the stage. However long it stays there, the stage's windows stay.
    wuyou::StageDesktopStowState state;
    const POINT at{600, 400};
    for (const ULONGLONG now : {1000ULL, 1260ULL, 1600ULL, 5000ULL})
        EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, false, at, 4, 4, now, 250, false, false)) << now;
    // The pointer crosses it: still no click.
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, false, at, 4, 4, 5016, 250, false, true));
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, false, at, 4, 4, 5400, 250, false, true));
    // A click on it is one.
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, true, at, 4, 4, 5500, 250, false, true));
    EXPECT_FALSE(wuyou::StepStageDesktopStow(state, true, false, at, 4, 4, 5560, 250, false, true));
    EXPECT_TRUE(wuyou::StepStageDesktopStow(state, true, false, at, 4, 4, 5820, 250, false, false)) << "wherever the pointer went since";
    // One too quick to be seen: the desktop comes in front with the pointer on it.
    wuyou::StageDesktopStowState quick;
    EXPECT_FALSE(wuyou::StepStageDesktopStow(quick, true, false, at, 4, 4, 1000, 250, false, true));
    EXPECT_TRUE(wuyou::StepStageDesktopStow(quick, true, false, at, 4, 4, 1260, 250, false, false));
}

TEST(StageWatchTest, RestingNearTheEdgeCounts)
{
    const RECT screen{0, 0, 3840, 2160}, work{0, 0, 3840, 2060};
    const auto at = [&](LONG x, bool dragged) {
        return wuyou::EvaluateStageEdge(screen, work, POINT{x, 900}, false, false, 1.5f, dragged, dragged, 40, 100, 14.f, 6.f);
    };
    EXPECT_TRUE(at(0, false).atEdge);
    EXPECT_EQ(at(0, false).dwellMs, 40u) << "at the very edge it comes at once";
    EXPECT_TRUE(at(8, false).atEdge);
    EXPECT_EQ(at(8, false).dwellMs, 220u) << "close to it, after a moment";
    EXPECT_FALSE(at(20, false).atEdge);
    EXPECT_TRUE(at(20, true).atEdge) << "a window dragged there is on its way to the strip";
}

struct Peek {
    wuyou::StagePeek state;
    bool At(LONG x, ULONGLONG now, bool held = false, bool blocked = false)
    {
        const RECT screen{0, 0, 1000, 1000};
        const POINT p{x, 500};
        const wuyou::StagePeekLook look{wuyou::EvaluateStageEdge(screen, screen, p, false, false, 1, false, false), x < 200, held, blocked, p};
        return wuyou::StepStagePeek(state, look, 4, now, 300);
    }
};

TEST(StagePeekTest, ComesAtTheEdgeAndGoesOnceLeft)
{
    Peek peek;
    EXPECT_FALSE(peek.At(0, 1000));
    EXPECT_TRUE(peek.At(0, 1040));
    EXPECT_TRUE(peek.At(150, 5000)) << "over its cards, however long";
    EXPECT_TRUE(peek.At(600, 5100));
    EXPECT_TRUE(peek.At(600, 5399));
    EXPECT_FALSE(peek.At(600, 5400));
    EXPECT_FALSE(peek.At(0, 6000, false, true));
    EXPECT_FALSE(peek.At(0, 6100, false, true)) << "an app fills the screen";
}

TEST(StagePeekTest, StaysWhileACardIsHeldAndGoesAfterAPick)
{
    Peek peek;
    peek.At(0, 1000);
    ASSERT_TRUE(peek.At(0, 1040));
    EXPECT_TRUE(peek.At(700, 2000, true));
    EXPECT_TRUE(peek.At(700, 9000, true)) << "a card is carried";
    EXPECT_TRUE(peek.At(100, 9100));
    wuyou::SpendStagePeek(peek.state, POINT{100, 500}); // a card was clicked, the pointer rests there
    EXPECT_TRUE(peek.At(100, 9200, true)) << "a window flies into it still";
    EXPECT_TRUE(peek.At(140, 9210));
    EXPECT_FALSE(peek.At(150, 9220)) << "it goes without waiting for the pointer to leave";
    EXPECT_FALSE(peek.At(0, 9600));
    EXPECT_TRUE(peek.At(0, 9640)) << "and comes again at the edge";
}

TEST(StageDesktopTest, GapsAndTheStripsSideAreNoOpenDesktop)
{
    using wuyou::StageOpenDesktop;
    const RECT band{0, 0, 208, 1000}, windows[]{{220, 12, 900, 900}, {912, 12, 1588, 900}};
    EXPECT_FALSE(StageOpenDesktop({100, 980}, band, windows, 24)) << "beside the cards";
    EXPECT_FALSE(StageOpenDesktop({906, 400}, band, windows, 24)) << "between two windows";
    EXPECT_FALSE(StageOpenDesktop({1595, 400}, band, windows, 24)) << "at the margin";
    EXPECT_TRUE(StageOpenDesktop({700, 960}, band, windows, 24));
    EXPECT_TRUE(StageOpenDesktop({100, 980}, RECT{}, windows, 24)) << "no strip there";
}

TEST(StageOrderTest, OnlyAWindowThatShouldBeSeenIsMissedUnderTheDesktop)
{
    using wuyou::stage_order::Missed;
    EXPECT_TRUE(Missed(true, false, false, false, false));
    EXPECT_FALSE(Missed(false, false, false, false, false));
    EXPECT_FALSE(Missed(true, true, false, false, false)) << "minimized: it belongs there";
    EXPECT_FALSE(Missed(true, false, true, false, false)) << "on another desktop";
    EXPECT_FALSE(Missed(true, false, false, true, false));
    EXPECT_FALSE(Missed(true, false, false, false, true));
}

TEST(WindowSnapTest, WindowsMayOnlyLetAMaximizedWindowLoose)
{
    using wuyou::window_snap::Allowed;
    EXPECT_FALSE(Allowed(false, false, false));
    EXPECT_TRUE(Allowed(false, false, true)) << "it can be dragged off the top";
    EXPECT_TRUE(Allowed(true, true, true));
    EXPECT_FALSE(Allowed(true, false, true)) << "loose: from now on the screen is not split";
}

} // namespace
