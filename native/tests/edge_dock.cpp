#include "ui/dock_slide.h"
#include "ui/edge_dock_rules.h"

#include <gtest/gtest.h>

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
    EXPECT_EQ(EdgeDockTabsAt(RECT{8, 8, 3832, 2052}, kFree, 3, true, 1.f).left, 8) << "on the screen beside the widest window, too";
    EXPECT_EQ(EdgeDockTabAt(3, 3, 1.f), -1);
    EXPECT_EQ(EdgeDockTabAt(30, 3, 1.f), 0);
    EXPECT_EQ(EdgeDockTabAt(140, 3, 1.f), 2);
    EXPECT_EQ(EdgeDockTabAt(151, 3, 1.f), -1);
    EXPECT_EQ(EdgeDockTabAt(210, 3, 1.5f), 2);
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

TEST(EdgeDock, FreedItIsAsLargeAsItWas)
{
    const RECT is{2000, 300, 2700, 2300};
    const RECT free = EdgeDockFreed(is, SIZE{1200, 800}, kFree);
    EXPECT_TRUE(free.left == 1750 && free.top == 300 && free.right == 2950 && free.bottom == 1100);
    const RECT low = EdgeDockFreed(RECT{3700, 1900, 4400, 3900}, SIZE{1200, 800}, kFree);
    EXPECT_TRUE(low.right == 3840 && low.bottom == 2060) << "on the screen";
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
