// Explorer brought back as the shell, with a Windows that does what it did, or might, on a real PC.
#include "shell/shell_duties.h"
#include "shell/shell_handover.h"
#include "shell/windows_settings.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

using namespace wuyou;

namespace {

struct FakeExplorer {
    ULONGLONG readyAt;
    bool stubborn = false; // does not go when ended
};

constexpr ULONGLONG kNever = ~0ULL;

class FakeWorld final : public ShellWorld {
public:
    std::vector<FakeExplorer> running;
    bool standIns = true;
    ULONGLONG now = 0, stopAt = kNever;
    ULONGLONG readyAfter = 1000;         // what is started becomes the shell after this
    int neverReady = 0, failsToStart = 0; // this many of the next ones
    bool windowsRestarts = false, signsOut = false;
    int started = 0, ended = 0, mostAtOnce = 0;
    bool startedBesideStandIns = false;

    bool AnyExplorer() override { return !running.empty(); }
    bool EndExplorers(DWORD patience) override
    {
        ended += int(running.size());
        std::erase_if(running, [](const FakeExplorer& e) { return !e.stubborn; });
        if (!running.empty())
            return now += patience, false;
        if (windowsRestarts)
            Come();
        return true;
    }
    bool Ready() override { return running.size() == 1 && now >= running.front().readyAt; }
    void EndStandIns() override { standIns = false; }
    bool StartExplorer() override
    {
        if (failsToStart > 0)
            return --failsToStart, false;
        startedBesideStandIns |= standIns;
        ++started;
        Come();
        return true;
    }
    bool SigningOut() override { return signsOut; }
    bool Pause(DWORD ms) override { return (now += ms) < stopAt; }

private:
    void Come()
    {
        running.push_back({neverReady-- > 0 ? kNever : now + readyAfter});
        mostAtOnce = std::max(mostAtOnce, int(running.size()));
    }
};

TEST(ExplorerHandoverTest, ComesBackAfterWhatStandsInItsPlace)
{
    FakeWorld world;
    EXPECT_TRUE(GiveExplorerBack(world));
    EXPECT_EQ(world.started, 1);
    EXPECT_EQ(world.ended, 0);
    EXPECT_FALSE(world.startedBesideStandIns);
    EXPECT_GE(world.now, world.readyAfter + kExplorerSteadyMs - 250) << "ready for a moment is not enough";
}

TEST(ExplorerHandoverTest, NeverStartsOneBesideAnother)
{
    // What happened: the old process had no desktop any more and did not go; the next one was started beside it.
    FakeWorld world;
    world.running = {{kNever, true}};
    EXPECT_FALSE(GiveExplorerBack(world)) << "later, not beside it";
    EXPECT_EQ(world.started, 0);

    world.running.front().stubborn = false; // once it can be ended
    EXPECT_TRUE(GiveExplorerBack(world));
    EXPECT_EQ(world.started, 1);
    EXPECT_EQ(world.mostAtOnce, 1);
}

TEST(ExplorerHandoverTest, LeavesOneThatIsOrBecomesTheShell)
{
    FakeWorld ready;
    ready.running = {{0}};
    EXPECT_TRUE(GiveExplorerBack(ready));
    EXPECT_EQ(ready.started + ready.ended, 0);

    FakeWorld coming; // from Task Manager, a few seconds ago
    coming.running = {{5000}};
    EXPECT_TRUE(GiveExplorerBack(coming));
    EXPECT_EQ(coming.started + coming.ended, 0);
}

TEST(ExplorerHandoverTest, TakesTheOneThatWindowsStarts)
{
    FakeWorld world;
    world.running = {{kNever}};
    world.windowsRestarts = true;
    EXPECT_TRUE(GiveExplorerBack(world));
    EXPECT_EQ(world.started, 0) << "no second one beside Windows' own";
    EXPECT_EQ(world.mostAtOnce, 1);
}

TEST(ExplorerHandoverTest, TriesAgainWithOneThatHangs)
{
    FakeWorld world;
    world.neverReady = 1;
    EXPECT_TRUE(GiveExplorerBack(world));
    EXPECT_EQ(world.started, 2);
    EXPECT_EQ(world.ended, 1) << "the one that hung is gone first";
    EXPECT_EQ(world.mostAtOnce, 1);

    FakeWorld hopeless;
    hopeless.neverReady = 100;
    EXPECT_FALSE(GiveExplorerBack(hopeless));
    EXPECT_EQ(hopeless.started, kExplorerStarts);
    EXPECT_EQ(hopeless.mostAtOnce, 1);

    FakeWorld refused;
    refused.failsToStart = 1;
    EXPECT_TRUE(GiveExplorerBack(refused));
    EXPECT_EQ(refused.started, 1);
}

TEST(ExplorerHandoverTest, StopsWhenItsTimeIsUpAndAtTheSignOut)
{
    FakeWorld world;
    world.neverReady = 100;
    world.stopAt = 3000;
    EXPECT_FALSE(GiveExplorerBack(world));
    EXPECT_LT(world.now, 4000u);
    EXPECT_EQ(world.started, 1);

    FakeWorld out;
    out.signsOut = true;
    EXPECT_TRUE(GiveExplorerBack(out)) << "the next sign-in starts it";
    EXPECT_EQ(out.started, 0);
}

TEST(ExplorerHandoverTest, TellsTheShellFromFolderWindows)
{
    for (const wchar_t* shell : {L"C:\\Windows\\Explorer.EXE", L"explorer.exe", L"\"C:\\Windows\\explorer.exe\"  ", L"C:\\Windows\\explorer.exe /NOUACCHECK",
                                 L"C:\\WINDOWS\\Explorer.EXE /LOADSAVEDWINDOWS"})
        EXPECT_TRUE(IsShellCommandLine(shell)) << shell;
    for (const wchar_t* other :
         {L"C:\\Windows\\explorer.exe /factory,{75dff2b7-6936-4c06-a8bb-676a7b00b24b} -Embedding", L"\"C:\\Windows\\explorer.exe\" C:\\Users",
          L"explorer.exe /select,C:\\a.txt", L"explorer.exe ::{20D04FE0-3AEA-1069-A2D8-08002B30309D}", L"explorer.exe shell:Downloads",
          L"\"C:\\Windows\\explorer.exe\" ms-settings:display", L"C:\\Tools\\notepad.exe", L"\"C:\\Windows\\explorer.exe", L""})
        EXPECT_FALSE(IsShellCommandLine(other)) << other;
}

class FakeSettings final : public SettingsWorld {
public:
    ULONGLONG now = 0, shellAt = 0, shownAt = ~0ULL, stopAt = ~0ULL;
    int showsAt = 0; // the attempt that brings them; -1: none
    bool asleep = false;
    int opened = 0, raised = 0, ended = 0;

    bool ShellUp() override { return now >= shellAt; }
    bool Showing() override { return now >= shownAt; }
    void EndUnseen() override { asleep = false, ++ended; }
    void Open(int attempt) override
    {
        ++opened;
        if (attempt == showsAt && !asleep && ShellUp())
            shownAt = now + 1500;
    }
    void Raise() override { ++raised; }
    bool Pause(DWORD ms) override { return (now += ms) < stopAt; }
};

TEST(WindowsSettingsTest, AreSeenOrExplorerIsNeeded)
{
    FakeSettings sleeping;
    sleeping.asleep = true;
    sleeping.shellAt = 900;
    EXPECT_TRUE(ShowSettings(sleeping)) << "one that sleeps would swallow the start";
    EXPECT_EQ(sleeping.opened, 1);
    EXPECT_GT(sleeping.raised, 0);

    FakeSettings second;
    second.showsAt = 1;
    EXPECT_TRUE(ShowSettings(second));
    EXPECT_EQ(second.opened, 2);

    FakeSettings open;
    open.shownAt = 0;
    EXPECT_TRUE(ShowSettings(open));
    EXPECT_EQ(open.ended, 0) << "what the user sees is left alone, and takes the new page";
    EXPECT_EQ(open.opened, 1);

    FakeSettings never;
    never.showsAt = -1;
    EXPECT_FALSE(ShowSettings(never));
    EXPECT_LE(never.now, 15000u);

    FakeSettings noShell;
    noShell.shellAt = 60000;
    EXPECT_FALSE(ShowSettings(noShell));
    EXPECT_EQ(noShell.opened, 0);

    FakeSettings stopped;
    stopped.showsAt = -1;
    stopped.stopAt = 1000;
    EXPECT_FALSE(ShowSettings(stopped));
    EXPECT_LE(stopped.now, 1200u) << "WuYou quits: at once";
}

TEST(WindowsSettingsTest, KnowsItsRequests)
{
    const auto as = [](const wchar_t* target, const wchar_t* verb = L"") {
        LaunchRequest request;
        request.target = target;
        request.verb = verb;
        const auto settings = AsWindowsSettings(request);
        return settings ? settings->target : std::wstring{};
    };
    EXPECT_EQ(as(L"ms-settings:display"), L"ms-settings:display");
    EXPECT_EQ(as(L"MS-Settings:"), L"MS-Settings:");
    EXPECT_EQ(as(L"ms-availablenetworks:"), L"ms-settings:network-wifi");
    EXPECT_EQ(as(L"ms-settings-connectabledevices:devicediscovery"), L"ms-settings:connecteddevices");
    EXPECT_FALSE(as(L"windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel").empty());
    EXPECT_FALSE(as(L"shell:AppsFolder\\windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel", L"open").empty());
    for (const wchar_t* other :
         {L"", L"C:\\", L"C:\\Windows\\", L"https://example.org/ms-settings:", L"Microsoft.WindowsCalculator_8wekyb3d8bbwe!App", L"ms-settingsx:"})
        EXPECT_TRUE(as(other).empty()) << other;
    EXPECT_TRUE(as(L"ms-settings:display", L"runas").empty());

    EXPECT_TRUE(PlainSettingsAddress(L"ms-settings:defaultapps?registeredAppMachine=A%26B"));
    for (const wchar_t* other : {L"ms-settings:a b", L"ms-settings:\"", L"ms-settings:a,b", L"ms-settings:a/b", L"C:\\a", L""})
        EXPECT_FALSE(PlainSettingsAddress(other)) << other;
}

TEST(ShellDutiesTest, PlacesWindows)
{
    const auto same = [](const RECT& a, const RECT& b) { return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom; };
    const RECT work{-1920, 40, 1, 1040};
    const RECT left = HalfOf(work, true), right = HalfOf(work, false);
    EXPECT_EQ(left.right, right.left) << "no gap and no overlap, an odd width too";
    EXPECT_TRUE(left.left == work.left && right.right == work.right && left.top == work.top && right.bottom == work.bottom);

    const RECT screen{0, 0, 1000, 800};
    EXPECT_TRUE(same(InsideOf({-50, -30, 250, 170}, screen), {0, 0, 300, 200}));
    EXPECT_TRUE(same(InsideOf({900, 700, 1200, 900}, screen), {700, 600, 1000, 800}));
    EXPECT_TRUE(same(InsideOf({10, 10, 20, 20}, screen), {10, 10, 20, 20}));
    EXPECT_TRUE(same(InsideOf({-5, 0, 1200, 100}, screen), {-5, 0, 1200, 100})) << "larger than the screen: left alone";
}

} // namespace
