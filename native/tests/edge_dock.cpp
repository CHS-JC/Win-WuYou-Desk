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

TEST(EdgeDock, EachWindowHasItsPartOfTheEdge)
{
    EXPECT_EQ(EdgeDockPart(20, kFree, 2, 1.f), -1) << "the corner is for the close button of a maximized window";
    EXPECT_EQ(EdgeDockPart(60, kFree, 2, 1.f), 0);
    EXPECT_EQ(EdgeDockPart(2059, kFree, 2, 1.f), 1);
    EXPECT_EQ(EdgeDockPart(2060, kFree, 2, 1.f), -1);
    EXPECT_EQ(EdgeDockPart(900, kFree, 0, 1.f), -1);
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
