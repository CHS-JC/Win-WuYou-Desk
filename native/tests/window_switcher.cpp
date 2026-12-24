#include "shell/switch_key.h"
#include "ui/popup_theme.h"
#include "ui/switcher_layout.h"

#include <gtest/gtest.h>

using namespace wuyou;

namespace {

struct Keys {
    SwitchKeyState s;
    bool system = false;
    SwitchKeyAction Press(DWORD vk, bool injected = false) { return StepSwitchKey(s, vk, true, injected, true, system); }
    SwitchKeyAction Release(DWORD vk) { return StepSwitchKey(s, vk, false, false, true, system); }
};

bool Passed(const SwitchKeyAction& a) { return !a.swallow && !a.mask && a.command == SwitchCommand::None; }

} // namespace

TEST(SwitchKeyTest, AltTabBeginsStepsAndCommits)
{
    Keys k;
    EXPECT_TRUE(Passed(k.Press(VK_LMENU))) << "Alt goes to the app";
    const auto begin = k.Press(VK_TAB);
    EXPECT_TRUE(begin.swallow && begin.mask && begin.command == SwitchCommand::Begin) << "Tab with Alt: WuYou's, masked once";
    EXPECT_TRUE(k.Release(VK_TAB).swallow) << "its release is kept too";
    const auto next = k.Press(VK_TAB);
    EXPECT_TRUE(next.swallow && !next.mask && next.command == SwitchCommand::Next) << "Tab again steps on, no second mask";
    EXPECT_TRUE(k.Release(VK_TAB).swallow);
    const auto commit = k.Release(VK_LMENU);
    EXPECT_FALSE(commit.swallow) << "the Alt release reaches the app (after the mask it opens no menu)";
    EXPECT_EQ(commit.command, SwitchCommand::Commit) << "releasing Alt switches";
    EXPECT_FALSE(k.s.active);
    EXPECT_TRUE(Passed(k.Press(VK_TAB))) << "Tab alone is the app's again";
}

TEST(SwitchKeyTest, ShiftTabGoesBack)
{
    Keys k;
    k.Press(VK_LMENU);
    EXPECT_TRUE(Passed(k.Press(VK_LSHIFT))) << "Shift before Tab reaches the app as it was";
    EXPECT_EQ(k.Press(VK_TAB).command, SwitchCommand::BeginBack);
    k.Release(VK_TAB);
    EXPECT_TRUE(Passed(k.Release(VK_LSHIFT))) << "the release of a key the app saw pressed goes on";
    EXPECT_EQ(k.Press(VK_TAB).command, SwitchCommand::Next);
    k.Release(VK_TAB);
    const auto shift = k.Press(VK_RSHIFT);
    EXPECT_TRUE(shift.swallow) << "Shift pressed while switching is kept from the app (Alt+Shift: its input language)";
    EXPECT_EQ(k.Press(VK_TAB).command, SwitchCommand::Previous);
    EXPECT_TRUE(k.Release(VK_RSHIFT).swallow) << "and so is its release";
}

TEST(SwitchKeyTest, KeysWhileSwitchingNeverReachTheApp)
{
    Keys k;
    k.Press(VK_LMENU);
    k.Press(VK_TAB);
    const auto f = k.Press('F');
    EXPECT_TRUE(f.swallow && f.command == SwitchCommand::None) << "Alt+F would open the app's File menu";
    EXPECT_EQ(k.Press(VK_LEFT).command, SwitchCommand::Left);
    EXPECT_EQ(k.Press(VK_DOWN).command, SwitchCommand::Down);
    EXPECT_EQ(k.Press(VK_DELETE).command, SwitchCommand::Close);
    EXPECT_TRUE(k.Release(VK_LMENU).command == SwitchCommand::Commit);
    EXPECT_TRUE(k.Release('F').swallow) << "a key kept from the app keeps its release after Alt is up";
    EXPECT_TRUE(Passed(k.Release('G'))) << "a release never pressed through WuYou passes";
}

TEST(SwitchKeyTest, ModifiersPassAndAMissedReleaseIsForgotten)
{
    Keys k;
    k.Press(VK_LMENU);
    k.Press(VK_TAB);
    EXPECT_TRUE(Passed(k.Press(VK_LWIN))) << "the Windows key's own hook may keep its release: never held here";
    EXPECT_TRUE(Passed(k.Press(VK_LCONTROL)));
    EXPECT_TRUE(k.Press('Q').swallow);
    k.Release(VK_LMENU);
    // Q's release went to another hook that kept it: the next press of Q is the app's, and so is its release.
    EXPECT_TRUE(Passed(k.Press('Q')));
    EXPECT_TRUE(Passed(k.Release('Q'))) << "no key left held down in Windows";
}

TEST(SwitchKeyTest, EscapeCancelsAndTabBeginsAgain)
{
    Keys k;
    k.Press(VK_LMENU);
    k.Press(VK_TAB);
    k.Release(VK_TAB);
    const auto esc = k.Press(VK_ESCAPE);
    EXPECT_TRUE(esc.swallow && esc.command == SwitchCommand::Cancel);
    EXPECT_TRUE(k.Release(VK_ESCAPE).swallow);
    const auto again = k.Press(VK_TAB);
    EXPECT_TRUE(again.mask && again.command == SwitchCommand::Begin) << "Alt still held: Tab begins anew";
    k.Release(VK_TAB);
    EXPECT_EQ(k.Release(VK_LMENU).command, SwitchCommand::Commit);
}

TEST(SwitchKeyTest, WindowsKeepsItsOwnWhenAsked)
{
    Keys k;
    k.system = true;
    k.Press(VK_LMENU);
    EXPECT_TRUE(Passed(k.Press(VK_TAB))) << "an elevated or full-screen app, Ctrl or Win held: Windows' Alt+Tab";
    EXPECT_TRUE(Passed(k.Release(VK_TAB)));
    EXPECT_TRUE(Passed(k.Release(VK_LMENU)));
    k.system = false;
    k.Press(VK_LMENU);
    EXPECT_TRUE(Passed(k.Press(VK_TAB, true))) << "another program's Tab is not the user's Alt+Tab";
}

TEST(SwitchKeyTest, AReleaseMissedEndsSwitching)
{
    Keys k;
    k.Press(VK_LMENU);
    k.Press(VK_TAB);
    k.Release(VK_TAB);
    // Windows dropped the hook for a moment: Alt went up unseen.
    const auto tab = StepSwitchKey(k.s, VK_TAB, true, false, false, false);
    EXPECT_TRUE(Passed(tab)) << "Tab without Alt is the app's, whatever the hook last saw";
    EXPECT_FALSE(k.s.active);
}

TEST(SwitcherLayout, RowsWrapAndCentre)
{
    D2D1_SIZE_F size{};
    const std::vector<D2D1_SIZE_F> cards{{100, 50}, {100, 60}, {100, 50}};
    auto r = FlowCards(cards, 210, 10, size);
    ASSERT_EQ(r.size(), 3u);
    EXPECT_FLOAT_EQ(size.width, 210);
    EXPECT_FLOAT_EQ(size.height, 60 + 10 + 50) << "two rows";
    EXPECT_FLOAT_EQ(r[0].left, 0);
    EXPECT_FLOAT_EQ(r[1].left, 110);
    EXPECT_FLOAT_EQ(r[0].top, 5) << "a shorter card is centred in its row";
    EXPECT_FLOAT_EQ(r[2].left, 55) << "the last row is centred";
    EXPECT_FLOAT_EQ(r[2].top, 70);
    r = FlowCards({{300, 40}}, 100, 10, size);
    EXPECT_FLOAT_EQ(size.width, 300) << "a card wider than the room still gets a row of its own";
}

TEST(SwitcherLayout, UpAndDownFindTheNearestAcross)
{
    D2D1_SIZE_F size{};
    const auto r = FlowCards({{100, 50}, {100, 50}, {100, 50}, {100, 50}, {100, 50}}, 320, 10, size);
    EXPECT_EQ(CardAcross(r, 2, 1), 4u) << "under the last card of three: the nearer of the two below";
    EXPECT_EQ(CardAcross(r, 0, 1), 3u);
    EXPECT_EQ(CardAcross(r, 3, -1), 0u);
    EXPECT_EQ(CardAcross(r, 4, -1), 1u);
    EXPECT_EQ(CardAcross(r, 0, -1), 0u) << "the top row stays";
    EXPECT_EQ(CardAcross(r, 3, 1), 3u) << "the bottom row stays";
}

TEST(CornerTest, OneForAllAndConcentricInside)
{
    SetCorner(30);
    EXPECT_FLOAT_EQ(Corner(), 30);
    EXPECT_FLOAT_EQ(Corner(28), 14); // a tooltip ends in half circles
    EXPECT_FLOAT_EQ(InnerCorner(8), 22);
    EXPECT_FLOAT_EQ(InnerCorner(6, 32), 16);
    SetCorner(kWindowCorner); // as Windows rounds every window
    EXPECT_FLOAT_EQ(Corner(), 8);
    EXPECT_FLOAT_EQ(Corner(56), 8);
    EXPECT_FLOAT_EQ(InnerCorner(6), 4); // still round to the eye
    SetCorner(30);
}
