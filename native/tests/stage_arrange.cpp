#include "ui/stage_arrange.h"
#include "ui/stage_motion.h"

#include <gtest/gtest.h>

#include <cmath>
#include <cstdio>
#include <vector>

using namespace wuyou;

namespace {

constexpr RECT kArea{440, 24, 3816, 1960}; // a 4K screen beside the strip
constexpr POINT kMiddle{2128, 992};

LONG W(const RECT& r) { return r.right - r.left; }
LONG H(const RECT& r) { return r.bottom - r.top; }

void ExpectApart(const std::vector<RECT>& places, const RECT& area)
{
    for (size_t i = 0; i < places.size(); ++i) {
        EXPECT_GE(places[i].left, area.left);
        EXPECT_GE(places[i].top, area.top);
        EXPECT_LE(places[i].right, area.right);
        EXPECT_LE(places[i].bottom, area.bottom);
        for (size_t j = i + 1; j < places.size(); ++j) {
            RECT both{};
            EXPECT_FALSE(IntersectRect(&both, &places[i], &places[j])) << i << " over " << j << " of " << places.size();
        }
    }
}

TEST(StageArrangeTest, TwoStandBesideEachOther)
{
    const std::vector<StageTile> two{{{2400, 1500}, {}, false, kMiddle}, {{2400, 1500}, {}, false, {kMiddle.x + 5, kMiddle.y}}};
    const auto places = StageArrange(two, kArea, 24);
    ASSERT_EQ(places.size(), 2u);
    ExpectApart(places, kArea);
    EXPECT_EQ(places[0].left, kArea.left);
    EXPECT_EQ(places[1].right, kArea.right);
    EXPECT_EQ(H(places[0]), H(kArea));
    EXPECT_NEAR(W(places[0]), W(places[1]), 2);
    EXPECT_EQ(places[1].left - places[0].right, 24);
}

TEST(StageArrangeTest, SideFollowsWhereTheWindowIsLetGo)
{
    std::vector<StageTile> two{{{2400, 1500}, {}, false, kMiddle}, {{2400, 1500}, {}, false, {900, 900}}};
    auto places = StageArrange(two, kArea, 24);
    EXPECT_LT(places[1].left, places[0].left);
    two[1].at = {3500, 900};
    places = StageArrange(two, kArea, 24);
    EXPECT_GT(places[1].left, places[0].left);
}

TEST(StageArrangeTest, NeverOverEachOther)
{
    for (size_t n = 1; n <= 9; ++n)
        for (const RECT area : {kArea, RECT{0, 0, 1080, 1880}, RECT{240, 10, 1900, 1030}}) {
            std::vector<StageTile> tiles;
            for (size_t i = 0; i < n; ++i)
                tiles.push_back({{LONG(700 + 130 * i), LONG(900 - 60 * i)}, {}, false, {LONG(300 + 217 * i % 900), LONG(200 + 331 * i % 700)}});
            const auto places = StageArrange(tiles, area, 12);
            ASSERT_EQ(places.size(), n);
            ExpectApart(places, area);
        }
}

TEST(StageArrangeTest, AnUprightScreenStacksThem)
{
    const RECT area{0, 0, 1080, 1880};
    const std::vector<StageTile> two{{{1000, 700}, {}, false, {540, 900}}, {{1000, 700}, {}, false, {540, 1000}}};
    const auto places = StageArrange(two, area, 12);
    EXPECT_EQ(W(places[0]), 1080);
    EXPECT_LT(places[0].bottom, places[1].top);
}

TEST(StageArrangeTest, LeastSizesAreKept)
{
    const RECT area{240, 10, 1900, 1030};
    const std::vector<StageTile> two{{{900, 700}, {1050, 500}, false, {600, 500}}, {{900, 700}, {}, false, {1400, 500}}};
    const auto places = StageArrange(two, area, 12);
    ExpectApart(places, area);
    EXPECT_GE(W(places[0]), 1050);
    // One that cannot be sized keeps its size.
    const std::vector<StageTile> fixed{{{500, 640}, {}, true, {600, 500}}, {{900, 700}, {}, false, {1400, 500}}};
    const auto kept = StageArrange(fixed, area, 12);
    ExpectApart(kept, area);
    EXPECT_EQ(W(kept[0]), 500);
    EXPECT_EQ(H(kept[0]), 640);
}

TEST(StageArrangeTest, ASmallWindowIsNotBlownUp)
{
    const std::vector<StageTile> two{{{500, 700}, {}, false, {900, 900}}, {{2400, 1500}, {}, false, {2600, 900}}};
    const auto places = StageArrange(two, kArea, 24);
    ExpectApart(places, kArea);
    EXPECT_LE(W(places[0]), 750);
    EXPECT_GT(W(places[1]), 1700);
}

TEST(StageArrangeTest, OverlapIsSeen)
{
    EXPECT_TRUE(StageOverlap(std::vector<RECT>{{0, 0, 100, 100}, {50, 50, 150, 150}}));
    EXPECT_FALSE(StageOverlap(std::vector<RECT>{{0, 0, 100, 100}, {99, 0, 200, 100}}));
}

TEST(StageMotionTest, EaseLandsSoftlyAndNeverPasses)
{
    EXPECT_FLOAT_EQ(StageEase(0), 0);
    EXPECT_FLOAT_EQ(StageEase(1), 1);
    float last = 0;
    for (int i = 1; i <= 200; ++i) {
        const float v = StageEase(float(i) / 200);
        EXPECT_GE(v, last);
        EXPECT_LE(v, 1.0001f);
        last = v;
    }
    EXPECT_LT(StageEase(0.02f), 0.02f) << "off softly";
    EXPECT_GT(StageEase(0.45f), 0.9f) << "most of the way quickly";
    EXPECT_GT(StageEase(0.8f), 0.99f) << "as good as there when the window comes up under it";
}

TEST(StageMotionTest, StepsAndLengths)
{
    for (const bool toStrip : {false, true}) {
        const StageStep from = StageFlightStep(0, toStrip), to = StageFlightStep(1, toStrip), mid = StageFlightStep(0.25f, toStrip);
        EXPECT_FLOAT_EQ(from.x + from.y + from.size + from.turn + from.lean, 0);
        EXPECT_FLOAT_EQ(to.x + to.y + to.size + to.turn, 4);
        EXPECT_NEAR(to.lean, 0, 1e-5);
        EXPECT_LT(mid.y, mid.x);
        EXPECT_EQ(mid.size > mid.x, toStrip);
    }
    EXPECT_FLOAT_EQ(StageLength(2000, 172, 0), 2000);
    EXPECT_NEAR(StageLength(2000, 172, 1), 172, 0.01);
    EXPECT_LT(StageLength(2000, 172, 0.5f), (2000 + 172) / 2);
}

} // namespace
