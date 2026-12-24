// What WuYou does in Explorer's place while it is closed: the strips its bars keep of the screen, and the icons' cells.
#include "shell/desktop_icons.h"
#include "shell/own_app_bars.h"
#include "shell/shell_stand_in.h"
#include "shell/shell_taskbar.h"

#include <gtest/gtest.h>

#include <algorithm>

using namespace wuyou;

namespace {

HWND Window(int n) { return reinterpret_cast<HWND>(INT_PTR(n)); }

testing::AssertionResult Is(const RECT& r, LONG left, LONG top, LONG right, LONG bottom)
{
    if (r.left == left && r.top == top && r.right == right && r.bottom == bottom)
        return testing::AssertionSuccess();
    return testing::AssertionFailure() << r.left << "," << r.top << "," << r.right << "," << r.bottom;
}

constexpr RECT kMain{0, 0, 1920, 1080}, kSecond{1920, 0, 3200, 1024};

TEST(AppBarTableTest, KeepsEachBarsStripOfItsOwnDisplay)
{
    AppBarTable t;
    EXPECT_TRUE(t.Add(Window(1), 100));
    EXPECT_FALSE(t.Add(Window(1), 100)) << "there already, as Explorer answers";
    EXPECT_TRUE(Is(t.Free(kMain), 0, 0, 1920, 1080)) << "a bar without a strip takes nothing";
    EXPECT_TRUE(t.Set(Window(1), ABE_TOP, {0, 0, 1920, 30}));
    EXPECT_FALSE(t.Set(Window(1), ABE_TOP, {0, 0, 1920, 30})) << "no change, no word to the others";
    EXPECT_FALSE(t.Set(Window(9), ABE_TOP, {0, 0, 1920, 30})) << "never registered";
    t.Add(Window(2), 100);
    t.Set(Window(2), ABE_BOTTOM, {0, 1000, 1920, 1080});
    EXPECT_TRUE(Is(t.Free(kMain), 0, 30, 1920, 1000));
    EXPECT_TRUE(Is(t.Free(kSecond), 1920, 0, 3200, 1024));

    t.Add(Window(3), 100);
    const RECT side = t.Query(Window(3), ABE_LEFT, {0, 0, 200, 1080}, kMain);
    EXPECT_TRUE(Is(side, 0, 30, 200, 1000)) << "a bar at the side ends at the top's and the bottom's";
    t.Set(Window(3), ABE_LEFT, side);
    EXPECT_TRUE(Is(t.Free(kMain), 200, 30, 1920, 1000));

    EXPECT_TRUE(t.Remove(Window(2)));
    EXPECT_FALSE(t.Remove(Window(2)));
    EXPECT_TRUE(Is(t.Free(kMain), 200, 30, 1920, 1080));
}

TEST(AppBarTableTest, MaximizedWindowsFollowTheWorkArea)
{
    const RECT screen{0, 0, 1000, 800}, work{0, 0, 1000, 720};
    EXPECT_FALSE(MisfitsWorkArea(work, work, screen, true));
    EXPECT_FALSE(MisfitsWorkArea({-1, 0, 1001, 721}, work, screen, true)) << "a pixel is rounding";
    EXPECT_TRUE(MisfitsWorkArea(screen, work, screen, true)) << "the taskbar came back over it";
    EXPECT_FALSE(MisfitsWorkArea(screen, work, screen, false));
    EXPECT_TRUE(MisfitsWorkArea(work, screen, screen, false)) << "the taskbar went, a gap is left";
    EXPECT_FALSE(MisfitsWorkArea({1000, 0, 2000, 800}, work, screen, true)) << "on another display";
}

TEST(AppBarTableTest, PutsALaterBarInsideAnEarlierOne)
{
    AppBarTable t;
    t.Add(Window(1), 0), t.Set(Window(1), ABE_BOTTOM, {0, 1040, 1920, 1080});
    t.Add(Window(2), 0);
    const RECT inner = t.Query(Window(2), ABE_BOTTOM, {0, 1030, 1920, 1080}, kMain);
    EXPECT_TRUE(Is(inner, 0, 990, 1920, 1040));
    t.Set(Window(2), ABE_BOTTOM, inner);
    EXPECT_TRUE(Is(t.Query(Window(1), ABE_BOTTOM, {0, 1040, 1920, 1080}, kMain), 0, 1040, 1920, 1080)) << "the first one keeps its place";
    EXPECT_TRUE(Is(t.Free(kMain), 0, 0, 1920, 990));

    AppBarTable odd;
    odd.Add(Window(1), 0), odd.Set(Window(1), ABE_TOP, {0, 0, 1920, 1080});
    EXPECT_TRUE(Is(odd.Free(kMain), 0, 0, 1920, 1080)) << "never no room at all";
}

TEST(ShellStandInTest, CountsIconCellsFromTheFirstOne)
{
    const std::vector<POINT> icons{{21, 2}, {21, 202}, {173, 105}, {2300, 2}};
    IconGrid grid;
    ASSERT_TRUE(InferIconGrid(icons, SIZE{76, 100}, kMain, grid));
    const auto cell = [&](size_t i) {
        const POINT c = IconCell(grid, icons[i]);
        return std::pair<LONG, LONG>{c.x, c.y};
    };
    EXPECT_EQ(cell(0), (std::pair<LONG, LONG>{0, 0}));
    EXPECT_EQ(cell(1), (std::pair<LONG, LONG>{0, 2}));
    EXPECT_EQ(cell(2), (std::pair<LONG, LONG>{2, 1})) << "a few pixels beside its cell";
    EXPECT_EQ(cell(3), (std::pair<LONG, LONG>{30, 0})) << "on the display at the right";
}

TEST(ShellStandInTest, HandsAProgramTheUsersEnvironmentAndMore)
{
    wchar_t cmd[MAX_PATH] = {};
    ASSERT_NE(GetSystemDirectoryW(cmd, MAX_PATH), 0u);
    const std::wstring program = std::wstring(cmd) + L"\\cmd.exe";
    PROCESS_INFORMATION pi{};
    ASSERT_TRUE(
        StartWithUserEnvironment(program, L"cmd.exe /c if \"%WUYOU_TRIAL%\"==\"a b\" (exit 7) else (exit 1)", CREATE_NO_WINDOW, L"WUYOU_TRIAL=a b", pi));
    EXPECT_EQ(WaitForSingleObject(pi.hProcess, 20000), WAIT_OBJECT_0);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
    EXPECT_EQ(code, 7u);
}

TEST(ShellStandInTest, LeavesTheDisplaysAsTheyAreWhileExplorerKeepsThem)
{
    ASSERT_EQ(g_appBarHost.load(), nullptr) << "only while Explorer is closed";
    EXPECT_EQ(ShellDesktop(), GetShellWindow());
    RECT before{}, after{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &before, 0);
    RenewWorkAreas(), ReleaseAppBars(true);
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &after, 0);
    EXPECT_TRUE(EqualRect(&before, &after));
}

} // namespace
