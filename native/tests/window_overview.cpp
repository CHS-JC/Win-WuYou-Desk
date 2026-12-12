#include "motion.h"
#include "ui/overview_layout.h"

#include <gtest/gtest.h>

using namespace atrium;

namespace {

bool Overlap(const D2D1_RECT_F& a, const D2D1_RECT_F& b) { return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom; }

float Width(const D2D1_RECT_F& r) { return r.right - r.left; }
float Height(const D2D1_RECT_F& r) { return r.bottom - r.top; }

} // namespace

TEST(WindowOverviewTest, OneWindowShrinksIntoTheMiddle)
{
    const D2D1_RECT_F area = D2D1::RectF(0, 0, 1600, 900);
    const auto places = SpreadWindows({D2D1::SizeF(1600, 900)}, area, 40, 58, 0.72f);
    ASSERT_EQ(places.size(), 1u);
    EXPECT_NEAR(Width(places[0]), 1600 * 0.72f, 0.5f) << "never larger than maxScale of its size";
    EXPECT_NEAR(Height(places[0]), 900 * 0.72f, 0.5f);
    EXPECT_NEAR((places[0].left + places[0].right) / 2, 800, 0.5f);
    EXPECT_NEAR((places[0].top + places[0].bottom) / 2, 450, 0.5f);
}

TEST(WindowOverviewTest, ManyWindowsFitWithoutOverlapKeepingProportions)
{
    const D2D1_RECT_F area = D2D1::RectF(56, 64, 1864, 980);
    std::vector<D2D1_SIZE_F> sizes;
    for (int i = 0; i < 9; ++i)
        sizes.push_back(D2D1::SizeF(float(800 + 90 * i), float(500 + 40 * (i % 3))));
    const auto places = SpreadWindows(sizes, area, 40, 58, 0.72f);
    ASSERT_EQ(places.size(), sizes.size());
    const float scale = Width(places[0]) / sizes[0].width;
    for (size_t i = 0; i < places.size(); ++i) {
        EXPECT_GE(places[i].left, area.left - 0.5f);
        EXPECT_LE(places[i].right, area.right + 0.5f);
        EXPECT_GE(places[i].top, area.top - 0.5f);
        EXPECT_LE(places[i].bottom, area.bottom + 0.5f);
        EXPECT_NEAR(Width(places[i]) / sizes[i].width, scale, 1e-3f) << "one scale for all";
        EXPECT_NEAR(Height(places[i]) / sizes[i].height, scale, 1e-3f);
        for (size_t j = 0; j < i; ++j)
            EXPECT_FALSE(Overlap(places[i], places[j])) << i << " over " << j;
    }
    EXPECT_GT(scale, 0.2f) << "as large as they fit";
}

TEST(WindowOverviewTest, RowsKeepTheOrder)
{
    std::vector<D2D1_SIZE_F> sizes(6, D2D1::SizeF(1000, 700));
    const auto places = SpreadWindows(sizes, D2D1::RectF(0, 0, 1800, 1000), 40, 58, 0.72f);
    for (size_t i = 1; i < places.size(); ++i) {
        const bool sameRow = std::fabs(places[i].top - places[i - 1].top) < 1;
        if (sameRow)
            EXPECT_GT(places[i].left, places[i - 1].left) << "left to right in a row";
        else
            EXPECT_GT(places[i].top, places[i - 1].top) << "the next row below";
    }
}

TEST(WindowOverviewTest, NothingToSpread)
{
    EXPECT_TRUE(SpreadWindows({}, D2D1::RectF(0, 0, 100, 100), 10, 10, 1).empty());
    const auto none = SpreadWindows({D2D1::SizeF(100, 100)}, D2D1::RectF(0, 0, 0, 0), 10, 10, 1);
    ASSERT_EQ(none.size(), 1u);
    EXPECT_EQ(Width(none[0]), 0.f);
}

TEST(WindowOverviewTest, ArrowsGoToTheNearestThatWay)
{
    // Two rows: 0 1 2 / 3 4
    const std::vector<D2D1_RECT_F> places = {D2D1::RectF(0, 0, 100, 80), D2D1::RectF(140, 0, 240, 80), D2D1::RectF(280, 0, 380, 80),
                                             D2D1::RectF(70, 140, 170, 220), D2D1::RectF(210, 140, 310, 220)};
    EXPECT_EQ(SpreadToward(places, 0, 1, 0), 1u);
    EXPECT_EQ(SpreadToward(places, 1, -1, 0), 0u);
    EXPECT_EQ(SpreadToward(places, 2, 1, 0), 2u) << "none further: stays";
    EXPECT_EQ(SpreadToward(places, 1, 0, 1), 3u) << "below, nearest across (a tie: the first)";
    EXPECT_EQ(SpreadToward(places, 2, 0, 1), 4u);
    EXPECT_EQ(SpreadToward(places, 4, 0, -1), 1u);
    EXPECT_EQ(SpreadToward(places, 3, 1, 0), 4u);
    EXPECT_EQ(SpreadToward(places, 9, 1, 0), 9u) << "out of range: as is";
}

TEST(WindowOverviewTest, SpeedsAsTheGenies)
{
    // overviewSpeed and switcherSpeed: the faster, the shorter; an unknown value is normal.
    EXPECT_LT(motion::SpeedPace(L"fastest"), motion::SpeedPace(L"fast"));
    EXPECT_LT(motion::SpeedPace(L"fast"), motion::SpeedPace(L"normal"));
    EXPECT_LT(motion::SpeedPace(L"normal"), motion::SpeedPace(L"slow"));
    EXPECT_FLOAT_EQ(motion::SpeedPace(L"normal"), 1.f);
    for (const wchar_t* unknown : {L"", L"turbo", L"NORMAL", L"Slow"})
        EXPECT_FLOAT_EQ(motion::SpeedPace(unknown), 1.f) << "unknown: normal";

    // A spring given pace times the response takes pace times as long to get as far.
    const float pace = motion::SpeedPace(L"slow");
    const motion::Spring usual{0.46f, 1.f}, slow{0.46f * pace, 1.f};
    float x1 = 0, v1 = 0, x2 = 0, v2 = 0;
    usual.Step(x1, v1, 1, 0.2f);
    slow.Step(x2, v2, 1, 0.2f * pace);
    EXPECT_NEAR(x1, x2, 1e-4f);
}
