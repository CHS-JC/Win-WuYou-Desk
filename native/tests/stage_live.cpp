#include "render/capture_origin.h"
#include "shell/stage_aside.h"
#include "ui/stage_live.h"
#include "ui/surface.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <vector>

using namespace wuyou;

namespace {

SIZE Size(LONG w, LONG h) { return SIZE{w, h}; }

} // namespace

TEST(StageLiveTest, ANewSizeCountsOnceItIsDrawn)
{
    StageDrawn d;
    d.Frame(Size(800, 600), 0);
    EXPECT_EQ(d.drawn.cx, 800);
    d.Frame(Size(1000, 700), 10); // larger, and its app has not drawn in it yet
    EXPECT_EQ(d.size.cx, 1000);
    EXPECT_EQ(d.drawn.cx, 800);
    EXPECT_EQ(d.drawn.cy, 600);
    d.Frame(Size(1000, 700), 14); // drawn
    EXPECT_EQ(d.drawn.cx, 1000);
    d.Frame(Size(1200, 700), 20);
    d.Look(30);
    EXPECT_EQ(d.drawn.cx, 1000);
    d.Look(20 + StageDrawn::kStoodMs); // no other frame came: its app had nothing more to draw
    EXPECT_EQ(d.drawn.cx, 1200);
    d.Frame(Size(900, 500), 100); // smaller: all of it is there
    EXPECT_EQ(d.drawn.cx, 900);
    EXPECT_EQ(d.drawn.cy, 500);
    EXPECT_FALSE(d.stands) << "but not laid out for it yet";
    d.Frame(Size(900, 500), 110);
    EXPECT_TRUE(d.stands);
}

TEST(StageLiveTest, WhatItWasGivenBeforeItsFirstFrameIsNotDrawnYet)
{
    StageDrawn d;
    d.Was(Size(800, 600), 0); // and was told to be larger
    d.Look(500);
    EXPECT_FALSE(d.stands) << "no frame of it yet";
    d.Frame(Size(1000, 600), 500);
    EXPECT_EQ(d.drawn.cx, 800);
    d.Look(510);
    EXPECT_FALSE(d.stands);
    d.Look(500 + StageDrawn::kStoodMs);
    EXPECT_TRUE(d.stands);
    EXPECT_EQ(d.drawn.cx, 1000);

    d.Was(Size(1000, 600), 1000); // it has the size it is to have: still its first frame can be of before
    d.Frame(Size(1000, 600), 1010);
    EXPECT_FALSE(d.stands);
    d.Frame(Size(1000, 600), 1020);
    EXPECT_TRUE(d.stands);
}

TEST(StageLiveTest, AWayWaitsALittleForItsWindowAndNoLonger)
{
    StageElastic keeps;
    double gone = 0;
    for (int i = 0; i < 100; ++i)
        gone += keeps.Step(4, true);
    EXPECT_NEAR(gone, 400, 0.01); // nothing to wait for: as long as ever

    StageElastic hangs;
    gone = 0;
    double least = 4;
    for (int i = 0; i < 300; ++i) {
        const double step = hangs.Step(4, false);
        EXPECT_GT(step, 0) << "it never stands still";
        least = std::min(least, step);
        gone += step;
    }
    EXPECT_GE(least, 4 * StageElastic::kSlowest - 0.01);
    EXPECT_LE(1200 - gone, StageElastic::kMostMs + 30) << "an app that does not answer holds it up only so long";
}

TEST(StageLiveTest, ItWaitsWhereNoScreenShowsIt)
{
    const RECT screen{0, 0, 3840, 2160};
    const SIZE most = Size(3900, 2220);
    const auto alone = StageAside(screen, {}, most);
    ASSERT_TRUE(alone);
    const RECT at = StageAsideRect(*alone, most);
    RECT seen{};
    ASSERT_TRUE(IntersectRect(&seen, &at, &screen)) << "wholly outside, its app would stop drawing";
    EXPECT_EQ(seen.right - seen.left, kStageAsidePx);
    EXPECT_EQ(seen.bottom - seen.top, kStageAsidePx);

    const std::array<RECT, 1> right{RECT{3840, 0, 7680, 2160}}, below{RECT{0, 2160, 3840, 4320}};
    for (const auto& others : {right, below}) {
        const auto place = StageAside(screen, others, most);
        ASSERT_TRUE(place);
        const RECT r = StageAsideRect(*place, most);
        EXPECT_FALSE(IntersectRect(&seen, &r, others.data())) << "it would be seen on the other screen";
        ASSERT_TRUE(IntersectRect(&seen, &r, &screen));
        EXPECT_EQ((seen.right - seen.left) * (seen.bottom - seen.top), kStageAsidePx * kStageAsidePx);
    }
    // Each in a corner of its own: one that lies over another there hides it, and its app stops drawing.
    std::array<bool, kStageCorners> taken{};
    std::vector<RECT> all;
    for (size_t i = 0; i < kStageCorners; ++i) {
        const auto place = StageAside(screen, {}, most, taken);
        ASSERT_TRUE(place);
        const RECT r = StageAsideRect(*place, most);
        ASSERT_TRUE(IntersectRect(&seen, &r, &screen));
        for (const RECT& other : all)
            EXPECT_FALSE(IntersectRect(&seen, &r, &other) && IntersectRect(&seen, &seen, &screen));
        all.push_back(r);
        for (size_t k = 0; k < kStageCorners; ++k)
            taken[k] = taken[k] || (StageCorner(screen, k).right == place->right && StageCorner(screen, k).bottom == place->bottom);
        EXPECT_EQ(std::ranges::count(taken, true), ptrdiff_t(i + 1));
    }
    EXPECT_TRUE(StageAside(screen, {}, most, taken)) << "a corner that is taken is better than none";
    // Smaller on its way than the largest it was asked for: still there.
    const RECT less = StageAsideRect(*alone, Size(800, 600));
    ASSERT_TRUE(IntersectRect(&seen, &less, &screen));
    EXPECT_EQ(seen.right - seen.left, kStageAsidePx);

    const std::vector<RECT> around{{-3840, 0, 0, 2160}, {3840, 0, 7680, 2160}, {0, 2160, 3840, 4320}, {0, -2160, 3840, 0}};
    EXPECT_FALSE(StageAside(screen, around, most)) << "no corner is free: its picture goes instead";
}

TEST(StageLiveTest, WhereItBelongsIsKeptOnTheWindow)
{
    for (const RECT r : {RECT{0, 0, 1, 1}, RECT{-11, -11, 3851, 2100}, RECT{-3840, -200, -1200, 900}, RECT{7000, 3000, 9000, 4000}}) {
        ASSERT_TRUE(stage_aside::Packs(r));
        const RECT back = stage_aside::Unpack(stage_aside::Pack(r));
        EXPECT_TRUE(EqualRect(&back, &r));
        EXPECT_NE(stage_aside::Pack(r), 0u);
    }
    EXPECT_FALSE(stage_aside::Packs(RECT{0, 0, 40'000, 100}));
    EXPECT_FALSE(stage_aside::Packs(RECT{10, 10, 10, 20}));
}

TEST(StageLiveTest, WhatACapturedPictureStartsAt)
{
    const RECT window{92, 100, 908, 708}, frame{100, 100, 900, 700};
    EXPECT_EQ(CaptureOrigin(Size(800, 600), window, frame), CaptureOf::Frame);
    EXPECT_EQ(CaptureOrigin(Size(816, 608), window, frame), CaptureOf::Window);
    EXPECT_EQ(CaptureOrigin(Size(700, 600), window, frame), CaptureOf::Other);
}

TEST(StageLiveTest, OneLeftBesideTheScreensIsKnown)
{
    const RECT screens[] = {{0, 0, 3840, 2160}, {-1920, 0, 0, 1080}};
    EXPECT_TRUE(StageStray({3838, 2158, 5000, 3000}, screens));
    EXPECT_TRUE(StageStray({-5000, 1078, -1918, 2000}, screens));
    EXPECT_FALSE(StageStray({3838, 2000, 5000, 3000}, screens)); // hidden at an edge by its app, a strip of it to be seen
    EXPECT_FALSE(StageStray({3700, 2100, 5000, 3000}, screens));
    EXPECT_FALSE(StageStray({5000, 3000, 6000, 4000}, screens)); // kept out of sight on purpose
    EXPECT_FALSE(StageStray({3838, 2158, 3841, 2161}, screens)); // no window anyone uses
    EXPECT_FALSE(StageStray({-2, -400, 900, 2}, screens));
}

TEST(StageLiveTest, AButtonThatChangedNothingIsLeftAlone)
{
    EXPECT_TRUE(StageMissed(POINT{120, 16}, POINT{128, 20}, 96));
    EXPECT_FALSE(StageMissed(POINT{120, 16}, POINT{74, 16}, 96));
    EXPECT_TRUE(StageMissed(POINT{240, 32}, POINT{262, 40}, 216));
}

TEST(PresentsSeenTest, AFrameIsSeenOnceWindowsSaysSo)
{
    PresentsSeen s;
    s.Handed(1, 11, 0);
    s.Said(true, 10, 1);
    EXPECT_EQ(s.seen, 0u);
    EXPECT_NEAR(s.Stalled(60), 59, 0.01);
    s.Handed(2, 12, 62);
    s.Said(true, 11, 64);
    EXPECT_EQ(s.seen, 1u);
    EXPECT_LT(s.Stalled(70), 10);
    s.Said(true, 12, 72);
    EXPECT_EQ(s.seen, 2u);
    EXPECT_EQ(s.Stalled(500), 0) << "all of them are shown";
}

TEST(PresentsSeenTest, ADriverThatSaysNothingHoldsNothingUp)
{
    PresentsSeen s;
    for (int i = 1; i <= 100 && s.Known(); ++i) {
        s.Handed(unsigned(i), UINT(i), i * 16.0);
        s.Said(false, 0, i * 16.0 + 1);
    }
    EXPECT_FALSE(s.Known());
    EXPECT_EQ(s.Stalled(5000), 0);
    s.Fresh();
    EXPECT_FALSE(s.Known());
}

TEST(PresentsSeenTest, AskedAgainAfterAWhileItStartsAnew)
{
    PresentsSeen s;
    s.Handed(1, 1, 0);
    s.Said(true, 0, 1); // drawn ahead, unseen: nothing of it is shown
    s.Said(true, 0, 60'000);
    EXPECT_TRUE(s.Known()) << "the time it was not seen does not count";
    EXPECT_LT(s.Stalled(60'010), 20);
}
