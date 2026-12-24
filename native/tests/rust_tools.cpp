// Ctrl+Shift+Esc for WuYou's task manager, and what WuYou does about Explorer.
#include "shell/explorer_rest.h"
#include "shell/folder_takeover.h"
#include "shell/tasks_program.h"

#include <gtest/gtest.h>

using namespace wuyou;

namespace {

TEST(TaskKeyTest, TakesTheChordWholeAndNothingElse)
{
    TaskKeyState s;
    TaskKeyAction a = StepTaskKey(s, VK_ESCAPE, true, false, true);
    EXPECT_TRUE(a.swallow && a.open) << "Ctrl+Shift+Esc opens it";
    a = StepTaskKey(s, VK_ESCAPE, true, false, true);
    EXPECT_TRUE(a.swallow && !a.open) << "a held key opens it once";
    a = StepTaskKey(s, VK_ESCAPE, true, false, false);
    EXPECT_TRUE(a.swallow && !a.open) << "Ctrl let go first: the repeats of a kept press are no app's";
    a = StepTaskKey(s, VK_ESCAPE, false, false, false);
    EXPECT_TRUE(a.swallow) << "nor is its release";

    for (const bool down : {true, false}) {
        a = StepTaskKey(s, VK_ESCAPE, down, false, false);
        EXPECT_TRUE(!a.swallow && !a.open) << "Esc alone is the app's";
        a = StepTaskKey(s, VK_ESCAPE, down, true, true);
        EXPECT_TRUE(!a.swallow && !a.open) << "a program's own keys pass";
        a = StepTaskKey(s, VK_TAB, down, false, true);
        EXPECT_TRUE(!a.swallow && !a.open) << "other keys pass";
    }
}

TEST(ExplorerRestTest, AsksOnlyWhenChosenAndOnce)
{
    EXPECT_EQ(ExplorerModeOf(L"off"), ExplorerMode::Off);
    EXPECT_EQ(ExplorerModeOf(L"normal"), ExplorerMode::Normal);
    EXPECT_EQ(ExplorerModeOf(L"light"), ExplorerMode::Light);
    EXPECT_EQ(ExplorerModeOf(L"anything"), ExplorerMode::Light) << "never closed by a mistake in the file";

    const ExplorerNow good{kExplorerSettledMs, kExplorerQuietMs, false, true, false};
    const auto may = [&](ExplorerNow now, bool tried = false) { return MayCloseExplorer(ExplorerMode::Off, ExplorerState::In, tried, now); };
    const auto with = [&](auto change) {
        ExplorerNow now = good;
        change(now);
        return now;
    };
    EXPECT_TRUE(may(good));
    EXPECT_FALSE(may(good, true)) << "one that came back stays";
    EXPECT_FALSE(may(with([](ExplorerNow& n) { n.shellAgeMs = 0; }))) << "no shell yet";
    EXPECT_FALSE(may(with([](ExplorerNow& n) { --n.shellAgeMs; }))) << "too soon after the sign-in";
    EXPECT_FALSE(may(with([](ExplorerNow& n) { --n.quietMs; }))) << "it still starts the apps of the sign-in";
    EXPECT_FALSE(may(with([](ExplorerNow& n) { n.elevated = true; }))) << "an elevated WuYou starts apps through it";
    EXPECT_FALSE(may(with([](ExplorerNow& n) { n.barUp = false; }))) << "there would be no bar at all";
    EXPECT_FALSE(may(with([](ExplorerNow& n) { n.inUse = true; }))) << "a folder or a copy would close with it";
    for (const ExplorerState state : {ExplorerState::Preparing, ExplorerState::Leaving, ExplorerState::Out, ExplorerState::Returning})
        EXPECT_FALSE(MayCloseExplorer(ExplorerMode::Off, state, false, good));
    EXPECT_EQ(WhyNotYet(good), ExplorerWait::Nothing);
    EXPECT_EQ(WhyNotYet(with([](ExplorerNow& n) { n.inUse = true, n.quietMs = 0; })), ExplorerWait::InUse)
        << "what the user can do something about comes first";
    EXPECT_EQ(WhyNotYet(with([](ExplorerNow& n) { n.elevated = n.inUse = true; })), ExplorerWait::Elevated);
    EXPECT_EQ(WhyNotYet(with([](ExplorerNow& n) { n.quietMs = 0; })), ExplorerWait::SignIn);
    const auto lent = [&](auto change) { return with([&](ExplorerNow& n) { n.lent = true, n.shellAgeMs = kLentSettledMs, n.quietMs = 0, change(n); }); };
    EXPECT_TRUE(may(lent([](ExplorerNow&) {}))) << "back for Settings only: it starts nothing, and goes with them";
    EXPECT_FALSE(may(lent([](ExplorerNow& n) { --n.shellAgeMs; }))) << "not while it is still coming up";
    EXPECT_FALSE(may(lent([](ExplorerNow& n) { n.inUse = true; }))) << "Settings are still open";
    EXPECT_FALSE(may(lent([](ExplorerNow& n) { n.barUp = false; })));
    EXPECT_FALSE(MayCloseExplorer(ExplorerMode::Light, ExplorerState::In, false, good));
    EXPECT_FALSE(MayCloseExplorer(ExplorerMode::Normal, ExplorerState::In, false, good));
}

TEST(ExplorerRestTest, ComesBackForAGame)
{
    EXPECT_EQ(ExplorerForGame(ExplorerState::Out), GameStep::BringBack);
    EXPECT_EQ(ExplorerForGame(ExplorerState::Preparing), GameStep::StayIn) << "not closed any more";
    EXPECT_EQ(ExplorerForGame(ExplorerState::Leaving), GameStep::Nothing) << "it cannot be stopped; back once it is gone";
    EXPECT_EQ(ExplorerForGame(ExplorerState::Returning), GameStep::Nothing);
    EXPECT_EQ(ExplorerForGame(ExplorerState::In), GameStep::Nothing);
}

TEST(FolderTakeover, WaitsForExplorerThenForAMark)
{
    using enum FolderVerdict;
    EXPECT_EQ(JudgeFolderWindow({.ageMs = 100}), Wait);
    EXPECT_EQ(JudgeFolderWindow({.ageMs = kFolderPatienceMs}), Leave) << "Explorer never said where it is";
    EXPECT_EQ(JudgeFolderWindow({.known = true, .ageMs = 100}), Leave) << "This PC, a phone, a ZIP file";
    EXPECT_EQ(JudgeFolderWindow({.known = true, .folder = true, .ageMs = 300, .knownMs = 60}), Wait) << "the mark comes after the folder";
    EXPECT_EQ(JudgeFolderWindow({.known = true, .folder = true, .selected = true, .ageMs = 300, .knownMs = 60}), Take);
    EXPECT_EQ(JudgeFolderWindow({.known = true, .folder = true, .ageMs = 900, .knownMs = kFolderMarkMs}), Take) << "the folder alone";
}

} // namespace
