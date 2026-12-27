#include "ui/stage_motion.h"

#include <gtest/gtest.h>

namespace wuyou {
namespace {

// The shadow of a picture that flies and its window's own are to look as one.
TEST(StageShadeTest, NoneWhereTheWindowIsSeen)
{
    for (const bool bare : {false, true})
        for (const bool toStrip : {false, true})
            EXPECT_EQ(StageFlightShade(toStrip ? 0.f : 1.f, toStrip, bare, true), 0.f);
}

TEST(StageShadeTest, AMaximizedWindowHasNone)
{
    EXPECT_EQ(StageFlightShade(0, true, true, false), 0.f) << "as it sets off";
    EXPECT_EQ(StageFlightShade(1, true, true, false), 1.f) << "in its card";
    EXPECT_EQ(StageFlightShade(0, false, true, false), 1.f) << "out of its card";
    EXPECT_EQ(StageFlightShade(1, false, true, false), 0.f) << "back at its place";
    EXPECT_EQ(StageFlightShade(0, true, false, false), 1.f) << "any other has one all the way";
    EXPECT_EQ(StageFlightShade(1, false, false, false), 1.f);
}

TEST(StageShadeTest, NeverAtOnce)
{
    EXPECT_EQ(StageShadeStep(-1, 0.7f, 16), 0.7f) << "not drawn yet: as it is to be";
    float is = 1;
    int frames = 0;
    for (; is > 0 && frames < 100; ++frames) {
        const float next = StageShadeStep(is, 0, 1000.0 / 240);
        EXPECT_LE(is - next, 0.08f);
        is = next;
    }
    EXPECT_NEAR(frames * 1000.0 / 240, kStageShadeMs, 6);
    EXPECT_EQ(StageShadeStep(0.5f, 1, 0), 0.5f);
}

} // namespace
} // namespace wuyou
