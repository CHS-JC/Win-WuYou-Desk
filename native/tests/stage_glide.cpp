#include "clock.h"
#include "ui/stage_empty.h"
#include "ui/stage_glide.h"
#include "shell/stage_aside.h"
#include "shell/stage_veil.h"

#include <dwmapi.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include <cstdint>

using namespace wuyou;

namespace {

void Pause(DWORD ms) { WaitForSingleObject(GetCurrentProcess(), ms); }

bool Until(const std::function<bool()>& done, DWORD ms)
{
    const ULONGLONG end = GetTickCount64() + ms;
    while (!done())
        if (GetTickCount64() > end)
            return false;
        else
            Pause(5);
    return true;
}

// Windows of another app: on a thread of their own that takes `slowMs` for each new size.
struct Apps {
    struct Seen {
        std::atomic<int> sizes = 0, shrunk = 0;
        LONG last = 0;
        DWORD slowMs = 0;
        POINT least{};
    };
    std::vector<HWND> windows;
    std::vector<std::unique_ptr<Seen>> seen;

    static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l)
    {
        auto* s = reinterpret_cast<Seen*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (s && m == WM_SIZE) {
            ++s->sizes;
            if (LONG(LOWORD(l)) < s->last)
                ++s->shrunk;
            s->last = LOWORD(l);
            if (s->slowMs)
                Pause(s->slowMs);
        }
        if (s && m == WM_GETMINMAXINFO && s->least.x) {
            reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = s->least;
            return 0;
        }
        return DefWindowProcW(h, m, w, l);
    }

    explicit Apps(const std::vector<RECT>& at, DWORD slowMs = 0, POINT least = {})
    {
        std::atomic<bool> up = false;
        thread_ = std::thread([&, slowMs, least] {
            WNDCLASSW wc{};
            wc.lpfnWndProc = Proc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpszClassName = L"StageGlideTest";
            RegisterClassW(&wc);
            for (const RECT& r : at) {
                HWND h = CreateWindowExW(0, wc.lpszClassName, L"app", WS_OVERLAPPEDWINDOW, r.left, r.top, r.right - r.left, r.bottom - r.top, nullptr, nullptr,
                                         wc.hInstance, nullptr);
                ShowWindow(h, SW_SHOWNOACTIVATE);
                seen.push_back(std::make_unique<Seen>());
                RECT inside{}; // as WM_SIZE says it
                GetClientRect(h, &inside);
                seen.back()->last = inside.right;
                seen.back()->slowMs = slowMs;
                seen.back()->least = least;
                SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(seen.back().get()));
                windows.push_back(h);
            }
            id_ = GetCurrentThreadId();
            up = true;
            MSG msg;
            while (GetMessageW(&msg, nullptr, 0, 0) > 0)
                DispatchMessageW(&msg);
            for (HWND h : windows)
                DestroyWindow(h);
        });
        while (!up)
            Pause(5);
        Pause(150); // shown, its first messages over
    }
    ~Apps()
    {
        PostThreadMessageW(id_, WM_QUIT, 0, 0);
        thread_.join();
    }
    RECT Frame(size_t i) const
    {
        RECT r{};
        if (FAILED(DwmGetWindowAttribute(windows[i], DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))))
            GetWindowRect(windows[i], &r);
        return r;
    }

private:
    std::thread thread_;
    DWORD id_ = 0;
};

TEST(StageGlideTest, PaceWaitsForTheWindow)
{
    StagePace pace;
    const RECT a{0, 0, 100, 100}, b{0, 0, 110, 100}, c{0, 0, 105, 100};
    EXPECT_TRUE(pace.Ready(a, 1000));
    pace.Sent(a, b, 1000);
    EXPECT_FALSE(pace.Ready(a, 1020)) << "not taken yet: no second step behind it";
    EXPECT_TRUE(pace.Ready(b, 1024));
    pace.Sent(b, a, 1024);
    EXPECT_FALSE(pace.Ready(a, 1026)) << "an app has time to draw";
    pace.Sent(b, a, 1100);
    EXPECT_TRUE(pace.Ready(c, 1130)) << "it took a part of it: that is an answer";
    pace = {};
    pace.Sent(a, b, 1000);
    EXPECT_TRUE(pace.Ready(a, 1061)) << "none for long: asked again";
    pace.Sent(a, b, 1061);
    EXPECT_FALSE(pace.Ready(a, 1122)) << "but less often";
}

TEST(StageGlideTest, GrowsStepByStepToItsPlace)
{
    Apps apps({{100, 100, 500, 400}});
    StageGlide glide(nullptr, 0);
    const RECT to{200, 80, 1000, 700};
    glide.To(apps.windows[0], to, 300, {});
    EXPECT_TRUE(glide.Moving(apps.windows[0]));
    ASSERT_TRUE(Until([&] { return !glide.Any(); }, 3000));
    const RECT is = apps.Frame(0);
    EXPECT_TRUE(StageNearRect(is, to, 1)) << is.left << "," << is.top << " " << is.right << "," << is.bottom;
    EXPECT_GE(apps.seen[0]->sizes, 6) << "sized on its way, not only at its end";
    EXPECT_EQ(apps.seen[0]->shrunk, 0) << "never back";
}

TEST(StageGlideTest, ASlowAppIsNotBuriedInSteps)
{
    Apps apps({{100, 100, 500, 400}}, 40);
    StageGlide glide(nullptr, 0);
    const RECT to{100, 100, 1000, 700};
    const double start = ClockMs();
    glide.To(apps.windows[0], to, 300, {});
    ASSERT_TRUE(Until([&] { return !glide.Any(); }, 3000));
    EXPECT_LT(ClockMs() - start, 800) << "there soon after the time it was given";
    EXPECT_TRUE(StageNearRect(apps.Frame(0), to, 1));
    EXPECT_LE(apps.seen[0]->sizes, 14);
}

TEST(StageGlideTest, TurnsOnItsWayAndStops)
{
    Apps apps({{100, 100, 500, 400}});
    StageGlide glide(nullptr, 0);
    glide.To(apps.windows[0], {100, 100, 1200, 800}, 400, {});
    Pause(80);
    const RECT back{60, 60, 460, 360};
    glide.To(apps.windows[0], back, 200, {});
    ASSERT_TRUE(Until([&] { return !glide.Any(); }, 3000));
    EXPECT_TRUE(StageNearRect(apps.Frame(0), back, 1));
}

TEST(StageGlideTest, NeighboursFollowTheOneBeingSized)
{
    const std::vector<RECT> at{{0, 0, 500, 600}, {512, 0, 1000, 294}, {512, 306, 1000, 600}};
    Apps apps(at);
    StageGlide glide(nullptr, 0);
    std::vector<StageGlide::Linked> links;
    std::vector<RECT> frames;
    for (size_t i = 0; i < 3; ++i) {
        frames.push_back(apps.Frame(i));
        StageTile tile;
        tile.own = SIZE{frames[i].right - frames[i].left, frames[i].bottom - frames[i].top};
        links.push_back({apps.windows[i], tile, at[i]});
    }
    glide.Link(links, 0, at[0], {0, 0, 1000, 600}, 12);
    for (int w = 500; w <= 700; w += 10) { // the user's hand
        SetWindowPos(apps.windows[0], nullptr, 0, 0, w, 600, SWP_NOZORDER | SWP_NOACTIVATE);
        Pause(10);
    }
    EXPECT_TRUE(Until([&] { return std::abs(apps.Frame(1).left - 712) <= 1 && std::abs(apps.Frame(2).left - 712) <= 1; }, 250)) << "while it is held";
    EXPECT_GE(apps.seen[1]->sizes, 6) << "step by step with it, the app left time to draw each (StagePace)";
    EXPECT_TRUE(glide.Unlink());
    EXPECT_NEAR(apps.Frame(1).right, 1000, 1);
    EXPECT_TRUE(Until([&] { return !glide.Any(); }, 1000));
}

TEST(StageGlideTest, LearnsTheLeastSize)
{
    Apps apps({{100, 100, 900, 700}}, 0, {640, 480});
    StageGlide glide(nullptr, 0);
    glide.Learn(apps.windows[0]);
    EXPECT_TRUE(Until([&] { return glide.Least(apps.windows[0]).cx > 0; }, 1000));
    EXPECT_NEAR(glide.Least(apps.windows[0]).cx, 640, 20);
}

TEST(StageGlideTest, NudgedAWindowKeepsItsSize)
{
    for (const DWORD slowMs : {0, 200}) {
        Apps apps({{100, 100, 900, 700}}, slowMs);
        StageGlide glide(nullptr, 0);
        const RECT before = apps.Frame(0);
        const int sizes = apps.seen[0]->sizes;
        glide.Nudge(apps.windows[0]);
        glide.Nudge(apps.windows[0]);
        EXPECT_TRUE(Until([&] { return apps.Frame(0).bottom == before.bottom - 1; }, 500));
        EXPECT_TRUE(Until([&] { return apps.seen[0]->sizes == sizes + 2; }, 1500)) << "a pixel less, and back";
        const RECT after = apps.Frame(0);
        EXPECT_TRUE(EqualRect(&before, &after));
    }
}

TEST(StageGlideTest, NudgedAsTheUserSizesIt)
{
    Apps apps({{100, 100, 900, 700}});
    StageGlide glide(nullptr, 0);
    glide.Nudge(apps.windows[0]);
    ASSERT_TRUE(Until([&] { return apps.seen[0]->sizes > 1; }, 500));
    SetWindowPos(apps.windows[0], nullptr, 0, 0, 400, 300, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    Pause(300);
    const RECT is = apps.Frame(0);
    EXPECT_LT(is.right - is.left, 420) << "the user's size stays";
}

TEST(StageEmptyTest, APictureWithNothingInItIsTold)
{
    constexpr int kW = 1200, kH = 800;
    std::vector<uint8_t> px(size_t(kW) * kH * 4, 0x26);
    const auto fill = [&](int left, int top, int right, int bottom, uint8_t v) {
        for (int y = top; y < bottom; ++y)
            std::fill_n(px.begin() + (ptrdiff_t(y) * kW + left) * 4, ptrdiff_t(right - left) * 4, v);
    };
    fill(1060, 12, 1180, 28, 0x90); // caption buttons
    EXPECT_TRUE(StageEmptyPicture(px.data(), kW, kH, kW * 4));
    fill(100, 300, 700, 320, 0xE0); // a line of text
    EXPECT_FALSE(StageEmptyPicture(px.data(), kW, kH, kW * 4));
    EXPECT_FALSE(StageEmptyPicture(nullptr, kW, kH, kW * 4));
}

TEST(StageEmptyTest, WhatAWindowShowsOnItsWayIsTold)
{
    struct Look {
        int w, h;
        std::vector<uint8_t> px;
        Look(int wide, int high, uint8_t v, uint8_t a = 255) : w(wide), h(high), px(size_t(wide) * size_t(high) * 4, v) { Fill(0, 0, w, h, v, a); }
        void Fill(int left, int top, int right, int bottom, uint8_t v, uint8_t a = 255)
        {
            for (int y = top; y < bottom; ++y)
                for (int x = left; x < right; ++x) {
                    uint8_t* p = px.data() + (size_t(y) * size_t(w) + size_t(x)) * 4;
                    p[0] = p[1] = p[2] = v, p[3] = a;
                }
        }
        void Text(int left, int top, int right, int bottom)
        {
            for (int x = left; x + 2 < right; x += 6)
                Fill(x, top, x + 2, bottom, 0xE0);
        }
        StageLines Lines() const { return StageLines::Of(px.data(), w, h, size_t(w) * 4); }
    };
    Look before(1200, 800, 0x26);
    before.Text(1000, 0, 1190, 60); // its title bar
    before.Text(40, 120, 1100, 760);
    const StageLines was = before.Lines();
    EXPECT_FALSE(StageBlank(was, was, false));

    Look half(1200, 800, 0x26); // laid out for another size, less of it to be seen
    half.Text(1000, 0, 1190, 60);
    half.Text(40, 300, 500, 760);
    EXPECT_FALSE(StageBlank(half.Lines(), was, false));

    Look bare(1200, 800, 0x26); // its title bar only: it has not drawn itself
    bare.Text(1000, 0, 1190, 60);
    EXPECT_TRUE(StageBlank(bare.Lines(), was, false));
    EXPECT_FALSE(StageBlank(bare.Lines(), bare.Lines(), false)) << "an empty document was empty before";
    EXPECT_FALSE(StageBlank(bare.Lines(), {}, false)) << "no picture to go by";

    EXPECT_TRUE(StageBlank(Look(1200, 800, 0, 0).Lines(), {}, false)) << "nothing there at all";
    EXPECT_TRUE(StageBlank(Look(1200, 800, 0).Lines(), {}, false)) << "black, and it is not a dark one";
    EXPECT_FALSE(StageBlank(Look(1200, 800, 0).Lines(), {}, true));
    EXPECT_FALSE(StageBlank({}, was, false)) << "not known";

    Look late = before; // the page in it is still as wide as it was: black beside it, or below
    late.Fill(1100, 100, 1200, 800, 0);
    EXPECT_TRUE(StageGap(late.Lines(), was, 1200));
    EXPECT_FALSE(StageGap(late.Lines(), late.Lines(), 1200)) << "it was so before";
    for (const int high : {12, 24, 48, 100}) { // the taskbar gone, and what is new at the bottom not drawn yet
        late = before;
        late.Fill(0, 800 - high, 1200, 800, 0);
        EXPECT_TRUE(StageGap(late.Lines(), was, 1200)) << high;
    }
    late = before;
    late.Fill(0, 799, 1200, 800, 0);
    EXPECT_FALSE(StageGap(late.Lines(), was, 1200)) << "a border";
    EXPECT_TRUE(StageBlank(Look(1200, 800, 0xFF).Lines(), Look(1200, 800, 0x18).Lines(), true)) << "a dark one, white all over";
    EXPECT_FALSE(StageBlank(Look(1200, 800, 0xFF).Lines(), Look(1200, 800, 0xFF).Lines(), true)) << "a white page in a dark app";
    EXPECT_FALSE(StageBlank(Look(1200, 800, 0xFF).Lines(), Look(1200, 800, 0x18).Lines(), false));
    late = before;
    late.Fill(0, 700, 1200, 800, 0);
    EXPECT_TRUE(StageGap(late.Lines(), was, 1200));
    EXPECT_FALSE(StageGap(was, was, 1200) || StageGap({}, was, 1200) || StageGap(was, {}, 1200));

    // Drawn without opacity (GDI): not empty, and to be drawn solid.
    Look loose = before;
    loose.Fill(0, 0, 1200, 60, 0x2D, 0);
    EXPECT_TRUE(loose.Lines().Loose());
    EXPECT_FALSE(StageBlank(loose.Lines(), was, false));
    EXPECT_FALSE(was.Loose());
    Look all(1200, 800, 0xF0, 0);
    EXPECT_FALSE(StageBlank(all.Lines(), {}, false));
}

// A window of another process: this program again, with this test only.
TEST(StageVeilTest, DISABLED_App)
{
    WNDCLASSW wc{};
    wc.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
        if (m == WM_DESTROY)
            PostQuitMessage(0);
        return DefWindowProcW(h, m, w, l);
    };
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"StageVeilApp";
    RegisterClassW(&wc);
    HWND h = CreateWindowExW(0, wc.lpszClassName, L"app", WS_OVERLAPPEDWINDOW, 100, 100, 400, 300, nullptr, nullptr, wc.hInstance, nullptr);
    ShowWindow(h, SW_SHOWNOACTIVATE);
    SetTimer(h, 1, 20000, [](HWND w, UINT, UINT_PTR, DWORD) { DestroyWindow(w); });
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
        DispatchMessageW(&msg);
}

struct OtherApp {
    PROCESS_INFORMATION info{};
    HWND window = nullptr;
    OtherApp()
    {
        wchar_t self[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, self, MAX_PATH);
        std::wstring line = L"\"" + std::wstring(self) + L"\" --gtest_also_run_disabled_tests --gtest_filter=StageVeilTest.DISABLED_App";
        STARTUPINFOW si{sizeof(si)};
        CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &info);
        Until([&] { return (window = FindWindowW(L"StageVeilApp", nullptr)) != nullptr && IsWindowVisible(window); }, 10000);
        Pause(200);
    }
    ~OtherApp()
    {
        PostMessageW(window, WM_CLOSE, 0, 0);
        WaitForSingleObject(info.hProcess, 3000);
        CloseHandle(info.hThread);
        CloseHandle(info.hProcess);
    }
    bool Layered() const { return (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_LAYERED) != 0; }
    int Alpha() const
    {
        BYTE alpha = 255;
        DWORD flags = 0;
        return GetLayeredWindowAttributes(window, nullptr, &alpha, &flags) && (flags & LWA_ALPHA) ? alpha : 255;
    }
};

TEST(StageVeilTest, SizedUnseenAndGivenBack)
{
    OtherApp app;
    ASSERT_TRUE(app.window);
    const RECT to{300, 50, 1000, 700};
    {
        StageGlide glide(nullptr, 0);
        glide.Under(app.window, to, {});
        ASSERT_TRUE(Until([&] { return glide.Veiled(app.window) && glide.SizedFor(app.window) > 0; }, 2000));
        EXPECT_TRUE(app.Layered());
        EXPECT_EQ(app.Alpha(), 0);
        RECT is{};
        if (FAILED(DwmGetWindowAttribute(app.window, DWMWA_EXTENDED_FRAME_BOUNDS, &is, sizeof(is))))
            GetWindowRect(app.window, &is);
        EXPECT_TRUE(StageNearRect(is, to, 2));
        glide.Reveal(app.window);
        EXPECT_TRUE(Until([&] { return !stage_veil::Is(app.window); }, 1000));
        EXPECT_FALSE(app.Layered()) << "as it was";
        // Never told to show it again: after a while it is, all the same.
        glide.Under(app.window, {100, 100, 700, 500}, {});
        ASSERT_TRUE(Until([&] { return app.Alpha() == 0; }, 1000));
        EXPECT_TRUE(Until([&] { return !app.Layered(); }, 3500));
        glide.Under(app.window, to, {});
        ASSERT_TRUE(Until([&] { return app.Alpha() == 0; }, 1000));
    }
    EXPECT_FALSE(app.Layered()) << "WuYou ends: given back at once";
}

TEST(StageVeilTest, HiddenItChangesItsSizeItself)
{
    OtherApp app;
    ASSERT_TRUE(app.window);
    StageGlide glide(nullptr, 0);
    glide.Hide(app.window);
    ASSERT_TRUE(Until([&] { return glide.Veiled(app.window); }, 1000));
    EXPECT_EQ(app.Alpha(), 0);
    EXPECT_LT(glide.SizedFor(app.window), 0) << "it has not yet";
    ShowWindowAsync(app.window, SW_SHOWMAXIMIZED);
    EXPECT_TRUE(Until([&] { return glide.SizedFor(app.window) >= 0; }, 300));
    EXPECT_TRUE(IsZoomed(app.window));
    glide.Reveal(app.window);
    EXPECT_TRUE(Until([&] { return !app.Layered(); }, 1000));
    // One that stays as it is does not keep anyone waiting.
    glide.Hide(app.window);
    EXPECT_TRUE(Until([&] { return glide.SizedFor(app.window) >= 0; }, 1500));
    glide.Reveal(app.window, true);
    EXPECT_TRUE(Until([&] { return !app.Layered(); }, 1000));
}

TEST(StageVeilTest, LeftUnseenIsFoundAgain)
{
    OtherApp app;
    ASSERT_TRUE(app.window);
    ASSERT_TRUE(stage_veil::On(app.window));
    EXPECT_EQ(app.Alpha(), 0);
    stage_veil::Sweep();
    EXPECT_FALSE(app.Layered());
    EXPECT_FALSE(stage_veil::Is(app.window));
    // One with an opacity of its own is left alone.
    SetWindowLongPtrW(app.window, GWL_EXSTYLE, GetWindowLongPtrW(app.window, GWL_EXSTYLE) | WS_EX_LAYERED);
    SetLayeredWindowAttributes(app.window, 0, 200, LWA_ALPHA);
    EXPECT_FALSE(stage_veil::On(app.window));
    EXPECT_EQ(app.Alpha(), 200);
}

} // namespace

namespace {

StageAsidePlace AsideOf(HWND h)
{
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTOPRIMARY), &mi);
    return {true, true, {mi.rcMonitor.right - kStageAsidePx, mi.rcMonitor.bottom - kStageAsidePx}};
}

RECT FrameOf(HWND h)
{
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))))
        GetWindowRect(h, &r);
    return r;
}

bool Beside(const RECT& frame, const StageAsidePlace& p) { return std::abs(frame.left - p.at.x) <= 1 && std::abs(frame.top - p.at.y) <= 1; }

} // namespace

TEST(StageAsideTest, GoesBesideTheScreenIsSizedThereAndComesToItsPlace)
{
    const Apps apps({{100, 100, 500, 400}});
    const HWND h = apps.windows[0];
    StageGlide glide(nullptr, 0);
    const StageAsidePlace place = AsideOf(h);
    const RECT to{60, 60, 760, 560};
    glide.Aside(h, place, SIZE{420, 310}, to);
    ASSERT_TRUE(Until([&] { return glide.AsideFor(h) >= 0; }, 2000));
    EXPECT_TRUE(Beside(apps.Frame(0), place));
    EXPECT_TRUE(stage_aside::Is(h));
    for (const LONG w : {500, 600, 700}) {
        glide.Size(h, SIZE{w, 500});
        ASSERT_TRUE(Until([&] { return std::abs(apps.Frame(0).right - apps.Frame(0).left - w) <= 2; }, 1500)) << w;
        EXPECT_TRUE(Beside(apps.Frame(0), place)) << "it stays there as it grows";
    }
    EXPECT_LT(glide.LandedFor(h), 0);
    glide.Land(h);
    ASSERT_TRUE(Until([&] { return glide.LandedFor(h) >= 0; }, 2000));
    const RECT is = apps.Frame(0);
    EXPECT_NEAR(is.left, to.left, 2);
    EXPECT_NEAR(is.top, to.top, 2);
    EXPECT_NEAR(is.right, to.right, 2);
    EXPECT_NEAR(is.bottom, to.bottom, 2);
    EXPECT_FALSE(stage_aside::Is(h));
    glide.Reveal(h);
    EXPECT_TRUE(Until([&] { return !glide.Away(h); }, 500));
}

TEST(StageAsideTest, UnseenItIsSeenAgainOnlyThere)
{
    OtherApp app;
    const HWND h = app.window;
    ASSERT_TRUE(h);
    StageGlide glide(nullptr, 0);
    const RECT was = FrameOf(h);
    glide.Hide(h);
    ASSERT_TRUE(Until([&] { return glide.Veiled(h); }, 2000));
    glide.Aside(h, AsideOf(h), SIZE{400, 300}, std::nullopt);
    ASSERT_TRUE(Until([&] { return glide.AsideFor(h) >= 0; }, 2000));
    EXPECT_FALSE(stage_veil::Is(h));
    EXPECT_TRUE(Beside(FrameOf(h), AsideOf(h)));
    glide.Land(h);
    ASSERT_TRUE(Until([&] { return glide.LandedFor(h) >= 0; }, 2000));
    const RECT is = FrameOf(h);
    EXPECT_NEAR(is.left, was.left, 2);
    EXPECT_NEAR(is.right, was.right, 2);
}

TEST(StageAsideTest, TurningOnItsWayItIsBackAtItsPlaceUnseenFirst)
{
    OtherApp app;
    const HWND h = app.window;
    ASSERT_TRUE(h);
    StageGlide glide(nullptr, 0);
    const RECT was = FrameOf(h);
    glide.Aside(h, AsideOf(h), SIZE{400, 300}, std::nullopt);
    ASSERT_TRUE(Until([&] { return glide.AsideFor(h) >= 0; }, 2000));
    glide.Again(h); // and its app is asked for another size only once it stands there
    ASSERT_TRUE(Until([&] { return glide.Veiled(h); }, 2000));
    EXPECT_TRUE(stage_veil::Is(h));
    EXPECT_FALSE(stage_aside::Is(h));
    EXPECT_NEAR(FrameOf(h).left, was.left, 2);
    EXPECT_NEAR(FrameOf(h).right, was.right, 2);
    EXPECT_LT(glide.SizedFor(h), 0) << "that it came back is not the size it is to change to";
    ShowWindowAsync(h, SW_SHOWMAXIMIZED);
    ASSERT_TRUE(Until([&] { return glide.SizedFor(h) >= 0; }, 300));
    EXPECT_TRUE(IsZoomed(h));
    glide.Reveal(h, true);
    EXPECT_TRUE(Until([&] { return !stage_veil::Is(h); }, 1000));
}

TEST(StageAsideTest, GivenUpItIsUnseenAtItsPlace)
{
    OtherApp app;
    const HWND h = app.window;
    ASSERT_TRUE(h);
    StageGlide glide(nullptr, 0);
    const RECT to{40, 40, 640, 480};
    glide.Aside(h, AsideOf(h), SIZE{400, 300}, to);
    ASSERT_TRUE(Until([&] { return glide.AsideFor(h) >= 0; }, 2000));
    glide.Land(h, true); // its frames do not come: its picture goes on
    ASSERT_TRUE(Until([&] { return glide.SizedFor(h) >= 0; }, 2000));
    EXPECT_TRUE(stage_veil::Is(h)) << "its picture is over it still";
    EXPECT_NEAR(FrameOf(h).left, to.left, 2);
    EXPECT_NEAR(FrameOf(h).bottom, to.bottom, 2);
    glide.Reveal(h, true);
    EXPECT_TRUE(Until([&] { return !stage_veil::Is(h); }, 1000));
}

TEST(StageAsideTest, MinimizedMeanwhileItComesBackWhereItBelongs)
{
    const Apps apps({{100, 100, 500, 400}});
    const HWND h = apps.windows[0];
    StageGlide glide(nullptr, 0);
    const RECT to{80, 70, 680, 470};
    glide.Aside(h, AsideOf(h), SIZE{400, 300}, to);
    ASSERT_TRUE(Until([&] { return glide.AsideFor(h) >= 0; }, 2000));
    ShowWindowAsync(h, SW_MINIMIZE);
    ASSERT_TRUE(Until([&] { return IsIconic(h) && !glide.Away(h); }, 2000));
    ASSERT_TRUE(Until([&] { return !stage_aside::Is(h); }, 1000));
    ShowWindowAsync(h, SW_RESTORE);
    ASSERT_TRUE(Until([&] { return !IsIconic(h) && std::abs(apps.Frame(0).left - to.left) <= 2; }, 2000)) << "not beside the screen";
    EXPECT_NEAR(apps.Frame(0).right, to.right, 2);
}

TEST(StageAsideTest, MaximizedMeanwhileItIsMaximized)
{
    const Apps apps({{100, 100, 500, 400}});
    const HWND h = apps.windows[0];
    StageGlide glide(nullptr, 0);
    const RECT to{80, 70, 680, 470};
    glide.Aside(h, AsideOf(h), SIZE{400, 300}, to);
    ASSERT_TRUE(Until([&] { return glide.AsideFor(h) >= 0; }, 2000));
    ShowWindowAsync(h, SW_MAXIMIZE);
    ASSERT_TRUE(Until([&] { return IsZoomed(h) && !glide.Away(h) && !stage_aside::Is(h); }, 2000));
    WINDOWPLACEMENT wp{sizeof(wp)};
    ASSERT_TRUE(Until([&] { return GetWindowPlacement(h, &wp) && std::abs(wp.rcNormalPosition.left - to.left) <= 12; }, 1000))
        << "and an ordinary window again, it is where it belongs";
    // An order to go beside the screens, given just before, can reach it after that: it is put right.
    ASSERT_TRUE(Until([&] { return IsZoomed(h) && apps.Frame(0).left <= 0 && apps.Frame(0).top <= 0 && apps.Frame(0).right > 1000; }, 1500)) << "seen";
    Pause(200);
    EXPECT_TRUE(IsZoomed(h));
    EXPECT_LE(apps.Frame(0).left, 0);
    ASSERT_TRUE(GetWindowPlacement(h, &wp));
    EXPECT_NEAR(wp.rcNormalPosition.left, to.left, 12);
    EXPECT_EQ(wp.showCmd, UINT(SW_SHOWMAXIMIZED));
}

TEST(StageAsideTest, LeftBesideTheScreenItIsFoundAgain)
{
    const Apps apps({{100, 100, 500, 400}});
    const HWND h = apps.windows[0];
    const RECT was = apps.Frame(0);
    RECT whole{};
    GetWindowRect(h, &whole);
    ASSERT_TRUE(stage_aside::Mark(h, whole)); // as WuYou left it, ending in that moment
    const StageAsidePlace place = AsideOf(h);
    SetWindowPos(h, nullptr, place.at.x, place.at.y, 300, 200, SWP_NOZORDER | SWP_NOACTIVATE);
    stage_aside::Sweep();
    ASSERT_TRUE(Until([&] { return std::abs(apps.Frame(0).left - was.left) <= 2 && std::abs(apps.Frame(0).right - was.right) <= 2; }, 1500));
    EXPECT_FALSE(stage_aside::Is(h));
}

TEST(StageAsideTest, AWindowThatIsClosedThereLeavesNothingBehind)
{
    StageGlide glide(nullptr, 0);
    HWND h = nullptr;
    {
        const Apps apps({{100, 100, 500, 400}});
        h = apps.windows[0];
        glide.Aside(h, AsideOf(h), SIZE{400, 300}, std::nullopt);
        ASSERT_TRUE(Until([&] { return glide.AsideFor(h) >= 0; }, 2000));
    }
    EXPECT_TRUE(Until([&] { return !glide.Away(h) && !glide.Any(); }, 1500));
}

TEST(StageAsideTest, EndingPutsAllBack)
{
    const Apps apps({{100, 100, 500, 400}});
    const HWND h = apps.windows[0];
    const RECT was = apps.Frame(0);
    {
        StageGlide glide(nullptr, 0);
        glide.Aside(h, AsideOf(h), SIZE{400, 300}, std::nullopt);
        ASSERT_TRUE(Until([&] { return glide.AsideFor(h) >= 0; }, 2000));
    }
    EXPECT_TRUE(Until([&] { return std::abs(apps.Frame(0).left - was.left) <= 2; }, 1500));
    EXPECT_FALSE(stage_aside::Is(h));
}
