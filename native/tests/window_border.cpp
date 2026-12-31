#include "shell/window_border.h"

#include <gtest/gtest.h>

using namespace wuyou;

namespace {

constexpr RECT kUsual{-16, 0, 16, 16};
constexpr LONG kMost = 32;
constexpr LONG_PTR kStyle = WS_CAPTION | WS_THICKFRAME;

RECT FrameOf(const RECT& w, const RECT& border) { return {w.left - border.left, w.top - border.top, w.right - border.right, w.bottom - border.bottom}; }

void ExpectSame(const RECT& a, const RECT& b) { EXPECT_TRUE(EqualRect(&a, &b)) << a.left << " " << a.top << " " << a.right << " " << a.bottom; }

TEST(WindowBorderTest, ASizeJustChangedIsNoBorder)
{
    const RECT border{-15, 0, 15, 15}, wide{100, 100, 1500, 1100}, narrow{100, 100, 700, 600};
    WindowBorder b;
    b.Look(wide, FrameOf(wide, border), 216, kStyle, kMost, kUsual, 0);
    ExpectSame(b.Look(wide, FrameOf(wide, border), 216, kStyle, kMost, kUsual, WindowBorder::kStillMs), border);
    // Windows has it narrow already, DWM still draws it wide.
    ExpectSame(b.Look(narrow, FrameOf(wide, border), 216, kStyle, kMost, kUsual, 1000), border);
    ExpectSame(b.Look(narrow, FrameOf(narrow, border), 216, kStyle, kMost, kUsual, 1016), border);
}

TEST(WindowBorderTest, NotKnownYetItIsTheUsualOne)
{
    const RECT wide{100, 100, 1500, 1100}, narrow{100, 100, 700, 600};
    WindowBorder b;
    ExpectSame(b.Look(narrow, wide, 216, kStyle, kMost, kUsual, 0), kUsual);
    ExpectSame(b.Look(narrow, wide, 216, kStyle, kMost, kUsual, 5000), kUsual); // however long: what cannot be one is none
    ExpectSame(b.Known(216, kStyle, kUsual), kUsual);
}

// A few px less than it was: this could be a border, but it does not stay.
TEST(WindowBorderTest, ALittleSmallerCountsOnlyOnceItStandsStill)
{
    const RECT border{-15, 0, 15, 15}, was{100, 100, 1500, 1100}, now{100, 100, 1490, 1090};
    WindowBorder b;
    b.Look(was, FrameOf(was, border), 216, kStyle, kMost, kUsual, 0);
    b.Look(was, FrameOf(was, border), 216, kStyle, kMost, kUsual, 300);
    ExpectSame(b.Look(now, FrameOf(was, border), 216, kStyle, kMost, kUsual, 400), border);
    ExpectSame(b.Look(now, FrameOf(now, border), 216, kStyle, kMost, kUsual, 410), border);
    ExpectSame(b.Look(now, FrameOf(now, border), 216, kStyle, kMost, kUsual, 700), border);
}

TEST(WindowBorderTest, AnotherScreenOrStyle)
{
    const RECT border{-14, 0, 14, 14}, is{100, 100, 1500, 1100};
    WindowBorder b;
    b.Look(is, FrameOf(is, border), 192, kStyle, kMost, kUsual, 0);
    b.Look(is, FrameOf(is, border), 192, kStyle, kMost, kUsual, 300);
    ExpectSame(b.Known(96, kStyle, kUsual), RECT{-7, 0, 7, 7});
    ExpectSame(b.Known(192, 0, RECT{}), RECT{}); // it has lost its borders: what was known is of before
}

TEST(WindowBorderTest, AnIconsPlaceIsNoSize)
{
    EXPECT_TRUE(IconPlace(RECT{-32000, -32000, -31840, -31969}));
    EXPECT_FALSE(IconPlace(RECT{-3840, 0, 0, 2160}));
    EXPECT_FALSE(IconPlace(RECT{-15000, 24, -13000, 1500})); // beside the screens
}

} // namespace
