// Ctrl+Shift+Esc for WuYou's task manager, and what WuYou does about Explorer.
#include "shell/explorer_rest.h"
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

    constexpr ULONGLONG kOld = kExplorerSettledMs;
    EXPECT_TRUE(ShouldCloseExplorer(ExplorerMode::Off, ExplorerState::In, false, false, kOld));
    EXPECT_FALSE(ShouldCloseExplorer(ExplorerMode::Off, ExplorerState::In, false, false, kOld - 1)) << "it still starts the startup apps";
    EXPECT_FALSE(ShouldCloseExplorer(ExplorerMode::Off, ExplorerState::In, false, false, 0)) << "no shell yet";
    EXPECT_FALSE(ShouldCloseExplorer(ExplorerMode::Off, ExplorerState::In, true, false, kOld)) << "one that came back stays";
    EXPECT_FALSE(ShouldCloseExplorer(ExplorerMode::Off, ExplorerState::In, false, true, kOld)) << "an elevated WuYou starts apps through it";
    EXPECT_FALSE(ShouldCloseExplorer(ExplorerMode::Off, ExplorerState::Closing, false, false, kOld));
    EXPECT_FALSE(ShouldCloseExplorer(ExplorerMode::Off, ExplorerState::Out, false, false, kOld));
    EXPECT_FALSE(ShouldCloseExplorer(ExplorerMode::Light, ExplorerState::In, false, false, kOld));
    EXPECT_FALSE(ShouldCloseExplorer(ExplorerMode::Normal, ExplorerState::In, false, false, kOld));
}

} // namespace
