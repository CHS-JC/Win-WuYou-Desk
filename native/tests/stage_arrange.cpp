#include "ui/stage_arrange.h"
#include "ui/stage_calm.h"
#include "ui/stage_learn.h"
#include "ui/stage_motion.h"
#include "ui/stage_way.h"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <span>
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

// Taken as they stand, left to right, no split has room for all three; with the outer two one above the other there is.
TEST(StageArrangeTest, ChangesPlacesWhereOnlyThatHasRoom)
{
    const std::vector<StageTile> three{
        {{2000, 900}, {2000, 900}, false, {900, 992}}, {{1300, 1200}, {1300, 1200}, false, {2128, 992}}, {{2000, 900}, {2000, 900}, false, {3300, 992}}};
    const auto places = StageArrange(three, kArea, 24);
    ASSERT_EQ(places.size(), 3u);
    ExpectApart(places, kArea);
    for (size_t i = 0; i < places.size(); ++i) {
        EXPECT_GE(W(places[i]), three[i].least.cx) << i;
        EXPECT_GE(H(places[i]), three[i].least.cy) << i;
    }
}

// Its app would not make it smaller: planned so, it would stick out of its place, and of the screen.
TEST(StageArrangeTest, NeverSmallerThanItGetsNorOffTheScreen)
{
    const StageTile tile{{1500, 1000}, {1000, 800}, false, kMiddle};
    for (const RECT& slot : {RECT{3216, 1460, 3816, 1960}, RECT{440, 24, 1040, 524}, RECT{2000, 24, 2600, 1960}}) {
        const RECT at = StageFit(tile, slot, kArea);
        EXPECT_GE(W(at), 1000);
        EXPECT_GE(H(at), 800);
        EXPECT_GE(at.left, kArea.left);
        EXPECT_GE(at.top, kArea.top);
        EXPECT_LE(at.right, kArea.right);
        EXPECT_LE(at.bottom, kArea.bottom);
    }
}

TEST(StageArrangeTest, KnowsWhenThereIsNoRoom)
{
    // A 4K screen at 150 %: settings, a chat and an editor that all want to be wide.
    std::vector<StageTile> three{
        {{1500, 1100}, {1470, 1020}, false, kMiddle}, {{1300, 1100}, {1200, 1000}, false, kMiddle}, {{2400, 1500}, {1200, 1000}, false, kMiddle}};
    EXPECT_TRUE(StageCrowded(three, StageSlots(three, kArea, 24)));
    three.pop_back();
    EXPECT_FALSE(StageCrowded(three, StageSlots(three, kArea, 24)));
}

TEST(StageArrangeTest, ASmallWindowIsNotBlownUp)
{
    const std::vector<StageTile> two{{{500, 700}, {}, false, {900, 900}}, {{2400, 1500}, {}, false, {2600, 900}}};
    const auto places = StageArrange(two, kArea, 24);
    ExpectApart(places, kArea);
    EXPECT_LE(W(places[0]), 750);
    EXPECT_GT(W(places[1]), 1700);
}

// Two columns, the right one of two windows: |A|B|
//                                            | |C|
const std::vector<RECT> kSlots{{0, 0, 1000, 1000}, {1012, 0, 2000, 494}, {1012, 506, 2000, 1000}};
const std::vector<SIZE> kNoLeast(3);

std::vector<RECT> Sized(size_t k, RECT to, const std::vector<SIZE>& least = kNoLeast) { return StageResize(kSlots, k, kSlots[k], to, least, 12); }

TEST(StageResizeTest, TheOthersFollowABorder)
{
    auto r = Sized(0, {0, 0, 1200, 1000});
    EXPECT_EQ(r[0].right, 1200);
    EXPECT_EQ(r[1].left, 1212);
    EXPECT_EQ(r[2].left, 1212);
    EXPECT_EQ(r[1].right, 2000);
    EXPECT_EQ(r[1].bottom, 494);
    // From the other side: the window above it comes along, though only A lies between them.
    r = Sized(2, {800, 506, 2000, 1000});
    EXPECT_EQ(r[0].right, 788);
    EXPECT_EQ(r[1].left, 800);
    EXPECT_EQ(r[2].left, 800);
    // A corner moves two borders.
    r = Sized(1, {900, 0, 2000, 700});
    EXPECT_EQ(r[0].right, 888);
    EXPECT_EQ(r[1].bottom, 700);
    EXPECT_EQ(r[2].top, 712);
    EXPECT_EQ(r[2].left, 900);
    EXPECT_EQ(r[0].bottom, 1000) << "A does not end at B's lower border";
}

TEST(StageResizeTest, StopsAtTheLeastSize)
{
    const std::vector<SIZE> least{{400, 300}, {600, 200}, {300, 200}};
    auto r = Sized(0, {0, 0, 1900, 1000}, least);
    EXPECT_EQ(r[1].right - r[1].left, 600);
    EXPECT_EQ(r[0].right, r[1].left - 12) << "its own border stops too: let go, it comes back";
    r = Sized(1, {100, 0, 2000, 494}, least);
    EXPECT_EQ(r[0].right, 400);
}

TEST(StageResizeTest, OuterEdgesMoveAlone)
{
    const auto r = Sized(0, {100, 50, 1000, 1000});
    EXPECT_EQ(r[0].left, 100);
    EXPECT_EQ(r[0].top, 50);
    EXPECT_TRUE(EqualRect(&r[1], &kSlots[1]) && EqualRect(&r[2], &kSlots[2]));
}

TEST(StageResizeTest, ASmallWindowMovesTheBorderOnlyPastItsSlot)
{
    const RECT small{300, 300, 700, 700};
    auto r = StageResize(kSlots, 0, small, {300, 300, 900, 700}, kNoLeast, 12);
    EXPECT_TRUE(EqualRect(&r[1], &kSlots[1]));
    r = StageResize(kSlots, 0, small, {300, 300, 1100, 700}, kNoLeast, 12);
    EXPECT_EQ(r[1].left, 1112);
}

// The recording: two above, one below as wide as the screen, made as narrow as the one over its left half.
TEST(StageFillsWorkTest, AMaximizedWindowInTheSizeOfAPart)
{
    const RECT work{0, 0, 1600, 900}, screen{0, 0, 1600, 1000};
    EXPECT_TRUE(StageFillsWork({0, 0, 1600, 900}, work, screen, 14));
    EXPECT_TRUE(StageFillsWork({-8, -8, 1608, 908}, work, screen, 14)) << "with its border";
    EXPECT_TRUE(StageFillsWork(screen, work, screen, 14));
    EXPECT_FALSE(StageFillsWork({208, 12, 892, 900}, work, screen, 14));
    EXPECT_FALSE(StageFillsWork({12, 12, 1588, 850}, work, screen, 14));
}

TEST(StageCloseUpTest, OnlyTheNeighbourInItsColumnGrows)
{
    const RECT area{0, 0, 1612, 1012};
    const RECT a{0, 0, 800, 1012}, b{812, 0, 1612, 500}, c{812, 512, 1612, 1012};
    const std::vector<char> free(2, 0);
    auto r = StageCloseUp(std::vector<RECT>{a, c}, area, free, 12); // b gone
    ASSERT_TRUE(r);
    EXPECT_TRUE(EqualRect(&(*r)[0], &a)) << "the one beside it stays as it is";
    EXPECT_TRUE((*r)[1].left == 812 && (*r)[1].top == 0 && (*r)[1].right == 1612 && (*r)[1].bottom == 1012);
    r = StageCloseUp(std::vector<RECT>{a, b}, area, free, 12); // c gone
    ASSERT_TRUE(r);
    EXPECT_TRUE(EqualRect(&(*r)[0], &a));
    EXPECT_EQ((*r)[1].bottom, 1012);
    EXPECT_FALSE(StageCloseUp(std::vector<RECT>{b, c}, area, free, 12)) << "both the whole width, flat: rather beside each other";
    EXPECT_FALSE(StageCloseUp(std::vector<RECT>{a, c}, area, std::vector<char>{0, 1}, 12)) << "it cannot be sized";
    EXPECT_FALSE(StageCloseUp(std::vector<RECT>{a, b, c}, area, std::vector<char>(3, 0), 12)) << "none has gone";
}

TEST(StageCloseUpTest, OfThreeInAColumnTheUpperOne)
{
    const RECT area{0, 0, 1612, 1000};
    const RECT a{0, 0, 800, 1000}, b{812, 0, 1612, 324}, d{812, 672, 1612, 1000};
    auto r = StageCloseUp(std::vector<RECT>{a, b, d}, area, std::vector<char>(3, 0), 12);
    ASSERT_TRUE(r);
    EXPECT_EQ((*r)[1].bottom, 660);
    EXPECT_TRUE(EqualRect(&(*r)[0], &a) && EqualRect(&(*r)[2], &d));
    const RECT up{0, 0, 800, 494}, up2{812, 0, 1612, 494};
    r = StageCloseUp(std::vector<RECT>{up, up2}, area, std::vector<char>(2, 0), 12); // a wide one below both
    ASSERT_TRUE(r);
    EXPECT_TRUE((*r)[0].bottom == 1000 && (*r)[1].bottom == 1000);
}

TEST(StageFillTest, TheNeighbourGrowsIntoTheRoomLeft)
{
    const RECT area{12, 12, 2012, 1212};
    const std::vector<char> free(3, 0);
    const std::vector<RECT> slots{{12, 624, 1000, 1212}, {12, 12, 1006, 612}, {1018, 12, 2012, 612}};
    auto r = StageFill(slots, 0, area, free, 12);
    EXPECT_EQ(r[0].right, 1006) << "in line with the one above";
    EXPECT_TRUE(StageNearRect(r[2], RECT{1018, 12, 2012, 1212}, 0)) << "down to the edge of the stage";
    EXPECT_TRUE(EqualRect(&r[1], &slots[1]));
    r = StageFill(slots, 0, area, std::vector<char>{0, 0, 1}, 12);
    EXPECT_EQ(r[2].bottom, 612) << "one that cannot be sized stays";
}

TEST(StageFillTest, OnlyWholeEdgesAndNotTheOneTheUserSized)
{
    const RECT area{0, 0, 2000, 1000};
    const std::vector<char> free(3, 0);
    // The room is only half as wide as the window over it: it stays free, as the user has it.
    std::vector<RECT> slots{{0, 506, 1500, 1000}, {0, 0, 994, 494}, {1006, 0, 2000, 494}};
    auto r = StageFill(slots, 0, area, free, 12);
    for (size_t i = 0; i < 3; ++i)
        EXPECT_TRUE(EqualRect(&r[i], &slots[i])) << i;
    // Nothing free: nothing moves.
    slots = {{0, 506, 2000, 1000}, {0, 0, 994, 494}, {1006, 0, 2000, 494}};
    r = StageFill(slots, 0, area, free, 12);
    for (size_t i = 0; i < 3; ++i)
        EXPECT_TRUE(EqualRect(&r[i], &slots[i])) << i;
}

TEST(StageRefitTest, SlotsKeepTheirPartAndTheirGaps)
{
    const RECT was{27, 27, 3813, 1955}, is{0, 0, 3840, 2160};
    const RECT a = StageSlotIn({27, 27, 1800, 1955}, was, is, 27), b = StageSlotIn({1827, 27, 3813, 1955}, was, is, 27);
    EXPECT_EQ(a.left, 0);
    EXPECT_EQ(a.top, 0);
    EXPECT_EQ(a.bottom, 2160);
    EXPECT_EQ(b.right, 3840);
    EXPECT_EQ(b.left - a.right, 27);
    const RECT back = StageSlotIn(b, is, was, 27);
    EXPECT_TRUE(StageNearRect(back, RECT{1827, 27, 3813, 1955}, 1)) << "and back as it was";
}

TEST(StageRefitTest, AWindowByItself)
{
    const RECT small{27, 27, 3813, 1955}, whole{0, 0, 3840, 2160};
    EXPECT_TRUE(StageNearRect(StageFrameIn(small, small, whole, 30, false), whole, 0)) << "from edge to edge it stays so";
    const RECT left{27, 27, 1500, 1955};
    EXPECT_TRUE(StageNearRect(StageFrameIn(left, small, whole, 30, false), RECT{0, 0, 1473, 2160}, 0)) << "its height goes along, its width is the user's";
    const RECT open{400, 300, 1400, 1100};
    EXPECT_TRUE(StageNearRect(StageFrameIn(open, small, whole, 30, false), open, 0));
    EXPECT_TRUE(StageNearRect(StageFrameIn({400, 1200, 1400, 2100}, whole, small, 30, false), RECT{400, 1055, 1400, 1955}, 0))
        << "the bar comes: out from under it";
    EXPECT_TRUE(StageNearRect(StageFrameIn({0, 0, 3840, 2160}, whole, small, 30, true), RECT{27, 27, 3867, 2187}, 2160))
        << "one that cannot be sized keeps its size";
}

TEST(StageArrangeTest, OverlapIsSeen)
{
    EXPECT_TRUE(StageOverlap(std::vector<RECT>{{0, 0, 100, 100}, {50, 50, 150, 150}}));
    EXPECT_FALSE(StageOverlap(std::vector<RECT>{{0, 0, 100, 100}, {99, 0, 200, 100}}));
}

namespace {

LONG Wide(const RECT& r) { return r.right - r.left; }
LONG Tall(const RECT& r) { return r.bottom - r.top; }

} // namespace

TEST(StageWayTest, FirstToItsPlaceThenItOpensUp)
{
    // The one above has gone: up, as large as it is, then down to where its lower edge was.
    const StageFromTo up{{1000, 1000, 1800, 1900}, {1000, 0, 1800, 1900}}, beside{{0, 0, 900, 1000}, {0, 0, 900, 1900}};
    const StageWay way = StageWayOf(std::array{up, beside});
    ASSERT_TRUE(way.two);
    RECT was = up.from;
    bool grew = false;
    for (int i = 0; i <= 200; ++i) {
        const float t = float(i) / 200;
        const RECT at = StageWayAt(up, way, t), other = StageWayAt(beside, way, t);
        EXPECT_LE(at.top, was.top);
        EXPECT_GE(Tall(at), Tall(was)) << "never smaller";
        EXPECT_EQ(Wide(at), 800);
        if (Tall(at) > 900 + 20)
            EXPECT_LT(at.top, 150) << "it opens up only as it is as good as there";
        grew |= Tall(at) > 900 + 20;
        EXPECT_TRUE(grew || Tall(other) <= 1000 + 25) << "the one beside it opens up with it";
        EXPECT_EQ(other.top, 0);
        was = at;
    }
    EXPECT_TRUE(EqualRect(&was, &up.to));
    const RECT start = StageWayAt(up, way, 0);
    EXPECT_TRUE(EqualRect(&start, &up.from));
}

TEST(StageWayTest, SmallerItDrawsInFirstThenGoes)
{
    const StageFromTo down{{1000, 0, 1800, 1900}, {1000, 800, 1800, 1700}};
    const StageWay way = StageWayOf(std::array{down});
    ASSERT_TRUE(way.two);
    for (int i = 0; i <= 200; ++i) {
        const RECT at = StageWayAt(down, way, float(i) / 200);
        if (at.top > 60)
            EXPECT_LT(Tall(at), 900 + 150);
        EXPECT_LE(at.bottom, 1900 + 1);
    }
}

TEST(StageWayTest, NothingStandsStillBetweenTheTwo)
{
    for (const LONG goes : {60, 400, 1000, 2400})
        for (const LONG grows : {60, 400, 1000, 2400}) {
            const StageFromTo w{{0, goes, 900, goes + 800}, {0, 0, 900, 800 + grows}};
            const StageWay way = StageWayOf(std::array{w});
            ASSERT_TRUE(way.two);
            RECT was = w.from;
            double most = 0, least = 1e9;
            for (int i = 1; i <= 50; ++i) { // both together, against how far each has to go
                const RECT at = StageWayAt(w, way, float(i) / 50);
                const double done = double(was.top - at.top) / goes + double(Tall(at) - Tall(was)) / grows;
                most = std::max(most, done);
                if (std::abs(float(i) / 50 - way.share) < 0.12f)
                    least = std::min(least, done);
                was = at;
            }
            EXPECT_GT(least, most * 0.2) << goes << " " << grows;
        }
}

// At the right, half the screen wide, and then all of it, and back: it opens up to the left, its right edge where it is.
TEST(StageWayTest, TheOuterEdgeStaysWhereItIs)
{
    const RECT all{18, 18, 2542, 1302}, right{1289, 18, 2542, 1302}, left{18, 18, 1271, 1302};
    for (const StageFromTo& w : {StageFromTo{all, right}, StageFromTo{right, all}, StageFromTo{all, left}, StageFromTo{left, all}}) {
        const StageWay way = StageWayOf(std::array{w});
        EXPECT_FALSE(way.two);
        for (int i = 0; i <= 1000; ++i) {
            const RECT at = StageWayAt(w, way, float(i) / 1000);
            if (w.from.right == w.to.right)
                EXPECT_EQ(at.right, 2542);
            if (w.from.left == w.to.left)
                EXPECT_EQ(at.left, 18);
        }
    }
}

// So too where another one of them goes its way in two steps, and where its edge does not stay quite where it is.
TEST(StageWayTest, NoEdgeGoesPastItsPlaceAcross)
{
    const StageFromTo up{{1000, 1000, 1800, 1900}, {1000, 0, 1800, 1900}};
    for (const StageFromTo& w : {StageFromTo{{1289, 18, 2542, 1302}, {18, 18, 2542, 1302}}, StageFromTo{{18, 18, 2542, 1302}, {1289, 18, 2542, 1302}},
                                 StageFromTo{{848, 18, 1694, 1302}, {18, 18, 1271, 1302}}, StageFromTo{{1289, 18, 2542, 1302}, {0, 0, 2560, 1440}}}) {
        const StageWay way = StageWayOf(std::array{up, w});
        ASSERT_TRUE(way.two);
        RECT was = w.from;
        for (int i = 1; i <= 1000; ++i) {
            const RECT at = StageWayAt(w, way, float(i) / 1000);
            EXPECT_GE((at.right - was.right) * (w.to.right >= w.from.right ? 1 : -1), -1);
            EXPECT_GE((at.left - was.left) * (w.to.left >= w.from.left ? 1 : -1), -1);
            was = at;
        }
        EXPECT_TRUE(EqualRect(&was, &w.to));
    }
}

// One of two beside each other makes room for a third, above it or below: its other edge stays where it is.
TEST(StageWayTest, TheBottomEdgeStaysWhereItIs)
{
    const RECT tall{1289, 18, 2542, 1302}, low{1289, 666, 2542, 1302}, high{1289, 18, 2542, 654}, lowNarrow{1700, 666, 2542, 1302};
    for (const StageFromTo& w : {StageFromTo{tall, low}, StageFromTo{tall, high}, StageFromTo{high, tall}, StageFromTo{tall, lowNarrow}})
        for (const bool other : {false, true}) { // one that goes its way in two steps meanwhile
            std::vector<StageFromTo> all{w};
            if (other)
                all.push_back({{0, 1000, 800, 1900}, {0, 0, 800, 1900 - 200}});
            const StageWay way = StageWayOf(all);
            EXPECT_EQ(way.two, other);
            for (int i = 0; i <= 1000; ++i) {
                const RECT at = StageWayAt(w, way, float(i) / 1000);
                if (w.from.bottom == w.to.bottom)
                    EXPECT_EQ(at.bottom, 1302);
                if (w.from.top == w.to.top)
                    EXPECT_EQ(at.top, 18);
                EXPECT_EQ(at.right, 2542);
            }
        }
}

// Two beside each other, one giving way to the other: never one over the other.
TEST(StageWayTest, TheOneBesideItKeepsClear)
{
    const StageFromTo shrinks{{868, 18, 2542, 1302}, {1289, 18, 2542, 1302}}, opens{{18, 18, 850, 1302}, {18, 18, 1271, 1302}};
    for (const bool up : {false, true}) {
        std::vector<StageFromTo> all{shrinks, opens};
        if (up)
            all.push_back({{1000, 2000, 1800, 2900}, {1000, 1400, 1800, 2900}});
        const StageWay way = StageWayOf(all);
        EXPECT_EQ(way.two, up);
        for (int i = 0; i <= 1000; ++i)
            EXPECT_LE(StageWayAt(opens, way, float(i) / 1000).right, StageWayAt(shrinks, way, float(i) / 1000).left);
    }
}

TEST(StageWayTest, WhatStaysWithTheRightEdge)
{
    EXPECT_TRUE(StageStaysRight({1289, 18, 2542, 1302}, {18, 18, 2542, 1302}));
    EXPECT_TRUE(StageStaysRight({1289, 18, 2542, 1302}, {0, 0, 2560, 1440}));
    EXPECT_FALSE(StageStaysRight({18, 18, 2542, 1302}, {0, 0, 2560, 1440})) << "the bar goes: it grows on all sides";
    EXPECT_FALSE(StageStaysRight({18, 18, 1271, 1302}, {18, 18, 2542, 1302}));
    EXPECT_FALSE(StageStaysRight({18, 18, 2542, 1302}, {18, 18, 2542, 1440}));
}

TEST(StageWayTest, OneMovementIsLeftAsItIs)
{
    const StageFromTo goes{{0, 0, 800, 900}, {500, 0, 1300, 900}}, grows{{0, 0, 800, 900}, {0, 0, 1300, 900}}, little{{8, 8, 808, 908}, {0, 0, 1300, 900}};
    const StageWay way = StageWayOf(std::array{goes, grows, little});
    EXPECT_FALSE(way.two);
    const RECT at = StageWayAt(grows, way, 0.4f), as = StageRectAt(grows.from, grows.to, StageSlideEase(0.4f));
    EXPECT_TRUE(EqualRect(&at, &as));
    // An edge that stays where it is does so to the pixel.
    const RECT a{100, 0, 1900, 900}, b{733, 0, 1900, 900};
    for (int i = 0; i <= 300; ++i)
        EXPECT_EQ(StageRectAt(a, b, float(i) / 300).right, 1900);
}

// Getting smaller: no window within a window. The new look waits until it all but fills what is seen, then it is there quickly.
TEST(StageLookTest, SmallerItWaitsUntilItCovers)
{
    const SIZE had{2000, 1400}, to{1000, 1400};
    EXPECT_FALSE(StageLookDue(had, SIZE{2000, 1400}, to));
    EXPECT_FALSE(StageLookDue(had, SIZE{1500, 1400}, to));
    EXPECT_TRUE(StageLookDue(had, SIZE{1100, 1400}, to));
    EXPECT_FALSE(StageLookOver(to, SIZE{1500, 1400}, to));
    EXPECT_TRUE(StageLookOver(to, SIZE{1100, 1400}, to));
}

TEST(StageLookTest, LargerItComesAtOnce)
{
    const SIZE had{1000, 1000}, to{2000, 1400};
    EXPECT_TRUE(StageLookDue(had, SIZE{1010, 1004}, to));
    EXPECT_TRUE(StageLookOver(to, SIZE{1010, 1004}, to)) << "whole, not through the old one";
    EXPECT_TRUE(StageLookDue(had, had, SIZE{1000, 1000})) << "as large as before: nothing to wait for";
}

// Taller and narrower: below the old look the new one is needed at once, over it not yet.
TEST(StageLookTest, OneSideEach)
{
    const SIZE had{2000, 900}, at{1700, 1100}, to{1200, 1400};
    EXPECT_TRUE(StageLookDue(had, at, to));
    EXPECT_FALSE(StageLookOver(to, at, to));
    EXPECT_TRUE(StageLookOver(to, SIZE{1300, 1350}, to));
    EXPECT_TRUE(StageLookOver(to, to, to));
}

// One that has not drawn all of its new size is seen as far as it goes: waiting for the rest would never end.
TEST(StagePulledTest, IntoTheNewWorkArea)
{
    const RECT work{12, 12, 1588, 900}, beside{-690, 998, 10, 1894}; // it waits beside the screens, at the lower left
    EXPECT_TRUE(StagePulled(RECT{12, 12, 712, 900}, beside, work));
    EXPECT_TRUE(StagePulled(RECT{12, 12, 711, 900}, beside, work)) << "less the last pixel";
    EXPECT_FALSE(StagePulled(beside, beside, work));
    EXPECT_FALSE(StagePulled(RECT{100, 12, 800, 900}, beside, work)) << "that is a place of its own";
    const RECT inside{300, 200, 900, 700};
    EXPECT_TRUE(StagePulled(inside, inside, work)) << "one within it stays";
}

TEST(StageLookTest, OneThatNeverCovers) { EXPECT_TRUE(StageLookOver(SIZE{800, 600}, SIZE{1500, 1400}, SIZE{1000, 1400})); }

TEST(StageMotionTest, EaseLandsSoftlyAndNeverPasses)
{
    const RECT small{100, 100, 500, 400}, large{200, 80, 1000, 700};
    LONG was = 400;
    for (int i = 0; i <= 500; ++i) {
        const RECT at = StageRectAt(small, large, float(i) / 500);
        EXPECT_GE(at.right - at.left, was) << "never a pixel back";
        was = at.right - at.left;
    }
    EXPECT_EQ(was, 800);
    EXPECT_FLOAT_EQ(StageSlideEase(0), 0);
    EXPECT_FLOAT_EQ(StageSlideEase(1), 1);
    for (int i = 1; i <= 100; ++i)
        EXPECT_GE(StageSlideEase(float(i) / 100), StageSlideEase(float(i - 1) / 100));
    EXPECT_LT(StageSlideEase(0.4f), 0.72f) << "the new look comes over it while it still moves";
    EXPECT_GT(StageSlideEase(0.9f), 0.9995f) << "there as the window is seen again";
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
    EXPECT_GT(StageEase(std::pow(kStageLanded, 1.22f)), 1 - 0.5f / 1800) << "there, to half a px of a 4K screen, when the window comes up under it";
}

// One that takes more than its place is never over the edge of the area.
TEST(StageArrangeTest, ShiftKeepsWhatTakesMoreInside)
{
    const RECT area{208, 12, 1588, 888}, to{1200, 500, 1588, 888};
    const auto same = [](const RECT& a, const RECT& b) { return EqualRect(&a, &b) != FALSE; };
    EXPECT_TRUE(same(StageShift(RECT{1200, 500, 1700, 900}, to, area), RECT{1088, 488, 1588, 888}));
    EXPECT_TRUE(same(StageShift(RECT{208, 12, 708, 400}, RECT{208, 12, 600, 400}, area), RECT{208, 12, 708, 400})) << "room enough where it is";
    EXPECT_TRUE(same(StageShift(RECT{1200, 500, 1588, 888}, to, area), to));
    EXPECT_TRUE(same(StageShift(RECT{0, 0, 2000, 1000}, to, area), RECT{208, 12, 2208, 1012})) << "too large for all of it: its title bar can be reached";
    EXPECT_TRUE(same(StageShift(RECT{1598, 998, 1898, 1298}, to, area), RECT{1598, 998, 1898, 1298})) << "smaller: only on its way";
    EXPECT_TRUE(same(StageShift(RECT{0, 0, 900, 900}, to, RECT{}), RECT{0, 0, 900, 900}));
}

TEST(StageArrangeTest, ItsOwnSizeInTheMiddle)
{
    const RECT r = StageMiddle({1400, 1000}, kArea, {400, 300}, {}, true);
    EXPECT_EQ(W(r), 1400);
    EXPECT_EQ(H(r), 1000);
    EXPECT_EQ((r.left + r.right) / 2, kMiddle.x);
    EXPECT_EQ((r.top + r.bottom) / 2, kMiddle.y);
    // Left over from a set: half as wide as the screen, and as tall.
    const RECT part = StageMiddle({1680, 1936}, kArea, {400, 300}, {}, true);
    EXPECT_EQ(W(part), W(kArea) * 5 / 8);
    EXPECT_EQ(H(part), H(kArea) * 4 / 5);
    EXPECT_EQ(W(StageMiddle({600, 1936}, kArea, {400, 300}, {900, 0}, true)), 900) << "no larger than it takes";
    EXPECT_EQ(H(StageMiddle({600, 1936}, kArea, {400, 1700}, {}, true)), 1700) << "nor smaller";
    EXPECT_TRUE(StageNearRect(StageMiddle({3376, 1936}, kArea, {}, {}, true), kArea, 0)) << "all of it is a size of its own";
    EXPECT_TRUE(StageNearRect(StageMiddle({9000, 9000}, kArea, {}, {}, true), kArea, 0)) << "from a larger screen";
    const RECT fixed = StageMiddle({500, 2400}, kArea, {}, {}, false);
    EXPECT_EQ(H(fixed), 2400) << "it cannot be sized";
    EXPECT_EQ(fixed.top, kArea.top) << "its title bar is on the screen";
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
    for (const bool toStrip : {false, true}) {
        const StageStep there = StageFlightStep(kStageLanded, toStrip), near_ = StageFlightStep(kStageLanded - 0.001f, toStrip);
        EXPECT_EQ(there.x + there.y + there.size + there.turn, 4);
        EXPECT_LT((1 - near_.size) * 3800 / 2, 0.75f) << "it does not jump onto its place";
        EXPECT_LT((1 - near_.x) * 2000, 1.f);
    }
    EXPECT_EQ(StageSharp(400, 484), 0) << "on its card the small one";
    EXPECT_EQ(StageSharp(1.5f * 484, 484), 1) << "never drawn out";
    EXPECT_FLOAT_EQ(StageLength(2000, 172, 0), 2000);
    EXPECT_NEAR(StageLength(2000, 172, 1), 172, 0.01);
    EXPECT_LT(StageLength(2000, 172, 0.5f), (2000 + 172) / 2);
}

// A window as apps draw them: a title bar, lines of text with a side bar beside them, and a bar at the bottom.
struct Drawn {
    int w, h;
    std::vector<uint8_t> px;
    Drawn(int wide, int tall) : w(wide), h(tall), px(size_t(wide) * size_t(tall) * 4, 250) {}
    void Fill(int l, int t, int r, int b, uint8_t c)
    {
        for (int y = t; y < b; ++y)
            for (int x = l; x < r; ++x)
                for (size_t k = 0; k < 3; ++k)
                    px[(size_t(y) * size_t(w) + size_t(x)) * 4 + k] = c;
    }
    StageCalm Calm() const { return StageCalmOf(px.data(), w, h, size_t(w) * 4); }
};

TEST(StageCalmTest, BetweenTheTextAndTheBarBelow)
{
    Drawn d(1200, 800);
    d.Fill(0, 0, 1200, 40, 40);     // the title bar
    d.Fill(0, 40, 200, 760, 90);    // the side bar goes through
    d.Fill(0, 760, 1200, 800, 60);  // what is at the bottom
    for (int y = 60; y < 500; y += 24)
        for (int x = 230; x < 900; x += 14)
            d.Fill(x, y, x + 8, y + 12, 20);
    const StageCalm calm = d.Calm();
    ASSERT_TRUE(calm.rows);
    EXPECT_GE(calm.rows.at, 500);
    EXPECT_LE(calm.rows.at + calm.rows.length, 760);
    EXPECT_GT(calm.rows.length, 200);
    ASSERT_TRUE(calm.columns);
    EXPECT_GE(calm.columns.at, 890);
    // Text all the way down: between two lines of it.
    for (int y = 60; y < 750; y += 24)
        for (int x = 230; x < 900; x += 14)
            d.Fill(x, y, x + 8, y + 12, 20);
    const StageCalm dense = d.Calm();
    ASSERT_TRUE(dense.rows);
    EXPECT_GE((dense.rows.at + dense.rows.length / 2 - 60) % 24, 12) << "no line of text is drawn out";
}

TEST(StageCalmTest, NowhereInAPhoto)
{
    Drawn d(900, 700);
    for (int y = 0; y < 700; ++y)
        for (int x = 0; x < 900; ++x)
            d.Fill(x, y, x + 1, y + 1, uint8_t((x * 7 + y * 31 + x * y / 5) & 255));
    const StageCalm calm = d.Calm();
    EXPECT_FALSE(calm.rows);
    EXPECT_FALSE(calm.columns);
    EXPECT_FALSE(StageCalmOf(nullptr, 900, 700, 3600).rows);
}

TEST(StageCalmTest, TheParts)
{
    const StageRun run{500, 200};
    const auto whole = [](const StageParts& p, float want) {
        float at = 0;
        for (size_t i = 0; i < p.count; ++i) {
            EXPECT_FLOAT_EQ(p.parts[i].at, at) << "no gap";
            at = p.parts[i].end;
        }
        EXPECT_FLOAT_EQ(at, want);
    };
    const StageParts more = StagePartsOf(run, 800, 900);
    whole(more, 900);
    ASSERT_EQ(more.count, 3u);
    EXPECT_FLOAT_EQ(more.parts[2].to - more.parts[2].from, more.parts[2].end - more.parts[2].at) << "what is at the bottom as large as it is";
    EXPECT_FLOAT_EQ(more.parts[2].to, 800);
    const StageParts less = StagePartsOf(run, 800, 700);
    whole(less, 700);
    EXPECT_FLOAT_EQ(less.parts[1].to, 800) << "it stays at the edge that moves";
    whole(StagePartsOf(run, 800, 400), 400);
    whole(StagePartsOf(run, 800, 800), 800);
    whole(StagePartsOf(StageRun{}, 800, 700), 700);
    whole(StagePartsOf(StageRun{}, 800, 900), 800); // nowhere: it does not reach
    EXPECT_TRUE(StageBends(run, 2000, 2200)) << "the taskbar goes";
    EXPECT_TRUE(StageBends(run, 2200, 2010));
    EXPECT_FALSE(StageBends(StageRun{500, 60}, 2200, 2010)) << "not so much to leave out";
    EXPECT_FALSE(StageBends(run, 1000, 2000)) << "laid out anew";
    EXPECT_FALSE(StageBends(StageRun{}, 2000, 2200));

    // How it looks in the new size is seen while it still grows: at first just what the old picture showed, then more of what is
    // new, all of it in the one place where that was drawn out.
    const StageRun open = StageOpensAt(run, 800, 900);
    for (const float want : {800.f, 830.f, 899.f, 900.f}) {
        const StageParts now = StagePartsOf(open, 900, want);
        whole(now, want);
        EXPECT_FLOAT_EQ(now.parts[0].from, 0);
        EXPECT_FLOAT_EQ(now.parts[now.count - 1].to, 900) << "what is at the bottom stays at the edge that moves";
        if (want < 899)
            EXPECT_FLOAT_EQ(now.parts[0].end, float(run.at + run.length / 2));
    }
    EXPECT_FALSE(StageOpensAt(run, 900, 800)) << "it gets smaller: its picture leaves that out";
    EXPECT_FALSE(StageOpensAt(StageRun{}, 800, 900));
}

// A list at the side stays at the top down to its own button, which goes with the edge; of what is beside it only the line to
// write in does, or nothing (`page`).
struct TwoParts {
    static Drawn At(int tall, bool page, int scrolled = 0)
    {
        Drawn d(1280, tall);
        d.Fill(0, 0, 1280, 40, 40);
        d.Fill(300, 40, 302, tall, 120);
        for (int y = 60; y + 30 < tall - 60; y += 40) // as many as there is room for
            d.Fill(20, y, 60 + (y * 7) % 180, y + 14, uint8_t(20 + y % 50));
        d.Fill(20, tall - 50, 280, tall - 20, 60);
        if (page) {
            d.Fill(600, 300 - scrolled, 900, 380 - scrolled, 10);
            d.Fill(480, 420 - scrolled, 1000, 470 - scrolled, 180);
            return d;
        }
        for (int i = 0; i < 14; ++i) // the last message is at the bottom
            d.Fill(340, tall - 160 - i * 60, 420 + (i * 97) % 600, tall - 130 - i * 60, uint8_t(30 + i * 9));
        d.Fill(302, tall - 100, 1280, tall - 98, 120);
        d.Fill(1150, tall - 50, 1250, tall - 20, 20);
        return d;
    }
    static StageLook Look(const Drawn& d) { return StageLookOf(d.px.data(), d.w, d.h, size_t(d.w) * 4); }
};

TEST(StageLearnTest, EachPartAsItsAppHasIt)
{
    for (const bool page : {false, true}) {
        const Drawn low = TwoParts::At(1000, page), tall = TwoParts::At(1120, page);
        StageLearner learner;
        const HWND window = reinterpret_cast<HWND>(4);
        EXPECT_EQ(learner.Seen(window, TwoParts::Look(low)).count, 0u) << "one look says nothing";
        const StageBands less = learner.Seen(window, TwoParts::Look(tall)), more = learner.Seen(window, TwoParts::Look(low));
        ASSERT_GE(less.count, page ? 1u : 2u); // all of the page fits between the list and its button
        EXPECT_EQ(less.by, -120);
        EXPECT_EQ(more.by, 120);
        // Drawn with it, the one is the other: no dot in another place as the new look takes over.
        const auto wrong = [&](const Drawn& from, const Drawn& to, const StageBands& bands) {
            int not_ = 0;
            for (size_t i = 0; i < bands.count; ++i) {
                const StageParts p = StagePartsOf(StageBandRun(bands, i, from.h), float(from.h), float(to.h));
                for (size_t k = 0; k < p.count; ++k) {
                    if (p.parts[k].to - p.parts[k].from <= 1)
                        continue; // what is new there
                    for (int y = int(p.parts[k].at); y < int(p.parts[k].end); ++y)
                        for (int x = bands.all[i].left; x < bands.all[i].right; ++x)
                            not_ += from.px[(size_t(y - int(p.parts[k].at) + int(p.parts[k].from)) * size_t(from.w) + size_t(x)) * 4] !=
                                    to.px[(size_t(y) * size_t(to.w) + size_t(x)) * 4];
                }
            }
            return not_;
        };
        EXPECT_LT(wrong(tall, low, less), 400) << page;
        EXPECT_LT(wrong(low, tall, more), 400) << page;
        const StageCalm known = StageCalmFor(StageCalm{{}, {}, more}, 1280, 1000, 1280, 1120);
        EXPECT_TRUE(known.Gives());
        const StageCalm open = StageOpensUp(known, 1000, 1120);
        ASSERT_EQ(open.bands.count, more.count);
        for (const float want : {1000.f, 1060.f, 1120.f})
            for (size_t i = 0; i < open.bands.count; ++i) {
                const StageParts p = StagePartsOf(StageBandRun(open.bands, i, 1120), 1120, want);
                EXPECT_FLOAT_EQ(p.parts[p.count - 1].end, want);
                EXPECT_FLOAT_EQ(p.parts[0].end, want < 1120 ? float(more.all[i].at) : 1120.f);
            }
        EXPECT_FALSE(StageCalmFor(StageCalm{{}, {}, more}, 1280, 1000, 900, 1120).Gives()) << "not so wide any more";
        EXPECT_FALSE(StageCalmFor(StageCalm{{}, {}, more}, 1280, 1000, 1280, 1400).Gives());
        // Something else is in it by then: what was learnt stays.
        EXPECT_EQ(learner.Seen(window, TwoParts::Look(Drawn(1280, 1120))).by, -120);
    }
}

TEST(StageLearnTest, NothingOfWhatDoesNotFit)
{
    Drawn a(900, 700), b(900, 760);
    for (Drawn* d : {&a, &b})
        for (int y = 0; y < d->h; ++y)
            for (int x = 0; x < 900; ++x)
                d->Fill(x, y, x + 1, y + 1, uint8_t((x * 7 + y * (d == &a ? 31 : 57) + x * y / 5) & 255));
    EXPECT_FALSE(StageLearn(TwoParts::Look(a), TwoParts::Look(b)));
    EXPECT_FALSE(StageLearn(TwoParts::Look(b), TwoParts::Look(a))) << "the lower one first";
    EXPECT_FALSE(StageLearn(TwoParts::Look(Drawn(900, 400)), TwoParts::Look(Drawn(900, 700)))) << "laid out anew";
    StageLearner many;
    for (uintptr_t i = 1; i < 40; ++i)
        many.Seen(reinterpret_cast<HWND>(i * 4), TwoParts::Look(a));
    EXPECT_EQ(many.Seen(reinterpret_cast<HWND>(4), TwoParts::Look(b)).count, 0u) << "only a few are kept";
}

TEST(StageArrangeTest, WindowsThatChangePlacesKeepApart)
{
    const auto most = [](std::span<const StageFromTo> all, const StageWay& way) {
        double over = 0;
        for (int i = 0; i <= 60; ++i) {
            const RECT a = StageWayAt(all[0], way, float(i) / 60), b = StageWayAt(all[1], way, float(i) / 60);
            EXPECT_EQ(a.right - a.left, all[0].to.right - all[0].to.left);
            if (RECT both{}; IntersectRect(&both, &a, &b))
                over = std::max(over, double(both.right - both.left) * double(both.bottom - both.top));
        }
        return over;
    };
    // The large one at the left was closed: one goes from the right to the left, the other up into its place.
    const std::array<StageFromTo, 2> pair{StageFromTo{{1500, 100, 2300, 600}, {300, 300, 1100, 800}},
                                          StageFromTo{{1650, 700, 2130, 1060}, {1600, 350, 2080, 710}}};
    StageWay way;
    EXPECT_GT(most(pair, way), 1000) << "over each other on the way, both directions at once";
    way.ahead = StageApart(pair);
    EXPECT_EQ(way.ahead, StageWay::Ahead::Across);
    EXPECT_LT(most(pair, way), 100);
    for (const StageFromTo& w : pair) {
        const RECT start = StageWayAt(w, way, 0), end = StageWayAt(w, way, 1);
        EXPECT_TRUE(EqualRect(&start, &w.from) && EqualRect(&end, &w.to));
    }
    const std::array<StageFromTo, 2> clear{StageFromTo{{0, 0, 800, 600}, {100, 0, 900, 600}}, StageFromTo{{900, 0, 1700, 600}, {1000, 0, 1800, 600}}};
    EXPECT_EQ(StageApart(clear), StageWay::Ahead::None) << "side by side all the way";
    EXPECT_EQ(StageApart(std::span(clear).first(1)), StageWay::Ahead::None);
}

TEST(StageArrangeTest, TurnedOnItsWayAWindowDoesNotStop)
{
    const RECT start{1100, 150, 2300, 1050}, there{12, 12, 2548, 1302};
    constexpr double kMs = 400, kFrame = 1000.0 / 165;
    for (const double turned : {40.0, 100.0, 180.0, 300.0})
        for (const bool back : {true, false}) {
            const RECT to = back ? start : RECT{12, 12, 1700, 1302};
            const StageFromTo old{start, there};
            const RECT was = StageWayAt(old, {}, float((turned - 12) / kMs)), is = StageWayAt(old, {}, float(turned / kMs));
            const StageCarry carry = StageCarryOf(was, is, 12, there, to);
            const auto at = [&](double t) { return carry.On(StageWayAt({is, to}, {}, float(t / kMs)), t); };
            const RECT first = at(0), end = at(kMs);
            EXPECT_TRUE(EqualRect(&first, &is) && EqualRect(&end, &to));
            const double speed = double(is.left - was.left) / 12 * kFrame;
            EXPECT_NEAR(double(at(kFrame).left - is.left), speed, std::abs(speed) * 0.35 + 2) << "goes on as fast as it was, at " << turned;
            for (double t = 0; t <= kMs; t += 4) {
                const RECT r = at(t);
                EXPECT_GE(r.left, there.left - 1) << "never past where it was going";
                EXPECT_LE(r.left, start.left + 1);
            }
        }
    const StageCarry none = StageCarryOf(start, start, 12, there, there);
    EXPECT_EQ(none.Of(0, 10), 0) << "it stood still";
}

TEST(StageArrangeTest, AnEdgeGoesWithTheMouse)
{
    const RECT is{0, 0, 1000, 600};
    const auto same = [](const RECT& a, const RECT& b) { return EqualRect(&a, &b) != FALSE; };
    EXPECT_TRUE(same(StageDragEdge(is, {-200, 50}, 1, 0, {300, 200}), RECT{0, 0, 800, 600})) << "the right one, not its height";
    EXPECT_TRUE(same(StageDragEdge(is, {200, 50}, -1, -1, {300, 200}), RECT{200, 50, 1000, 600})) << "a corner";
    EXPECT_TRUE(same(StageDragEdge(is, {-900, -900}, 1, 1, {300, 200}), RECT{0, 0, 300, 200})) << "no smaller than it takes";
    EXPECT_TRUE(same(StageDragEdge(is, {900, 0}, -1, 0, {300, 200}), RECT{700, 0, 1000, 600})) << "the other edge stays";
    EXPECT_TRUE(same(StageDragEdge(is, {0, 0}, 1, 0, {3000, 200}), is)) << "one that says it takes no less than more than it has";
}

} // namespace
