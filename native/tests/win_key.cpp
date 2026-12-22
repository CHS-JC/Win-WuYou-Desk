#include "shell/win_key.h"

#include "shell/process_integrity.h"

#include <gtest/gtest.h>

using namespace wuyou;

namespace {

bool Passed(WinKeyAction action) { return !action.swallow && !action.notify && !action.maskRelease; }

TEST(WinKeyTest, SoloWinAndCombinations)
{
    WinKeyState s;
    auto key = [&](DWORD vk, bool down, bool winDown, bool passThrough = false, bool modified = false, bool injected = false, bool alone = true,
                   bool numbers = true) { return StepWinKey(s, vk, down, winDown, passThrough, modified, injected, alone, numbers); };

    EXPECT_TRUE(Passed(key(VK_LWIN, true, false))) << "physical Win down passes";
    EXPECT_EQ(s.key, DWORD(VK_LWIN)) << "physical Win down passes";
    EXPECT_TRUE(Passed(key(VK_LWIN, true, true))) << "physical Win repeat passes";
    auto a = key(VK_LWIN, false, true);
    EXPECT_TRUE(a.notify) << "solo Win opens WuYou after a masked release";
    EXPECT_TRUE(a.maskRelease) << "solo Win opens WuYou after a masked release";
    EXPECT_EQ(s.key, 0u) << "solo Win opens WuYou after a masked release";

    for (const DWORD vk : {DWORD('V'), DWORD('E'), DWORD('L')}) {
        s = {};
        EXPECT_TRUE(Passed(key(VK_RWIN, true, false))) << "right Win down passes";
        EXPECT_TRUE(Passed(key(vk, true, true))) << "physical combination reaches downstream hooks";
        EXPECT_TRUE(Passed(key(vk, false, true))) << "physical combination reaches downstream hooks";
        EXPECT_TRUE(Passed(key(VK_RWIN, false, true))) << "combination release passes without opening WuYou";
    }

    s = {};
    key(VK_LWIN, true, false);
    EXPECT_TRUE(Passed(key(0xE8, true, true, false, false, true))) << "a clipboard hook can consume V and leave its mask key";
    EXPECT_TRUE(Passed(key(VK_LWIN, false, true))) << "clipboard hook mask cancels the solo Win action";

    s = {};
    key(VK_LWIN, true, false);
    key('L', true, true);
    key(VK_LWIN, true, false);
    a = key(VK_LWIN, false, true);
    EXPECT_TRUE(a.notify) << "lost Win+L release does not suppress the next solo tap";
    EXPECT_TRUE(a.maskRelease) << "lost Win+L release does not suppress the next solo tap";

    s = {};
    key(VK_LWIN, true, false);
    key(VK_RWIN, true, true);
    EXPECT_TRUE(Passed(key(VK_LWIN, false, true))) << "overlapping Windows keys remain native";
    EXPECT_TRUE(Passed(key(VK_RWIN, false, false))) << "overlapping Windows keys remain native";
}

TEST(WinKeyTest, WinEOpensTheFileManagerInUse)
{
    WinKeyState s;
    StepWinKey(s, VK_LWIN, true, false, false, false, false, true, false, true, true);
    const auto e = StepWinKey(s, 'E', true, true, false, false, false, true, false, true, true);
    EXPECT_TRUE(e.swallow && e.notify && e.notifyParam == kWinFilesParam);
    EXPECT_TRUE(StepWinKey(s, 'E', false, true, false, false, false, true, false, true, true).swallow);
    const auto up = StepWinKey(s, VK_LWIN, false, true, false, false, false, true, false, true, true);
    EXPECT_TRUE(up.maskRelease && !up.notify) << "the Windows key's release opens no start menu";
    s = {};
    StepWinKey(s, VK_LWIN, true, false, false, false, false, true, false, true, true);
    EXPECT_TRUE(Passed(StepWinKey(s, 'E', true, true, false, true, false, true, false, true, true))) << "Win+Shift+E stays the system's";
}

TEST(WinKeyTest, DigitHotkeysAndPassThroughModes)
{
    WinKeyState s;
    auto key = [&](DWORD vk, bool down, bool winDown, bool passThrough = false, bool modified = false, bool injected = false, bool alone = true,
                   bool numbers = true) { return StepWinKey(s, vk, down, winDown, passThrough, modified, injected, alone, numbers); };

    key(VK_LWIN, true, false);
    auto a = key('1', true, true);
    EXPECT_TRUE(a.swallow) << "Win+1 invokes the pinned app once";
    EXPECT_TRUE(a.notify) << "Win+1 invokes the pinned app once";
    EXPECT_EQ(a.notifyParam, 1) << "Win+1 invokes the pinned app once";
    a = key('1', true, true);
    EXPECT_TRUE(a.swallow) << "digit repeats stay suppressed";
    EXPECT_FALSE(a.notify) << "digit repeats stay suppressed";
    a = key(VK_LWIN, false, true);
    EXPECT_TRUE(a.maskRelease) << "Win+digit masks the system menu without opening WuYou Start";
    EXPECT_FALSE(a.notify) << "Win+digit masks the system menu without opening WuYou Start";
    EXPECT_TRUE(key('1', false, false).swallow) << "digit release stays suppressed when Win is released first";

    s = {};
    key(VK_LWIN, true, false);
    EXPECT_TRUE(Passed(key('0', true, true, false, true))) << "modified Win+digit passes";
    EXPECT_TRUE(Passed(key(VK_LWIN, false, true))) << "modified chord release passes";

    s = {};
    key(VK_LWIN, true, false, true);
    EXPECT_TRUE(Passed(key('1', true, true))) << "higher integrity window receives the native chord";
    EXPECT_TRUE(Passed(key(VK_LWIN, false, true))) << "higher integrity window receives the native chord";

    s = {};
    key(VK_LWIN, true, false, false, false, false, false);
    EXPECT_TRUE(Passed(key(VK_LWIN, false, true, false, false, false, false))) << "digit-only mode forwards solo Win";

    s = {};
    EXPECT_TRUE(Passed(key(VK_LWIN, true, false, true))) << "passThrough Win down passes";
    a = key(VK_LWIN, false, true, true);
    EXPECT_FALSE(a.notify) << "passThrough solo Win tap passes through without opening WuYou Start";
    EXPECT_FALSE(a.maskRelease) << "passThrough solo Win tap passes through without opening WuYou Start";
    EXPECT_FALSE(a.swallow) << "passThrough solo Win tap passes through without opening WuYou Start";
}

TEST(WinKeyTest, IntegrityAndStartMenuProcessNames)
{
    EXPECT_FALSE(IsHigherIntegrityRid(SECURITY_MANDATORY_HIGH_RID, SECURITY_MANDATORY_HIGH_RID))
        << "same high integrity is not higher (UAC off / elevated WuYou)";
    EXPECT_TRUE(IsHigherIntegrityRid(SECURITY_MANDATORY_MEDIUM_RID, SECURITY_MANDATORY_HIGH_RID)) << "high integrity is higher than medium";
    EXPECT_TRUE(IsHigherIntegrityRid(SECURITY_MANDATORY_HIGH_RID, SECURITY_MANDATORY_SYSTEM_RID)) << "system integrity is higher than high";
    EXPECT_FALSE(IsHigherIntegrityRid(SECURITY_MANDATORY_HIGH_RID, SECURITY_MANDATORY_MEDIUM_RID)) << "medium integrity is not higher than high";

    for (const wchar_t* name : {L"StartMenuExperienceHost.exe", L"startmenuexperiencehost.exe", L"SearchHost.exe", L"SearchApp.exe", L"SearchUI.exe"})
        EXPECT_TRUE(IsSystemStartMenuProcessName(name)) << "recognizes system Start menu host process name";
    for (const wchar_t* name : {L"ShellExperienceHost.exe", L"explorer.exe", L"WuYou.exe", L""})
        EXPECT_FALSE(IsSystemStartMenuProcessName(name)) << "does not misclassify non-Start-menu process name";
}

} // namespace

TEST(WinKeyTest, WinSpaceWhileExplorerIsClosed)
{
    WinKeyState s;
    auto key = [&](DWORD vk, bool down, bool winDown, bool back = false, bool modified = false, bool layouts = true, bool injected = false) {
        return StepWinKey(s, vk, down, winDown, false, modified, injected, true, false, false, false, layouts, back);
    };
    key(VK_LWIN, true, false);
    auto a = key(VK_SPACE, true, true);
    EXPECT_TRUE(a.swallow && a.notify);
    EXPECT_EQ(a.notifyParam, kWinLayoutParam);
    a = key(VK_SPACE, true, true);
    EXPECT_TRUE(a.swallow && !a.notify) << "held down: one switch only";
    EXPECT_TRUE(key(VK_SPACE, false, true).swallow);
    EXPECT_TRUE(key(VK_SPACE, true, true).notify) << "Space again, Win still held: the next one";
    key(VK_SPACE, false, true);
    a = key(VK_LWIN, false, true);
    EXPECT_TRUE(!a.notify && a.maskRelease) << "no Start menu after it";

    key(VK_LWIN, true, false);
    EXPECT_TRUE(Passed(key(VK_LSHIFT, true, true)));
    a = key(VK_SPACE, true, true, true);
    EXPECT_TRUE(a.swallow) << "Shift after Win has made it an ordinary combination already";
    EXPECT_EQ(a.notifyParam, kWinLayoutBackParam);

    s = {};
    key(VK_LWIN, true, false);
    EXPECT_TRUE(Passed(key(VK_SPACE, true, true, false, false, false))) << "Explorer is there: its own";
    s = {};
    key(VK_LWIN, true, false);
    EXPECT_TRUE(Passed(key(VK_SPACE, true, true, false, true))) << "Ctrl+Win+Space stays Windows'";
    s = {};
    EXPECT_TRUE(Passed(key(VK_SPACE, true, false))) << "a space is a space";
    EXPECT_TRUE(Passed(key(VK_SPACE, false, false)));
}

TEST(WinKeyTest, WinTabOpensTheOverview)
{
    WinKeyState s;
    auto key = [&](DWORD vk, bool down, bool winDown, bool modified = false, bool injected = false, bool tab = true) {
        return StepWinKey(s, vk, down, winDown, false, modified, injected, true, true, tab);
    };

    key(VK_LWIN, true, false);
    auto a = key(VK_TAB, true, true);
    EXPECT_TRUE(a.swallow) << "Tab never reaches Windows' Task View";
    EXPECT_TRUE(a.notify);
    EXPECT_EQ(a.notifyParam, kWinTabParam);
    EXPECT_TRUE(key(VK_TAB, true, true).swallow) << "its auto-repeat is kept too, and opens nothing";
    EXPECT_FALSE(key(VK_TAB, true, true).notify);
    EXPECT_TRUE(key(VK_TAB, false, true).swallow) << "so is its release";
    a = key(VK_TAB, true, true);
    EXPECT_TRUE(a.notify) << "Tab again, Win still held: the overview closes";
    key(VK_TAB, false, true);
    a = key(VK_LWIN, false, true);
    EXPECT_FALSE(a.notify) << "no Start menu after Win+Tab";
    EXPECT_TRUE(a.maskRelease) << "the release is masked";

    s = {};
    key(VK_LWIN, true, false);
    EXPECT_TRUE(Passed(key(VK_TAB, true, true, false, false, false))) << "winTabOverview off: Windows' own";

    s = {};
    key(VK_LWIN, true, false);
    EXPECT_TRUE(Passed(key(VK_TAB, true, true, true))) << "Ctrl+Win+Tab stays Windows'";

    s = {};
    key(VK_LWIN, true, false);
    EXPECT_TRUE(Passed(key(VK_TAB, true, true, false, true))) << "an injected Tab passes (WuYou's own Task View request)";
}
