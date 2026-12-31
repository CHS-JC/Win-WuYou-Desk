#include "ui/dock_slide.h"
#include "ui/edge_dock_rules.h"
#include "ui/stage_motion.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

using namespace wuyou;

namespace {
constexpr RECT kScreen{0, 0, 3840, 2160}, kFree{0, 0, 3840, 2060};
}

TEST(EdgeDock, SizeAndPlaceStayInsideTheFreeArea)
{
    const EdgeDockSize wide = EdgeDockFirstSize(RECT{100, 100, 3000, 900}, kFree, 1.5f);
    EXPECT_EQ(wide.width, 1140) << "no wider than a chat needs";
    EXPECT_EQ(EdgeDockFirstSize(RECT{0, 0, 200, 900}, kFree, 1.5f).width, 540) << "nor too narrow";
    const RECT out = EdgeDockOut(wide, kFree, true, 1.5f);
    EXPECT_TRUE(out.right == 3828 && out.top == 12 && out.bottom == 2048);
    EXPECT_EQ(EdgeDockOut(wide, kFree, false, 1.5f).left, 12);
    const RECT huge = EdgeDockOut({9000, 9000, -50}, kFree, true, 1.f);
    EXPECT_TRUE(huge.left == 8 && huge.top == 8 && huge.right == 3832 && huge.bottom == 2052) << "a size of a larger screen fits this one";
    EXPECT_EQ(EdgeDockOut({600, 700, 1900}, kFree, true, 1.f).bottom, 2052) << "pushed up from the bottom";
}

TEST(EdgeDock, AwayIsOutsideEveryScreen)
{
    const RECT out = EdgeDockOut({700, 1000, 8}, kFree, true, 1.f);
    const RECT one[] = {kScreen};
    const EdgeDockAway alone = EdgeDockOutside(out, kScreen, one, true, 1.f);
    EXPECT_TRUE(alone.slide && alone.frame.left == 3880 && alone.frame.top == out.top);
    EXPECT_TRUE(EdgeDockOutside(out, kScreen, one, false, 1.f).slide);

    const RECT two[] = {kScreen, RECT{3840, 0, 5760, 1080}};
    const EdgeDockAway beside = EdgeDockOutside(out, kScreen, two, true, 1.f);
    EXPECT_FALSE(beside.slide) << "never across the screen beside it";
    EXPECT_EQ(beside.frame.top, 2200) << "below its own screen instead";

    const RECT around[] = {kScreen, RECT{3840, 0, 7680, 2160}, RECT{-3840, 0, 0, 2160}, RECT{0, 2160, 3840, 4320}, RECT{0, -2160, 3840, 0}};
    const EdgeDockAway away = EdgeDockOutside(out, kScreen, around, true, 1.f);
    for (const RECT& s : around) {
        RECT hit{};
        EXPECT_FALSE(IntersectRect(&hit, &away.frame, &s));
    }
}

TEST(EdgeDock, SeveralTakeTurnsAtTheWholeEdge)
{
    EXPECT_FALSE(EdgeDockCalls(20, kFree, 1.f)) << "the corner is for the close button of a maximized window";
    EXPECT_TRUE(EdgeDockCalls(60, kFree, 1.f));
    EXPECT_TRUE(EdgeDockCalls(2059, kFree, 1.f));
    EXPECT_FALSE(EdgeDockCalls(2060, kFree, 1.f));

    EXPECT_EQ(EdgeDockLatest({}), -1);
    const EdgeDockTurn fresh[] = {{false, 0}, {false, 0}};
    EXPECT_EQ(EdgeDockLatest(fresh), 0);
    const EdgeDockTurn used[] = {{false, 100}, {false, 300}, {false, 200}};
    EXPECT_EQ(EdgeDockLatest(used), 1) << "the one used last";
    const EdgeDockTurn out[] = {{true, 100}, {false, 300}};
    EXPECT_EQ(EdgeDockLatest(out), 0) << "the one that is out stays the one called";

    EXPECT_EQ(EdgeDockNext(0, 3, true), 1);
    EXPECT_EQ(EdgeDockNext(2, 3, true), 0);
    EXPECT_EQ(EdgeDockNext(0, 3, false), 2);
    EXPECT_EQ(EdgeDockNext(0, 0, true), -1);
}

TEST(EdgeDock, TheirIconsLieBesideTheOneThatIsOut)
{
    const RECT out{3132, 8, 3832, 2052};
    const RECT tabs = EdgeDockTabsAt(out, kFree, 3, true, 1.f);
    EXPECT_TRUE(tabs.right == 3124 && tabs.left == 3068 && tabs.bottom - tabs.top == 156);
    EXPECT_EQ((tabs.top + tabs.bottom) / 2, 1030);
    EXPECT_EQ(EdgeDockTabsAt(RECT{8, 8, 708, 2052}, kFree, 3, false, 1.f).left, 716) << "docked at the left";
    const RECT none = EdgeDockTabsAt(RECT{8, 8, 3832, 2052}, kFree, 3, true, 1.f);
    EXPECT_TRUE(IsRectEmpty(&none)) << "never over the window: with no room beside it there are none";
    EXPECT_EQ(EdgeDockTabAt(3, 3, 156, 1.f), -1);
    EXPECT_EQ(EdgeDockTabAt(30, 3, 156, 1.f), 0);
    EXPECT_EQ(EdgeDockTabAt(140, 3, 156, 1.f), 2);
    EXPECT_EQ(EdgeDockTabAt(151, 3, 156, 1.f), -1);
    EXPECT_EQ(EdgeDockTabAt(210, 3, 234, 1.5f), 2);
    // More of them than there is room for: closer together, and the last one is still there to be clicked.
    const RECT low{0, 0, 1366, 688};
    for (const int count : {9, 12, 16}) {
        const RECT all = EdgeDockTabsAt(RECT{800, 12, 1354, 676}, low, count, true, 1.5f);
        const LONG high = all.bottom - all.top;
        EXPECT_LE(high, 688);
        std::vector<bool> hit(size_t(count), false);
        for (LONG y = 0; y < high; ++y)
            if (const int at = EdgeDockTabAt(y, count, high, 1.5f); at >= 0)
                hit[size_t(at)] = true;
        EXPECT_EQ(std::ranges::count(hit, true), count);
    }
}

TEST(EdgeDock, TheirIconsAreNeverOverTheWindow)
{
    for (const float scale : {1.f, 1.5f, 2.f})
        for (const bool right : {true, false})
            for (const LONG width : {360, 1200, 3000, 9000}) {
                const RECT out = EdgeDockOut({width, 2000, 8}, kFree, right, scale, true), tabs = EdgeDockTabsAt(out, kFree, 4, right, scale);
                RECT hit{};
                EXPECT_FALSE(IsRectEmpty(&tabs)) << "a window has the room left beside them";
                EXPECT_FALSE(IntersectRect(&hit, &out, &tabs));
                EXPECT_TRUE(UnionRect(&hit, &tabs, &kFree) && EqualRect(&hit, &kFree));
            }
    EXPECT_EQ(EdgeDockOut({9000, 2000, 8}, kFree, true, 1.f).left, 8) << "alone it may have all of it";
}

TEST(EdgeDock, TheirIconsGoAlongWithItsWidth)
{
    const RECT narrow{3132, 8, 3832, 2052}, wide{2632, 8, 3832, 2052};
    const RECT there = EdgeDockTabsAt(narrow, kFree, 2, true, 1.f), before = EdgeDockTabsAt(wide, kFree, 2, true, 1.f);
    const RECT atOnce = EdgeDockTabsStep(there, before, wide);
    EXPECT_TRUE(EqualRect(&atOnce, &before)) << "the window lies where they were";
    RECT at = before;
    int steps = 0;
    for (; !EqualRect(&at, &there) && steps < 60; ++steps) {
        const RECT next = EdgeDockTabsStep(at, there, narrow);
        EXPECT_GT(next.left, at.left);
        at = next;
    }
    EXPECT_TRUE(EqualRect(&at, &there) && steps > 4 && steps < 25);
}

TEST(EdgeDock, BesideTheEdgeAndInTheCornerCountsToo)
{
    const RECT screen{0, 0, 3840, 2160}, work{0, 0, 3840, 2060};
    EXPECT_EQ(EdgeDockRests(3839, screen, true, false, 1.5f), 0);
    EXPECT_EQ(EdgeDockRests(3820, screen, true, false, 1.5f), 1);
    EXPECT_EQ(EdgeDockRests(3800, screen, true, false, 1.5f), -1);
    EXPECT_EQ(EdgeDockRests(3830, screen, true, true, 1.5f), -1) << "another screen lies beside it";
    EXPECT_EQ(EdgeDockRests(3836, screen, true, true, 1.5f), 0);
    EXPECT_EQ(EdgeDockRests(0, screen, false, false, 1.5f), 0);
    EXPECT_EQ(EdgeDockRests(15, screen, false, false, 1.5f), 1);
    EXPECT_EQ(EdgeDockRests(3840, screen, true, false, 1.5f), -1);
    EXPECT_FALSE(EdgeDockCalls(40, work, 1.5f)) << "the close button of a maximized window";
    EXPECT_TRUE(EdgeDockCalls(2159, work, 1.5f, false)) << "the corner, no bar there";
    EXPECT_FALSE(EdgeDockCalls(2159, work, 1.5f, true));
}

TEST(EdgeDock, ThePointerHasToRestOnTheEdge)
{
    EdgeDockCall call;
    EXPECT_FALSE(call.Step(0, false, 160, 1000));
    EXPECT_FALSE(call.Step(0, false, 160, 1100));
    EXPECT_TRUE(call.Step(0, false, 160, 1160));
    EXPECT_FALSE(call.Step(1, false, 160, 1200)) << "another part starts anew";
    EXPECT_FALSE(call.Step(-1, false, 160, 1300));
    EXPECT_FALSE(call.Step(0, false, 160, 1400));

    EdgeDockCall scroll;
    EXPECT_FALSE(scroll.Step(0, false, 160, 1000));
    EXPECT_FALSE(scroll.Step(0, true, 160, 1050));
    EXPECT_FALSE(scroll.Step(0, true, 160, 9000)) << "a scroll bar at the edge is dragged";
    EXPECT_FALSE(scroll.Step(0, false, 160, 9100)) << "and let go there";
    EXPECT_FALSE(scroll.Step(-1, false, 160, 9200));
    EXPECT_FALSE(scroll.Step(0, false, 160, 9300));
    EXPECT_TRUE(scroll.Step(0, false, 160, 9460));

    EdgeDockCall file;
    EXPECT_FALSE(file.Step(-1, true, 160, 1000));
    EXPECT_FALSE(file.Step(0, true, 160, 1100));
    EXPECT_FALSE(file.Step(0, true, 160, 1300)) << "something dragged there rests longer";
    EXPECT_TRUE(file.Step(0, true, 160, 1700));
}

TEST(EdgeDock, ItStaysWhileItIsUsedAndGoesAfter)
{
    EdgeDockStay stay;
    EXPECT_TRUE(stay.Step(false, true, 1000));
    EXPECT_TRUE(stay.Step(false, false, 1100)) << "the pointer may slip off it for a moment";
    EXPECT_TRUE(stay.Step(false, true, 1300));
    EXPECT_TRUE(stay.Step(false, false, 1400));
    EXPECT_FALSE(stay.Step(false, false, 1750));

    EdgeDockStay typing;
    EXPECT_TRUE(typing.Step(true, false, 1000));
    EXPECT_TRUE(typing.Step(true, false, 99000)) << "in use, wherever the pointer is";
    EXPECT_FALSE(typing.Step(false, false, 99100)) << "another window was clicked";
}

TEST(EdgeDock, SettingsKeepTheProgramNotItsFolderOrProcess)
{
    EXPECT_EQ(EdgeDockEntry(L"c:\\program files\\tencent\\weixin\\weixin.exe#pid:1234"), L"weixin.exe");
    EXPECT_EQ(EdgeDockEntry(L"5319275a.whatsappdesktop_cv1g1gvanyjgm!app"), L"5319275a.whatsappdesktop_cv1g1gvanyjgm!app");
}

TEST(EdgeDock, DraggedToItsEdgeAWindowIsOfferedThePlace)
{
    const RECT frame{1000, 300, 1800, 1200}, over{3300, 300, 4300, 1200};
    const auto at = [&](LONG x, LONG y, const RECT& f, bool seam = false) { return EdgeDockDragged(POINT{x, y}, f, kScreen, kFree, true, seam, 1.f); };
    EXPECT_EQ(at(2000, 900, frame), EdgeDockPull::None);
    EXPECT_EQ(at(3620, 900, frame), EdgeDockPull::Near) << "the hint looks out as the pointer comes near";
    EXPECT_EQ(at(3800, 900, frame), EdgeDockPull::In);
    EXPECT_EQ(at(3839, 900, frame), EdgeDockPull::In) << "at the very edge, too";
    EXPECT_EQ(at(3839, 20, frame), EdgeDockPull::In) << "all of it: Windows does not split the screen meanwhile";
    EXPECT_EQ(at(3839, 2030, frame), EdgeDockPull::In);
    EXPECT_EQ(at(3839, 2100, frame), EdgeDockPull::None) << "not on the bar";
    EXPECT_EQ(at(3400, 900, over), EdgeDockPull::Near) << "part of the window is past the edge";
    EXPECT_EQ(at(3500, 900, RECT{3400, 300, 4400, 1200}), EdgeDockPull::In) << "most of it is";
    EXPECT_EQ(at(3400, 900, over, true), EdgeDockPull::None) << "or is on its way to the screen beside";
    EXPECT_EQ(EdgeDockDragged(POINT{30, 900}, frame, kScreen, kFree, false, false, 1.f), EdgeDockPull::In) << "docked at the left";
}

TEST(EdgeDock, OnlyAWindowMovedIsDocked)
{
    const RECT was{100, 100, 900, 700};
    EXPECT_FALSE(EdgeDockSized(was, RECT{2000, 300, 2800, 900}));
    EXPECT_TRUE(EdgeDockSized(was, RECT{100, 100, 3800, 700})) << "its right border was dragged to the edge";
    EXPECT_TRUE(EdgeDockSized(was, RECT{50, 100, 900, 720}));
    EXPECT_FALSE(EdgeDockSized(RECT{0, 0, 3840, 2060}, RECT{1200, 40, 2400, 900})) << "let out of being maximized";
}

TEST(EdgeDock, PulledAwayFarEnoughItIsFreed)
{
    const RECT free{0, 0, 2000, 1200};
    EXPECT_FLOAT_EQ(EdgeDockLeaves({1392, 8, 1992, 1192}, free, true, false, 1), 0.f) << "where it rests";
    const float half = EdgeDockLeaves({1348, 8, 1948, 1192}, free, true, false, 1);
    EXPECT_GT(half, 0.4f);
    EXPECT_LT(half, 0.6f);
    EXPECT_FLOAT_EQ(EdgeDockLeaves({1300, 8, 1900, 1192}, free, true, false, 1), 1.f);
    EXPECT_FLOAT_EQ(EdgeDockLeaves({1348, 8, 1948, 1192}, free, true, false, 1), EdgeDockLeaves({52, 8, 652, 1192}, free, false, false, 1));
    EXPECT_FLOAT_EQ(EdgeDockLeaves({1392, 8, 1992, 1192}, free, true, true, 1), 1.f) << "on another screen";
}

TEST(EdgeDock, HowItIsUndockedIsSaidBesideItsTitle)
{
    const RECT free{0, 0, 2000, 1200}, frame{1392, 8, 1992, 1192};
    EXPECT_TRUE(EdgeDockTitle({1500, 20}, frame, 1));
    EXPECT_FALSE(EdgeDockTitle({1500, 60}, frame, 1)) << "below it";
    EXPECT_FALSE(EdgeDockTitle({1970, 20}, frame, 1)) << "its close button";
    for (const RECT at : {frame, RECT{100, 8, 700, 1192}, RECT{8, 8, 608, 1192}})
        for (const bool right : {true, false}) {
            const RECT r = EdgeDockHandleAt(at, free, right, 1);
            RECT hit{};
            ASSERT_FALSE(IsRectEmpty(&r));
            EXPECT_FALSE(IntersectRect(&hit, &r, &at)) << "never over the window";
            EXPECT_TRUE(r.left >= free.left && r.right <= free.right && r.top >= free.top);
        }
    const RECT wide{100, 8, 1900, 1192};
    const RECT none = EdgeDockHandleAt(wide, free, true, 1);
    EXPECT_TRUE(IsRectEmpty(&none)) << "no room on either side";
}

TEST(EdgeDock, FreedItIsAsLargeAsItWas)
{
    const RECT is{2000, 300, 2700, 2300};
    const RECT free = EdgeDockFreed(is, SIZE{1200, 800}, kFree);
    EXPECT_TRUE(free.left == 1750 && free.top == 300 && free.right == 2950 && free.bottom == 1100);
    const RECT low = EdgeDockFreed(RECT{3700, 1900, 4400, 3900}, SIZE{1200, 800}, kFree);
    EXPECT_TRUE(low.right == 3840 && low.bottom == 2060) << "on the screen";
}

TEST(EdgeDock, ClosedItIsForgottenAlsoIntoTheTray)
{
    EXPECT_TRUE(EdgeDockGone(false, false, 1'000, 1'000)) << "no window any more: at once";
    EXPECT_FALSE(EdgeDockGone(true, true, 0, 9'000)) << "seen, or minimized";
    EXPECT_FALSE(EdgeDockGone(true, false, 1'000, 1'100)) << "some hide their window for a moment as they change it";
    EXPECT_TRUE(EdgeDockGone(true, false, 1'000, 1'000 + kEdgeDockClosedMs)) << "kept by its app, unseen";
}

TEST(EdgeDock, OpenedAsLargeAsItWasDockedItGetsItsOwnSize)
{
    const EdgeDockKept kept{{760, 1300, 10}, RECT{400, 200, 1600, 1100}};
    EXPECT_TRUE(EdgeDockLeftover(RECT{1790, 10, 2550, 1310}, kept));
    EXPECT_TRUE(EdgeDockLeftover(RECT{900, 60, 1661, 1359}, kept)) << "wherever its app puts it";
    EXPECT_FALSE(EdgeDockLeftover(RECT{400, 200, 1600, 1100}, kept));
    EXPECT_FALSE(EdgeDockLeftover(RECT{900, 400, 1220, 860}, kept)) << "its sign-in box";
    EXPECT_FALSE(EdgeDockLeftover(RECT{1790, 10, 2550, 1310}, EdgeDockKept{kept.size, {}})) << "not known where it was";
    EXPECT_FALSE(EdgeDockLeftover(RECT{1790, 10, 2550, 1310}, EdgeDockKept{kept.size, RECT{100, 0, 860, 1300}})) << "its own size is the same";
}

TEST(EdgeDock, KeysPassedOnToItDoNotCallIt)
{
    EXPECT_FALSE(EdgeDockPassed({})) << "its app wants to be seen, the window before is still there";
    EXPECT_TRUE(EdgeDockPassed({.gone = true})) << "the last window was minimized or closed";
    EXPECT_TRUE(EdgeDockPassed({.wentNow = true})) << "and the desktop had the keys in between";
    EXPECT_FALSE(EdgeDockPassed({.gone = true, .ownDialog = true})) << "its own dialog was closed";
    EXPECT_FALSE(EdgeDockPassed({.gone = true, .wentNow = true, .switcher = true})) << "picked with Windows' Alt+Tab";
    EXPECT_TRUE(EdgeDockPassed({.gone = true, .ours = true})) << "the start menu closed over the bare desktop";
    EXPECT_FALSE(EdgeDockPassed({.gone = true, .ours = true, .let = true})) << "its icon was clicked there";
    EXPECT_FALSE(EdgeDockPassed({.gone = true, .ours = true, .others = true})) << "Windows would have given them to the other one";
    EXPECT_TRUE(EdgeDockPassed({.gone = true, .let = true})) << "a click in the tray before does not count for a window that goes";
}

// A step each 4 ms: first narrow, its outer side staying where it is, then away, as large as it is docked.
void LeavesInTwoSteps(const RECT& from, const RECT& docked, const RECT& away)
{
    const bool right = away.left >= docked.left;
    const double all = DockLeaveMs(from, docked, away);
    const auto rect = [&](double ms) { return DockLeaveAt(from, docked, away, ms, all).at; };
    const RECT first = rect(0), last = rect(all);
    EXPECT_TRUE(EqualRect(&first, &from) && EqualRect(&last, &away));
    const LONG wide = docked.right - docked.left;
    RECT was = first;
    LONG fastest = 0, slowest = LONG_MAX;
    bool narrow = false, left = false;
    for (double ms = 4; ms <= all; ms += 4) {
        const RECT at = rect(ms);
        const LONG step = right ? at.left - was.left : was.right - at.right, width = at.right - at.left;
        const LONG out = right ? at.right - std::max(from.right, docked.right) : std::min(from.left, docked.left) - at.left; // of its outer side
        EXPECT_GE(step, 0) << "never back";
        EXPECT_LE(width, was.right - was.left + 1) << "never wider again";
        EXPECT_GE(width, wide - 1) << "nor narrower than it is docked";
        if (width > wide + (from.right - from.left - wide) / 10)
            EXPECT_LE(out, 0) << "it does not go before it is as good as narrow";
        narrow |= width <= wide + 2;
        left |= out > 40;
        EXPECT_TRUE(!left || narrow || width < wide + (from.right - from.left - wide) / 10);
        fastest = std::max(fastest, step);
        if (ms > all / 4)
            slowest = std::min(slowest, step);
        was = at;
    }
    EXPECT_TRUE(narrow && left);
    EXPECT_GE(slowest, 2) << "nowhere does it stand still";
    EXPECT_GT(slowest, fastest / 10);
}

TEST(DockSlide, FromMaximizedFirstNarrowThenAway)
{
    const RECT docked{3000, 8, 3832, 2052}, away{3880, 8, 4712, 2052};
    LeavesInTwoSteps(RECT{0, 0, 3840, 2060}, docked, away);
    LeavesInTwoSteps(RECT{2000, 8, 3832, 2052}, docked, away);
    LeavesInTwoSteps(RECT{0, 0, 3840, 2060}, RECT{8, 8, 840, 2052}, RECT{-872, 8, -40, 2052}); // docked at the left edge
    EXPECT_DOUBLE_EQ(DockLeaveMs(docked, docked, away), 280) << "as narrow already: the second step only";
    EXPECT_FALSE(DockLeaveNarrows(docked, docked, away));
    const RECT half = DockLeaveAt(docked, docked, away, 140, 280).at;
    EXPECT_TRUE(half.left > docked.left && half.right - half.left == docked.right - docked.left);
    const double all = DockLeaveMs(RECT{0, 0, 3840, 2060}, docked, away);
    EXPECT_TRUE(all > 500 && all < 600);
    // What is in it stays where it is as it gets narrow, and goes with it after that.
    EXPECT_EQ(DockLeaveAt(RECT{0, 0, 3840, 2060}, docked, away, all * 0.4, all).over, 0);
    EXPECT_EQ(DockLeaveAt(RECT{0, 0, 3840, 2060}, docked, away, all, all).over, away.left - docked.left);
    const RECT small{3200, 300, 3832, 1500}, called = DockLeaveAt(small, docked, away, 140, 280).at; // called back on its way in
    EXPECT_TRUE(called.left > small.left && called.right > called.left);
}

TEST(StageSlide, APictureOnItsWayNeverStandsStillAgain)
{
    EXPECT_FALSE(StageSlideGoes(false, true, false, -1, true, 500)) << "the window has not been let change yet";
    EXPECT_FALSE(StageSlideGoes(false, false, true, -1, true, 500)) << "nobody knows where to";
    EXPECT_TRUE(StageSlideGoes(false, false, true, 0, true, 0));
    EXPECT_FALSE(StageSlideGoes(false, false, false, -1, false, 60)) << "the window beneath is still seen";
    EXPECT_TRUE(StageSlideGoes(false, false, false, -1, false, 250));
    EXPECT_TRUE(StageSlideGoes(true, false, true, -1, false, 0)) << "the window is seen again: the picture still has to fade";
    // From the hand-over to the end, as the taskbar goes: 4 ms a frame.
    bool moving = false;
    double held = 0, elapsed = 0, seen = -1;
    for (int frame = 0; frame < 400 && elapsed < 600; ++frame) {
        const double sized = frame < 10 || (seen >= 0 && elapsed > seen + 60) ? -1 : (frame - 10) * 4.0; // forgotten once it is seen
        moving = StageSlideGoes(moving, frame < 5, true, sized, sized >= 0, held);
        (moving ? elapsed : held) += 4;
        if (seen < 0 && elapsed >= 240)
            seen = elapsed;
    }
    EXPECT_GE(elapsed, 600);
}

TEST(DockSlide, SettlesInAndSetsOffSoftly)
{
    const RECT away{3880, 8, 4580, 2052}, out{3132, 8, 3832, 2052};
    for (const bool in : {true, false}) {
        LONG last = in ? away.left : out.left;
        for (int i = 0; i <= 40; ++i) {
            const RECT r = in ? DockSlideAt(away, out, float(i) / 40, true) : DockSlideAt(out, away, float(i) / 40, false);
            EXPECT_TRUE(r.right - r.left == 700 && r.bottom - r.top == 2044) << "never a pixel wider on its way";
            EXPECT_TRUE(in ? r.left <= last : r.left >= last);
            last = r.left;
        }
        EXPECT_EQ(last, in ? out.left : away.left);
    }
    EXPECT_GT(DockSlideEase(0.25f, true), 0.6f) << "coming, most of the way at once";
    EXPECT_LT(DockSlideEase(0.25f, false), 0.1f);
}
