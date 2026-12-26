#include "settings.h"
#include "ui/stage_displays.h"
#include "ui/stage_manager.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace {

wuyou::DisplayInfo MakeDisplay(HMONITOR mon, const wchar_t* id, RECT bounds, bool primary)
{
    RECT work = bounds;
    work.bottom -= 48;
    return {mon, id, bounds, work, primary};
}

} // namespace

TEST(StageDisplaysTest, OuterEdgeAndTargets)
{
    auto* m1 = reinterpret_cast<HMONITOR>(static_cast<uintptr_t>(1));
    auto* m2 = reinterpret_cast<HMONITOR>(static_cast<uintptr_t>(2));
    auto* m3 = reinterpret_cast<HMONITOR>(static_cast<uintptr_t>(3));

    const std::vector<wuyou::DisplayInfo> single = {MakeDisplay(m1, L"disp-1", RECT{0, 0, 1920, 1080}, true)};
    EXPECT_TRUE(!wuyou::ResolveStageSideForDisplay(single, 0, false, true)) << "single display follows default left";
    EXPECT_TRUE(wuyou::ResolveStageSideForDisplay(single, 0, true, true)) << "single display follows default right";

    // Left secondary with negative X + right primary (typical dual-screen topology).
    const std::vector<wuyou::DisplayInfo> leftSecRightPri = {
        MakeDisplay(m1, L"pri", RECT{0, 0, 1707, 1067}, true),
        MakeDisplay(m2, L"sec-left", RECT{-1707, 0, 0, 1067}, false),
    };
    const auto allOuter = wuyou::ResolveStageDisplayTargets(leftSecRightPri, L"all", L"", false, true);
    EXPECT_TRUE(allOuter.size() == 2 && allOuter[0].id == L"pri" && allOuter[0].onRight && allOuter[1].id == L"sec-left" && !allOuter[1].onRight)
        << "left secondary uses left edge and right primary uses right outer edge";

    const auto allDefault = wuyou::ResolveStageDisplayTargets(leftSecRightPri, L"all", L"", false, false);
    EXPECT_TRUE(allDefault.size() == 2 && !allDefault[0].onRight && !allDefault[1].onRight) << "without outerEdge all displays follow global stageOnRight";

    // Left primary + right secondary.
    const std::vector<wuyou::DisplayInfo> leftPriRightSec = {
        MakeDisplay(m1, L"pri-left", RECT{0, 0, 1920, 1080}, true),
        MakeDisplay(m2, L"sec-right", RECT{1920, 0, 3840, 1080}, false),
    };
    const auto lrOuter = wuyou::ResolveStageDisplayTargets(leftPriRightSec, L"all", L"", true, true);
    EXPECT_TRUE(lrOuter.size() == 2 && !lrOuter[0].onRight && lrOuter[1].onRight) << "left primary uses left edge and right secondary uses right edge";

    // Three displays: left, center, right.
    const std::vector<wuyou::DisplayInfo> three = {
        MakeDisplay(m1, L"left", RECT{-1920, 0, 0, 1080}, false),
        MakeDisplay(m2, L"center", RECT{0, 0, 1920, 1080}, true),
        MakeDisplay(m3, L"right", RECT{1920, 0, 3840, 1080}, false),
    };
    const auto threeOuter = wuyou::ResolveStageDisplayTargets(three, L"all", L"", true, true);
    EXPECT_TRUE(threeOuter.size() == 3 && !threeOuter[0].onRight && threeOuter[1].onRight && threeOuter[2].onRight)
        << "three-screen outer edges place left on left, right on right, center falls back to stageOnRight";

    // Vertically stacked displays: no horizontal neighbors, fall back to stageOnRight.
    const std::vector<wuyou::DisplayInfo> stacked = {
        MakeDisplay(m1, L"bottom", RECT{0, 0, 1920, 1080}, true),
        MakeDisplay(m2, L"top", RECT{0, -1080, 1920, 0}, false),
    };
    const auto stackedOuter = wuyou::ResolveStageDisplayTargets(stacked, L"all", L"", false, true);
    EXPECT_TRUE(stackedOuter.size() == 2 && !stackedOuter[0].onRight && !stackedOuter[1].onRight)
        << "stacked displays with no horizontal neighbors fall back to stageOnRight";

    // Desktop-only mode selects desktopDisplay or falls back to primary.
    const auto desktopPicked = wuyou::ResolveStageDisplayTargets(leftSecRightPri, L"desktop", L"sec-left", true, true);
    EXPECT_TRUE(desktopPicked.size() == 1 && desktopPicked[0].id == L"sec-left" && desktopPicked[0].onRight)
        << "desktop mode selects requested desktopDisplay and preserves stageOnRight";
    const auto desktopFallback = wuyou::ResolveStageDisplayTargets(leftSecRightPri, L"desktop", L"unplugged-id", false, true);
    EXPECT_TRUE(desktopFallback.size() == 1 && desktopFallback[0].id == L"pri" && !desktopFallback[0].onRight)
        << "desktop mode falls back to primary when desktopDisplay is disconnected";
}

TEST(StageDisplaysTest, StateJsonAndDesktopStow)
{
    wuyou::StageHostSavedState v1;
    EXPECT_TRUE(wuyou::ParseStageHostStateJson(LR"({"parked":[{"hwnd":1234,"key":"app.exe|4d2"}],"sets":[["app.exe|4d2"]]})", v1)) << "v1 stage.json parses";
    EXPECT_TRUE(v1.byDisplay.empty() && v1.legacy.has_value() && v1.legacy->parked.size() == 1 && v1.legacy->parked[0].hwnd == 1234 &&
                v1.legacy->parked[0].key == L"app.exe|4d2" && v1.legacy->sets.size() == 1)
        << "v1 stage.json populates legacy fallback";

    std::unordered_map<std::wstring, wuyou::StageDisplaySavedState> map;
    map[L"disp-pri"] = {{{1001, L"a.exe|3e9"}}, {{L"a.exe|3e9"}}};
    map[L"disp-sec"] = {{{2002, L"b.exe|7d2"}}, {{L"b.exe|7d2"}}};
    const std::wstring jsonText = wuyou::SerializeStageHostStateJson(map);
    wuyou::StageHostSavedState v2;
    EXPECT_TRUE(wuyou::ParseStageHostStateJson(jsonText, v2)) << "v2 multi-monitor stage.json parses";
    EXPECT_TRUE(!v2.legacy.has_value() && v2.byDisplay.size() == 2 && v2.byDisplay.at(L"disp-pri").parked[0].hwnd == 1001 &&
                v2.byDisplay.at(L"disp-sec").parked[0].key == L"b.exe|7d2")
        << "v2 multi-monitor stage.json round-trips per-display state";

    // Kept by a version that put an app's windows on one card: apart, once.
    wuyou::StageHostSavedState shared;
    EXPECT_TRUE(wuyou::ParseStageHostStateJson(LR"({"version":2,"displays":{"d":{"parked":[],"sets":[["a.exe|1","a.exe|2","b.exe|3"]]}}})", shared));
    ASSERT_TRUE(shared.byDisplay.contains(L"d"));
    EXPECT_EQ(shared.byDisplay.at(L"d").sets, (std::vector<std::vector<std::wstring>>{{L"a.exe|1", L"b.exe|3"}, {L"a.exe|2"}}));
    // Put together by the user since: they stay.
    map = {};
    map[L"d"] = {{}, {{L"a.exe|1", L"a.exe|2"}}};
    EXPECT_TRUE(wuyou::ParseStageHostStateJson(wuyou::SerializeStageHostStateJson(map), shared));
    ASSERT_TRUE(shared.byDisplay.contains(L"d"));
    EXPECT_EQ(shared.byDisplay.at(L"d").sets.size(), 1u);

    auto* m1 = reinterpret_cast<HMONITOR>(static_cast<uintptr_t>(1));
    auto* m2 = reinterpret_cast<HMONITOR>(static_cast<uintptr_t>(2));
    EXPECT_TRUE(wuyou::IsDesktopStowOnMonitor(m1, m1) && !wuyou::IsDesktopStowOnMonitor(m1, m2) && !wuyou::IsDesktopStowOnMonitor(nullptr, nullptr))
        << "desktop stow predicate isolates by monitor";
}

TEST(StageDisplaysTest, SettingsRoundTrip)
{
    wuyou::Settings s;
    wuyou::Settings parsed;
    EXPECT_TRUE(s.stageDisplayMode == L"desktop" && !s.stageOuterEdge) << "stageDisplayMode defaults to desktop and stageOuterEdge defaults to false";
    s.stageDisplayMode = L"all";
    s.stageOuterEdge = true;
    EXPECT_TRUE(wuyou::Settings::FromJson(s.ToJson(), wuyou::Settings{}, parsed) && parsed.stageDisplayMode == L"all" && parsed.stageOuterEdge)
        << "stageDisplayMode and stageOuterEdge survive round trip";
    EXPECT_TRUE(wuyou::Settings::FromJson(LR"({"stageDisplayMode":"bogus","stageOuterEdge":"bad"})", s, parsed) && parsed.stageDisplayMode == L"desktop" &&
                parsed.stageOuterEdge)
        << "invalid stageDisplayMode normalizes to desktop and malformed stageOuterEdge retains previous value";
}

TEST(StageDisplaysTest, SelectStageMinimizeOwnerIsolatesByDisplay)
{
    auto* m1 = reinterpret_cast<HMONITOR>(static_cast<uintptr_t>(1));
    auto* m2 = reinterpret_cast<HMONITOR>(static_cast<uintptr_t>(2));
    using C = wuyou::StageMinimizeCandidate;

    const std::vector<C> both = {{m1, true, false, false, true, true, true}, {m2, true, false, false, true, true, true}};
    EXPECT_EQ(wuyou::SelectStageMinimizeOwner(both, m2), 1);
    EXPECT_EQ(wuyou::SelectStageMinimizeOwner(both, m1), 0);

    // Stale parked_ on m1 after cross-display move: m2 adopts when minimizeToStrip is on, never m1; off -> Genie (-1).
    const std::vector<C> staleParked = {{m1, true, true, false, true, false, true}, {m2, true, false, false, true, false, true}};
    EXPECT_EQ(wuyou::SelectStageMinimizeOwner(staleParked, m2), 1);
    EXPECT_EQ(wuyou::SelectStageMinimizeOwner(staleParked, m1), 0);
    const std::vector<C> stripOff = {{m1, true, true, false, false, false, true}, {m2, true, false, false, false, false, true}};
    EXPECT_EQ(wuyou::SelectStageMinimizeOwner(stripOff, m2), -1);
    EXPECT_EQ(wuyou::SelectStageMinimizeOwner(stripOff, m1), 0);

    // Excluded window on m2 and dock-minimized window remembered by no stage return -1.
    const std::vector<C> excluded = {{m1, true, false, false, true, true, true}, {m2, true, false, false, true, false, false}};
    EXPECT_EQ(wuyou::SelectStageMinimizeOwner(excluded, m2), -1);
    const std::vector<C> dockMin = {{m1, true, false, false, true, false, true}, {m2, true, false, false, true, false, true}};
    EXPECT_EQ(wuyou::SelectStageMinimizeOwner(dockMin, m2), -1);

    // Desktop-only mode: m1 owns m1 windows, never m2 windows even with stale state.
    const std::vector<C> desktop = {{m1, true, true, false, true, true, true}};
    EXPECT_EQ(wuyou::SelectStageMinimizeOwner(desktop, m1), 0);
    EXPECT_EQ(wuyou::SelectStageMinimizeOwner(desktop, m2), -1);
    EXPECT_EQ(wuyou::SelectStageMinimizeOwner(desktop, nullptr), -1);
}

// StageHost defers replacing stages while any scope is open (a COM call inside one pumps messages).
TEST(StageDisplaysTest, BusyScopeNests)
{
    using Busy = wuyou::StageManager::BusyScope;
    EXPECT_FALSE(Busy::Any());
    {
        const Busy outer;
        EXPECT_TRUE(Busy::Any());
        {
            const Busy inner;
            EXPECT_TRUE(Busy::Any());
        }
        EXPECT_TRUE(Busy::Any());
    }
    EXPECT_FALSE(Busy::Any());
}
