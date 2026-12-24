// What WuYou may cost: which frames are drawn, on which power, and whether something only ever grows.
#include "performance.h"
#include "resource_watch.h"

#include <gtest/gtest.h>

namespace {

using namespace wuyou;

TEST(PerformanceTest, BalancedGoesByThePower)
{
    const PowerNow desktop{false, false, false}, plugged{true, false, false}, onBattery{true, true, false}, saving{true, false, true};
    const auto at = [](const wchar_t* level, const PowerNow& power) { return PerformanceFor(PerformanceLevelOf(level), power); };
    EXPECT_FALSE(at(L"balanced", desktop).lean);
    EXPECT_TRUE(at(L"balanced", desktop).sharp);
    EXPECT_FALSE(at(L"balanced", plugged).lean);
    EXPECT_FALSE(at(L"balanced", plugged).sharp);
    EXPECT_TRUE(at(L"balanced", onBattery).lean);
    EXPECT_TRUE(at(L"balanced", saving).lean);
    EXPECT_TRUE(at(L"sparing", desktop).lean); // as the user said, whatever the PC
    EXPECT_FALSE(at(L"effects", saving).lean);
    EXPECT_TRUE(at(L"effects", onBattery).sharp);
    EXPECT_EQ(PerformanceLevelOf(L"nonsense"), PerformanceLevel::Balanced);
}

TEST(PerformanceTest, SparingDrawsAboutSixtyFramesEvenly)
{
    EXPECT_EQ(LeanFrameStep(60), 1);
    EXPECT_EQ(LeanFrameStep(59.94), 1);
    EXPECT_EQ(LeanFrameStep(90), 1); // 45 a second would be seen
    EXPECT_EQ(LeanFrameStep(119.88), 2);
    EXPECT_EQ(LeanFrameStep(144), 2);
    EXPECT_EQ(LeanFrameStep(240), 4);
    EXPECT_EQ(LeanFrameStep(0), 1);
}

TEST(PerformanceTest, ASlowPcDrawsEverySecondFrame)
{
    FramePace pace;
    const auto run = [&](int fps, double rate, int step, double now) { pace.Ended(fps / 2, 500, rate, step, now); };
    run(70, 120, 1, 1000), run(70, 120, 1, 2000);
    EXPECT_EQ(pace.step, 1); // twice may be chance
    run(70, 120, 1, 3000);
    EXPECT_EQ(pace.step, 2);
    run(59, 120, 2, 4000), run(59, 120, 2, 5000), run(59, 120, 2, 6000);
    EXPECT_EQ(pace.step, 2); // it keeps up with that
    run(59, 120, 2, 700'000);
    EXPECT_EQ(pace.step, 1); // asked again after a while
    FramePace sixty; // never below 48 a second on purpose
    for (int i = 0; i < 9; ++i)
        sixty.Ended(15, 500, 60, 1, i * 1000.0);
    EXPECT_EQ(sixty.step, 1);
}

TEST(PerformanceTest, WhatOnlyGrowsIsNamedOnce)
{
    GrowthWatch handles{300};
    size_t is = 1000;
    int named = 0;
    for (int i = 0; i < 7; ++i, is += 100)
        named += handles.Look(is).has_value();
    EXPECT_EQ(named, 1);
    GrowthWatch steady{300};
    for (int i = 0; i < 100; ++i) // up and down with what is open
        EXPECT_FALSE(steady.Look(1000 + size_t(i % 4) * 200).has_value());
    GrowthWatch slight{300};
    for (int i = 0; i < 20; ++i)
        EXPECT_FALSE(slight.Look(1000 + size_t(i)).has_value());
}

} // namespace
