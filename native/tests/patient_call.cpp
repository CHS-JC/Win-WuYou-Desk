#include "shell/own_app_bars.h"
#include "shell/patient_call.h"
#include "shell/shell_taskbar.h"
#include "ui/menu_bar_appbar.h"

#include <gtest/gtest.h>

#include <atomic>
#include <memory>

using namespace wuyou;

namespace {

constexpr UINT kFrame = WM_APP + 0x42, kOther = WM_APP + 0x43;
int g_frames = 0, g_others = 0;
HANDLE g_drawn = nullptr;

LRESULT CALLBACK Count(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == kFrame) {
        ++g_frames;
        SetEvent(g_drawn);
    }
    g_others += m == kOther;
    return DefWindowProcW(h, m, w, l);
}

// The flight is over with this frame.
LRESULT CALLBACK Ends(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == kFrame) {
        EXPECT_TRUE(PatientCallUnderWay());
        PatientFrames(nullptr, 0);
        EXPECT_TRUE(PatientCallUnderWay()) << "whether there are frames or not";
        EXPECT_FALSE(PatientCall(L"a test", [] {})) << "in the midst of another";
    }
    return DefWindowProcW(h, m, w, l);
}

HWND g_strip = nullptr;
int g_height = 1, g_within = 0, g_most = 0;

UINT_PTR AskForStrip(int height)
{
    APPBARDATA abd{sizeof(abd)};
    abd.hWnd = g_strip;
    abd.uEdge = ABE_TOP;
    abd.rc = {0, 0, GetSystemMetrics(SM_CXSCREEN), height};
    UINT_PTR out = 0;
    AnswerAppBar(ABM_SETPOS, abd, out);
    return out;
}

// A bar laid out anew while Windows is told of the last work area: another strip, please, each time.
LRESULT CALLBACK Asks(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == kFrame && PatientCallUnderWay() && g_within < g_most) {
        ++g_within;
        PostMessageW(h, kFrame, 0, 0);
        AskForStrip(++g_height);
        const AppBarsTogether together;
        AskForStrip(++g_height);
    }
    return DefWindowProcW(h, m, w, l);
}

LONG WorkTop()
{
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    return work.top;
}

void PumpUntilTop(LONG top, DWORD mostMs)
{
    for (const ULONGLONG end = GetTickCount64() + mostMs; WorkTop() != top && GetTickCount64() < end;) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&m);
    }
}

} // namespace

TEST(PatientCallTest, TheFramesGoOnWhileItWaitsAndAllElseKeepsItsTurn)
{
    const HWND window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    ASSERT_NE(window, nullptr);
    SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Count));
    g_frames = g_others = 0;
    const DWORD here = GetCurrentThreadId();
    g_drawn = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ASSERT_NE(g_drawn, nullptr);
    int drawn = 0;
    DWORD there = 0;
    LRESULT answered = -1;
    PatientFrames(window, kFrame);
    PatientCall(L"a test", [&] {
        there = GetCurrentThreadId();
        PostMessageW(window, kOther, 0, 0);
        for (int i = 0; i < 5; ++i) {
            PostMessageW(window, kFrame, 0, 0);
            drawn += WaitForSingleObject(g_drawn, 2000) == WAIT_OBJECT_0;
        }
        answered = SendMessageW(window, WM_GETTEXTLENGTH, 0, 0); // of another thread: answered, or this would never end
    });
    EXPECT_NE(there, here);
    EXPECT_EQ(drawn, 5) << "each while the call was still under way";
    EXPECT_EQ(g_frames, 5);
    EXPECT_EQ(g_others, 0) << "posted before the first of them: not its turn yet";
    EXPECT_EQ(answered, 0);
    EXPECT_FALSE(PatientCallUnderWay());
    MSG m;
    while (PeekMessageW(&m, window, 0, 0, PM_REMOVE))
        DispatchMessageW(&m);
    EXPECT_EQ(g_others, 1);

    PatientFrames(nullptr, 0); // nothing moves: on this thread
    PatientCall(L"a test", [&] { there = GetCurrentThreadId(); });
    EXPECT_EQ(there, here);
    DestroyWindow(window);
    CloseHandle(g_drawn);
}

// Explorer never answered, and WuYou stood still until Windows ended it: it goes on without the answer, and whatever is asked
// of others meanwhile gets its own.
TEST(PatientCallTest, NobodyIsWaitedForWithoutEnd)
{
    const HWND window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    ASSERT_NE(window, nullptr);
    PatientFrames(window, kFrame);
    const HANDLE back = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ASSERT_NE(back, nullptr);
    const auto came = std::make_shared<std::atomic<int>>(0);
    double from = ClockMs();
    EXPECT_FALSE(PatientCall(L"a test", [=] { WaitForSingleObject(back, 20000), ++*came; }, PatientTo::Explorer));
    EXPECT_LT(ClockMs() - from, kPatientMostMs[size_t(PatientTo::Explorer)] + 1000);
    EXPECT_FALSE(PatientCallUnderWay());
    from = ClockMs();
    EXPECT_FALSE(PatientCall(L"a test", [=] { *came += 100; }, PatientTo::Explorer));
    EXPECT_LT(ClockMs() - from, 200) << "not back yet: said at once";
    EXPECT_TRUE(PatientCall(L"a test", [=] { *came += 10; }, PatientTo::Windows));
    EXPECT_EQ(*came, 10);
    SetEvent(back);
    bool again = false;
    for (const double end = ClockMs() + 3000; !again && ClockMs() < end;) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, 0);
        again = PatientCall(L"a test", [=] { *came += 1000; }, PatientTo::Explorer);
    }
    EXPECT_TRUE(again);
    EXPECT_EQ(*came, 1011) << "the late one came too, the one refused never";
    bool within = true;
    EXPECT_TRUE(PatientCall(L"a test", [&within] { within = PatientCall(L"a test", [] {}); }));
    EXPECT_TRUE(within) << "from another thread: there, at once";
    CloseHandle(back);
    PatientFrames(nullptr, 0);
    DestroyWindow(window);
}

// Its frames ended while it waited, and messages it does not take lay in the queue: the wait told of those again and again and
// never of the call that was done. For good in 3.4.8, for 2 s with each question in 3.4.9.
TEST(PatientCallTest, TheEndIsSeenWithOtherMessagesWaiting)
{
    const HWND window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    ASSERT_NE(window, nullptr);
    SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Ends));
    PatientFrames(window, kFrame);
    const double from = ClockMs();
    EXPECT_TRUE(PatientCall(L"a test", [=] {
        PostMessageW(window, kFrame, 0, 0); // the last of them
        for (int i = 0; i < 20; ++i) {
            PostMessageW(window, kOther, 0, 0);
            WaitForSingleObject(GetCurrentThread(), 5);
        }
    }));
    EXPECT_LT(ClockMs() - from, 1000);
    EXPECT_FALSE(PatientCallUnderWay());
    PatientFrames(nullptr, 0);
    DestroyWindow(window);
}

// Two windows moved while Windows was told of a new work area, and the bar asked for its strip again right then: WuYou locked
// itself out and crashed. And however often it is asked for, the last of it counts.
TEST(PatientCallTest, StripsThatAskInTurnComeToRest)
{
    AppBarCalm calm;
    int looked = 0;
    for (int ms = 0; ms < 1000; ms += 10)
        looked += calm.Now(5000 + ms);
    EXPECT_EQ(looked, AppBarCalm::kMost) << "word of it a hundred times a second";
    EXPECT_TRUE(calm.Now(6200)) << "and a while later as ever";
}

TEST(PatientCallTest, TheLogSaysWhatHeldTheFrames)
{
    const double from = ClockMs();
    NoteHeld(0x1234, 5);
    NoteHeld(0x4321, 30);
    NoteHeld(0x1111, 0.1);
    NoteCalled(ClockMs(), false, ClockMs(), 0);
    const std::wstring said = HeldSince(from);
    EXPECT_NE(said.find(L"2 messages held it for 35 ms, 0x4321 for 30"), std::wstring::npos);
    EXPECT_NE(said.find(L"without a tick"), std::wstring::npos);
    EXPECT_NE(HeldSince(ClockMs() + 1000).find(L"0 messages"), std::wstring::npos);
}

TEST(PatientCallTest, AStripAskedForWhileAnotherIsLaidOut)
{
    const HWND window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    ASSERT_NE(window, nullptr);
    SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Asks));
    g_strip = window;
    HoldAppBars(window);
    PatientFrames(window, kFrame);
    APPBARDATA abd{sizeof(abd)};
    abd.hWnd = window;
    UINT_PTR out = 0;
    EXPECT_TRUE(AnswerAppBar(ABM_NEW, abd, out) && out);
    for (const int most : {1, 3, 12}) {
        g_most = most;
        g_within = 0;
        for (int i = 0; i < 200 && g_within < 1; ++i) { // Windows may be done before the first frame
            g_height = most * 10 + i % 2;
            PostMessageW(window, kFrame, 0, 0);
            EXPECT_TRUE(AskForStrip(g_height));
        }
        EXPECT_GE(g_within, 1) << "none came in between: nothing tried";
        PumpUntilTop(g_height, 3000);
        EXPECT_EQ(WorkTop(), g_height) << g_within << " of " << most;
    }
    PatientFrames(nullptr, 0);
    ReleaseAppBars(true);
    MONITORINFO mi{sizeof(mi)};
    EXPECT_TRUE(GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi));
    EXPECT_EQ(mi.rcWork.top, mi.rcMonitor.top) << "all given back";
    DestroyWindow(window);
}
