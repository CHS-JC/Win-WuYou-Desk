#include "shell/restores_as.h"
#include "ui/stage_merge.h"
#include "ui/stage_sets.h"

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

TEST(StageSetsTest, CardsByApp)
{
    EXPECT_EQ(StageCardsByApp({L"a|1", L"b|2", L"a|3", L"", L"a|1"}), (Cards{{L"a|1", L"a|3"}, {L"b|2"}}))
        << "an app's windows share a card, in the order given; the cards in the order of the apps' first windows";
    EXPECT_TRUE(StageCardsByApp({}).empty());
}

TEST(StageSetsTest, SameAppsJoin)
{
    Cards cards{{L"a|1", L"b|2"}, {L"c|3"}, {L"b|4"}, {L"c|5", L"d|6"}, {L"e|7"}};
    StageJoinSameApps(cards);
    EXPECT_EQ(cards, (Cards{{L"a|1", L"b|2", L"b|4"}, {L"c|3", L"c|5", L"d|6"}, {L"e|7"}})) << "a card sharing an app with a more recent one joins it there";

    Cards chain{{L"x|1"}, {L"y|2"}, {L"y|3", L"x|4"}};
    StageJoinSameApps(chain);
    EXPECT_EQ(chain, (Cards{{L"x|1", L"y|3", L"x|4", L"y|2"}})) << "joined through a card holding both apps";

    Cards apart{{L"a|1"}, {L"b|2"}};
    StageJoinSameApps(apart);
    EXPECT_EQ(apart, (Cards{{L"a|1"}, {L"b|2"}}));
}

TEST(StageSetsTest, OneAtATimePicksAndCycles)
{
    EXPECT_EQ(StageOnePerApp({L"a|2", L"a|3", L"b|5", L"b|6"}, {}), (StageKeys{L"a|2", L"b|5"})) << "each app's most recent window";
    EXPECT_EQ(StageOnePerApp({L"a|2", L"a|3", L"a|4"}, {L"a|1"}), (StageKeys{L"a|4"})) << "app on the stage: the window that waited longest";
    EXPECT_EQ(StageInPlaceOf({L"a|1", L"b|2", L"a|3"}, L"a|9"), (StageKeys{L"b|2", L"a|9"})) << "the app's windows give way, other apps stay";

    // Clicking the app's card again and again: its windows take the stage in turn, the one leaving the
    // stage going to the front of the card.
    StageKeys stage{L"a|1", L"b|7"};
    StageKeys card{L"a|2", L"a|3"};
    std::vector<std::wstring> seen;
    for (int i = 0; i < 6; ++i) {
        const StageKeys pick = StageOnePerApp(card, stage);
        ASSERT_EQ(pick.size(), 1u);
        StageKeys next;
        for (const std::wstring& k : stage)
            if (StageAppOf(k) == L"a")
                next.push_back(k);
        for (const std::wstring& k : card)
            if (k != pick.front())
                next.push_back(k);
        card = next;
        stage = StageInPlaceOf(stage, pick.front());
        ASSERT_EQ(stage.size(), 2u);
        EXPECT_EQ(stage.front(), L"b|7") << "the other app stays on the stage";
        seen.push_back(stage.back());
    }
    EXPECT_EQ(seen, (std::vector<std::wstring>{L"a|3", L"a|2", L"a|1", L"a|3", L"a|2", L"a|1"}));
}

TEST(StageSetsTest, ReplacedWindowsJoinTheirAppsCard)
{
    using Set = std::vector<std::wstring>;

    // Windows of one app parked from outside the stage wait on one card.
    Set stage;
    std::vector<Set> recent;
    auto added = StageApplyReplacedGroups(recent, stage, {L"a.exe|1"}, {}, {L"b.exe|2", L"c.exe|3", L"b.exe|4"});
    EXPECT_EQ(added, (std::vector<Set>{{L"b.exe|2", L"b.exe|4"}, {L"c.exe|3"}}));
    EXPECT_EQ(recent, (std::vector<Set>{{L"b.exe|2", L"b.exe|4"}, {L"c.exe|3"}}));

    // One at a time: the stage's window of an app leaves for its app's card, which moves up front.
    stage = {L"a.exe|1", L"d.exe|5"};
    recent = {{L"c.exe|3"}, {L"a.exe|6", L"a.exe|7"}};
    added = StageApplyReplacedGroups(recent, stage, {L"d.exe|5", L"a.exe|7"}, {L"a.exe|1"}, {});
    EXPECT_EQ(stage, (Set{L"d.exe|5", L"a.exe|7"}));
    EXPECT_EQ(recent, (std::vector<Set>{{L"a.exe|1", L"a.exe|6"}, {L"c.exe|3"}}));

    // A set going to the strip takes in the card of an app it holds.
    stage = {L"a.exe|1", L"b.exe|2"};
    recent = {{L"c.exe|3"}, {L"b.exe|8"}};
    added = StageApplyReplacedGroups(recent, stage, {L"c.exe|3"}, {L"a.exe|1", L"b.exe|2"}, {});
    EXPECT_EQ(recent, (std::vector<Set>{{L"a.exe|1", L"b.exe|2", L"b.exe|8"}}));
}

TEST(StageSetsTest, AllAtOnceKeepsTheSetsTheUserMade)
{
    using Set = std::vector<std::wstring>;

    // A window leaving the stage gets a card of its own; its app's other card stays as it is.
    Set stage = {L"a.exe|1", L"d.exe|5"};
    std::vector<Set> recent = {{L"c.exe|3"}, {L"a.exe|6", L"b.exe|2"}};
    auto added = StageApplyReplacedGroups(recent, stage, {L"d.exe|5"}, {L"a.exe|1"}, {}, false);
    EXPECT_EQ(added, (std::vector<Set>{{L"a.exe|1"}}));
    EXPECT_EQ(stage, (Set{L"d.exe|5"}));
    EXPECT_EQ(recent, (std::vector<Set>{{L"a.exe|1"}, {L"c.exe|3"}, {L"a.exe|6", L"b.exe|2"}}));

    // A set going to the strip does not take in the cards of its apps.
    stage = {L"a.exe|1", L"b.exe|2"};
    recent = {{L"c.exe|3"}, {L"b.exe|8"}};
    StageApplyReplacedGroups(recent, stage, {L"c.exe|3"}, {L"a.exe|1", L"b.exe|2"}, {}, false);
    EXPECT_EQ(stage, (Set{L"c.exe|3"}));
    EXPECT_EQ(recent, (std::vector<Set>{{L"a.exe|1", L"b.exe|2"}, {L"b.exe|8"}}));

    // Windows that were not together: a card for each, those of one app, too.
    stage = {};
    recent = {};
    added = StageApplyReplacedGroups(recent, stage, {L"a.exe|1"}, {}, {L"code.exe|2", L"c.exe|3", L"code.exe|4", L"code.exe|2"}, false);
    EXPECT_EQ(added, (std::vector<Set>{{L"code.exe|2"}, {L"c.exe|3"}, {L"code.exe|4"}}));
    EXPECT_EQ(recent, added);
}

TEST(StageSetsTest, AWindowOfItsOwn)
{
    const RECT work{0, 0, 3840, 2010};
    EXPECT_TRUE(StageOwnWindow(RECT{300, 200, 2500, 1700}, work));
    EXPECT_FALSE(StageOwnWindow(RECT{300, 200, 1500, 1500}, work)) << "a chat";
    EXPECT_FALSE(StageOwnWindow(RECT{}, work));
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
