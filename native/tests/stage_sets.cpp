#include "shell/restores_as.h"
#include "ui/stage_merge.h"
#include "shell/opened_from.h"
#include "ui/stage_sets.h"
#include "ui/stage_fan_layout.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace wuyou;

namespace {

using Cards = std::vector<StageKeys>;

TEST(StageSetsTest, AppOfKey)
{
    EXPECT_EQ(StageAppOf(L"c:\\apps\\a.exe|1f"), L"c:\\apps\\a.exe");
    EXPECT_EQ(StageAppOf(L"shell:appsfolder\\x!app|2a"), L"shell:appsfolder\\x!app");
    EXPECT_EQ(StageAppOf(L"noBar"), L"noBar");
    EXPECT_TRUE(StageHasApp({L"a.exe|1", L"b.exe|2"}, L"b.exe"));
    EXPECT_FALSE(StageHasApp({L"a.exe|1"}, L"a"));
}

TEST(StageSetsTest, KeptCardsOfAnAppComeApart)
{
    Cards cards{{L"code|1", L"code|2"}, {L"a|3", L"b|4"}, {L"a|5", L"b|6", L"a|7", L"a|8"}, {}, {L"c|9"}};
    StageSplitSameApps(cards);
    EXPECT_EQ(cards, (Cards{{L"code|1"}, {L"code|2"}, {L"a|3", L"b|4"}, {L"a|5", L"b|6"}, {L"a|7"}, {L"a|8"}, {L"c|9"}}))
        << "each window can be picked; windows of different apps stay as the user put them together";
}

TEST(StageSetsTest, TheStripShowsAnAppOnce)
{
    const Cards sets{{L"code|1"}, {L"a|2"}, {L"code|3"}, {L"code|4", L"b|5"}, {}, {L"code|6", L"code|7"}, {L"a|8"}};
    EXPECT_EQ(StageFoldApps(sets), (Cards{{L"code|1", L"code|3", L"code|6", L"code|7"}, {L"a|2", L"a|8"}, {L"code|4", L"b|5"}}))
        << "one card where the most recent is; a set with another app stays as the user made it";
    EXPECT_TRUE(StageFoldApps({}).empty());
    EXPECT_EQ(StageFoldApps({{L"a|1"}, {L"b|2"}}), (Cards{{L"a|1"}, {L"b|2"}}));
}

TEST(StageSetsTest, KeepsTheSetsTheUserMade)
{
    using Set = std::vector<std::wstring>;

    // A window leaving the stage gets a card of its own; its app's other card stays as it is.
    Set stage = {L"a.exe|1", L"d.exe|5"};
    std::vector<Set> recent = {{L"c.exe|3"}, {L"a.exe|6", L"b.exe|2"}};
    auto added = StageApplyReplacedGroups(recent, stage, {L"d.exe|5"}, {L"a.exe|1"}, {});
    EXPECT_EQ(added, (std::vector<Set>{{L"a.exe|1"}}));
    EXPECT_EQ(stage, (Set{L"d.exe|5"}));
    EXPECT_EQ(recent, (std::vector<Set>{{L"a.exe|1"}, {L"c.exe|3"}, {L"a.exe|6", L"b.exe|2"}}));

    // A set going to the strip does not take in the cards of its apps.
    stage = {L"a.exe|1", L"b.exe|2"};
    recent = {{L"c.exe|3"}, {L"b.exe|8"}};
    StageApplyReplacedGroups(recent, stage, {L"c.exe|3"}, {L"a.exe|1", L"b.exe|2"}, {});
    EXPECT_EQ(stage, (Set{L"c.exe|3"}));
    EXPECT_EQ(recent, (std::vector<Set>{{L"a.exe|1", L"b.exe|2"}, {L"b.exe|8"}}));

    // Windows that were not together: a card for each, those of one app, too.
    stage = {};
    recent = {};
    added = StageApplyReplacedGroups(recent, stage, {L"a.exe|1"}, {}, {L"code.exe|2", L"c.exe|3", L"code.exe|4", L"code.exe|2"});
    EXPECT_EQ(added, (std::vector<Set>{{L"code.exe|2"}, {L"c.exe|3"}, {L"code.exe|4"}}));
    EXPECT_EQ(recent, added);
}

TEST(OpenedFromTest, OneMaker)
{
    EXPECT_TRUE(SameMaker(L"Tencent", L"tencent"));
    EXPECT_FALSE(SameMaker(L"Tencent", L"Google LLC")) << "a link opened out of a chat: the browser is an app by itself";
    EXPECT_FALSE(SameMaker(L"", L"")) << "neither says who made it";
    EXPECT_FALSE(SameMaker(L"Microsoft Corporation", L"Microsoft Corporation")) << "Word, started by Windows";
}

TEST(StageFanTest, WindowsSideBySide)
{
    const std::vector<D2D1_SIZE_F> two{{1600, 1000}, {900, 1000}};
    const StageFanLayout fan = LayStageFan(two, 1400);
    ASSERT_EQ(fan.cards.size(), 2u);
    EXPECT_LE(fan.cards[0].rect.right, fan.cards[1].rect.left) << "none over another";
    EXPECT_EQ(fan.cards[0].picture.bottom, fan.cards[1].picture.bottom) << "on one line";
    EXPECT_NEAR((fan.cards[0].picture.right - fan.cards[0].picture.left) / (fan.cards[0].picture.bottom - fan.cards[0].picture.top), 1.6f, 0.01f);
    EXPECT_LE(fan.size.width, 1400);
    // Beside a strip at the right: the first one next to it.
    const StageFanLayout right = LayStageFan(two, 1400, true);
    EXPECT_GE(right.cards[0].rect.left, right.cards[1].rect.right);
    EXPECT_NEAR(right.cards[0].rect.right, right.size.width - kStageFanPad, 0.01f);
}

TEST(StageFanTest, ManyWindowsAllStayInSight)
{
    for (size_t n = 1; n <= 20; ++n) {
        const StageFanLayout fan = LayStageFan(std::vector<D2D1_SIZE_F>(n, D2D1_SIZE_F{1600, 1000}), 900);
        ASSERT_EQ(fan.cards.size(), n);
        EXPECT_LE(fan.size.width, 900.5f) << n;
        for (const StageFanCard& card : fan.cards) {
            EXPECT_GE(card.rect.left, 0);
            EXPECT_LE(card.rect.right, fan.size.width);
            EXPECT_LE(card.rect.bottom, fan.size.height);
            EXPECT_GT(card.picture.right - card.picture.left, 60);
        }
    }
    EXPECT_TRUE(LayStageFan({}, 900).cards.empty());
    EXPECT_EQ(LayStageFan({{1600, 1000}, {1600, 1000}}, 50).cards.size(), 2u) << "no room at all: one below the other";
}

TEST(StageFanTest, ArrowKeys)
{
    EXPECT_EQ(StepStageFan(-1, 1, 3), 0);
    EXPECT_EQ(StepStageFan(0, 1, 3), 1);
    EXPECT_EQ(StepStageFan(2, 1, 3), 2);
    EXPECT_EQ(StepStageFan(0, -1, 3), 0);
    EXPECT_EQ(StepStageFan(-1, 1, 0), -1);
}

} // namespace

// A window let go on the stage beside others: where it is let go, its own size, kept on the stage.
TEST(StageDropRect, KeepsItsSizeWhereLetGo)
{
    const RECT area{300, 0, 2300, 1400};
    const RECT r = wuyou::StageDropRect(SIZE{800, 600}, false, 0, POINT{1000, 700}, area);
    EXPECT_EQ(r.right - r.left, 800);
    EXPECT_EQ(r.bottom - r.top, 600);
    EXPECT_EQ(r.left, 600);
    EXPECT_EQ(r.top, 400);
    // Let go near the strip: kept beside it, on the stage.
    const RECT edge = wuyou::StageDropRect(SIZE{800, 600}, false, 0, POINT{320, 100}, area);
    EXPECT_EQ(edge.left, 300);
    EXPECT_EQ(edge.top, 0);
}

// A maximized window comes back as an ordinary one, so the window on the stage stays in view.
TEST(StageDropRect, MaximizedComesBackSmaller)
{
    const RECT area{300, 0, 2300, 1400};
    const RECT r = wuyou::StageDropRect(SIZE{2000, 1400}, true, 16.f / 9.f, POINT{1300, 700}, area);
    const LONG w = r.right - r.left, h = r.bottom - r.top;
    EXPECT_LE(w, 2000 * 72 / 100);
    EXPECT_LE(h, 1400 * 82 / 100);
    EXPECT_NEAR(float(w) / float(h), 16.f / 9.f, 0.01f);
    EXPECT_GE(r.left, area.left);
    EXPECT_LE(r.right, area.right);
    // One with an ordinary size to come back to keeps it (of its picture's shape).
    const RECT normal = wuyou::StageDropRect(SIZE{900, 700}, true, 0, POINT{1300, 700}, area);
    EXPECT_EQ(normal.right - normal.left, 900);
    EXPECT_EQ(normal.bottom - normal.top, 700);
}

TEST(StageSets, AWindowTakenOutByItsIconGoesWhereItIsLetGo)
{
    std::vector<StageKeys> cards{{L"a|1", L"b|2", L"c|3"}, {L"d|4"}, {L"e|5", L"f|6"}};
    EXPECT_TRUE(StageMoveKeys(cards, {L"b|2"}, {L"d|4"}));
    EXPECT_EQ(cards, (std::vector<StageKeys>{{L"a|1", L"c|3"}, {L"d|4", L"b|2"}, {L"e|5", L"f|6"}}));
    EXPECT_TRUE(StageMoveKeys(cards, {L"c|3"}, {})) << "onto the strip: a card of its own, beside the one it was on";
    EXPECT_EQ(cards, (std::vector<StageKeys>{{L"a|1"}, {L"c|3"}, {L"d|4", L"b|2"}, {L"e|5", L"f|6"}}));
    EXPECT_TRUE(StageMoveKeys(cards, {L"a|1"}, {L"f|6"})) << "the last one: its card goes with it";
    EXPECT_EQ(cards, (std::vector<StageKeys>{{L"c|3"}, {L"d|4", L"b|2"}, {L"e|5", L"f|6", L"a|1"}}));
    const std::vector<StageKeys> before = cards;
    EXPECT_FALSE(StageMoveKeys(cards, {L"b|2"}, {L"d|4"})) << "back onto its own card";
    EXPECT_FALSE(StageMoveKeys(cards, {L"c|3"}, {})) << "alone already";
    EXPECT_FALSE(StageMoveKeys(cards, {L"b|2"}, {L"gone|9"}));
    EXPECT_FALSE(StageMoveKeys(cards, {L"gone|9"}, {L"d|4"}));
    std::vector<StageKeys> odd{{L"a|1", L"b|2"}, {L"c|3"}, {L"d|4"}};
    EXPECT_TRUE(StageMoveKeys(odd, {L"b|2", L"gone|9", L"c|3", L"b|2"}, {L"d|4"}));
    EXPECT_EQ(odd, (std::vector<StageKeys>{{L"a|1"}, {L"d|4", L"b|2", L"c|3"}})) << "each once, and none that is closed";
    EXPECT_EQ(cards, before);
}

TEST(StageSets, ACardStaysItselfAsAWindowMovesOver)
{
    const std::vector<StageKeys> old{{L"a|1", L"x|9"}, {L"b|2"}, {L"c|3", L"d|4"}};
    EXPECT_EQ(StageSameCard(old, {L"b|2", L"x|9"}), 1) << "not the card x came from";
    EXPECT_EQ(StageSameCard(old, {L"c|3", L"d|4", L"x|9"}), 2);
    EXPECT_EQ(StageSameCard(old, {L"a|1"}), 0);
    EXPECT_EQ(StageSameCard(old, {L"n|7"}), -1);
    EXPECT_EQ(StageSameCard({{}, {L"b|2"}}, {L"a|1"}), -1) << "taken";
}

TEST(StageRestoresTest, GivenAPlaceItNoLongerComesBackMaximized)
{
    const HWND window =
        CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPEDWINDOW | WS_MINIMIZE, 0, 0, 300, 200, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    ASSERT_NE(window, nullptr);
    WINDOWPLACEMENT wp{sizeof(wp)};
    EXPECT_FALSE(wuyou::restores::Maximized(window, wp));
    wp.flags = WPF_RESTORETOMAXIMIZED;
    EXPECT_TRUE(wuyou::restores::Maximized(window, wp));
    wuyou::restores::AsOrdinary(window, true);
    wuyou::restores::Forget(); // minimized still: kept
    EXPECT_FALSE(wuyou::restores::Maximized(window, wp));
    wuyou::restores::AsOrdinary(window, false);
    EXPECT_TRUE(wuyou::restores::Maximized(window, wp));
    wuyou::restores::AsOrdinary(window, true);
    DestroyWindow(window);
    wuyou::restores::Forget();
    EXPECT_FALSE(wuyou::restores::Ordinary(window));
}
