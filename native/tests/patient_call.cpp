#include "shell/own_app_bars.h"
#include "shell/patient_call.h"
#include "shell/shell_taskbar.h"

#include <gtest/gtest.h>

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

int g_events = 0, g_underWay = 0;

void CALLBACK OnEvent(HWINEVENTHOOK hook, DWORD event, HWND window, LONG object, LONG child, DWORD thread, DWORD time)
{
    if (HoldWinEvent(OnEvent, hook, event, window, object, child, thread, time))
        return;
    ++g_events;
    g_underWay += PatientCallUnderWay();
}

HWND g_strip = nullptr;
int g_height = 1, g_within = 0;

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

// A bar laid out anew in the middle of it: another strip, please.
LRESULT CALLBACK AskAgain(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == kFrame && PatientCallUnderWay()) {
        ++g_within;
        AskForStrip(++g_height);
        const AppBarsTogether together;
        AskForStrip(++g_height);
    }
    return DefWindowProcW(h, m, w, l);
}

void Pump(int& until, int count, DWORD mostMs)
{
    for (const ULONGLONG end = GetTickCount64() + mostMs; until < count && GetTickCount64() < end;) {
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
    EXPECT_TRUE(PatientCall(L"a test", [&] {
        there = GetCurrentThreadId();
        PostMessageW(window, kOther, 0, 0);
        for (int i = 0; i < 5; ++i) {
            PostMessageW(window, kFrame, 0, 0);
            drawn += WaitForSingleObject(g_drawn, 2000) == WAIT_OBJECT_0;
        }
        answered = SendMessageW(window, WM_GETTEXTLENGTH, 0, 0); // of another thread: answered, or this would never end
    }));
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

// Two windows moved while Windows laid the strips at the screen's edges out anew, and what they said about it asked for the
// strips again: WuYou locked itself out and crashed.
TEST(PatientCallTest, WhatWindowsSayMeanwhileComesAfterwards)
{
    const HWND window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    ASSERT_NE(window, nullptr);
    g_events = g_underWay = 0;
    PatientFrames(window, kFrame);
    const HWINEVENTHOOK hook =
        SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr, OnEvent, GetCurrentProcessId(), 0, WINEVENT_OUTOFCONTEXT);
    ASSERT_NE(hook, nullptr);
    PatientCall(L"a test", [&] {
        for (LONG i = 0; i < 20; ++i)
            NotifyWinEvent(EVENT_OBJECT_LOCATIONCHANGE, window, OBJID_WINDOW, i % 2); // two of them, ten times each
        WaitForSingleObject(GetCurrentThread(), 200);
    });
    EXPECT_EQ(g_events, 0);
    Pump(g_events, 2, 3000);
    EXPECT_EQ(g_events, 2) << "both, and each once";
    EXPECT_EQ(g_underWay, 0);
    NotifyWinEvent(EVENT_OBJECT_LOCATIONCHANGE, window, OBJID_WINDOW, 0);
    Pump(g_events, 3, 3000);
    EXPECT_EQ(g_events, 3) << "and as ever from then on";
    UnhookWinEvent(hook);
    PatientFrames(nullptr, 0);
    DestroyWindow(window);
}

TEST(PatientCallTest, OneThatNeverComesBackIsGivenUp)
{
    const HWND window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    ASSERT_NE(window, nullptr);
    PatientFrames(window, kFrame);
    const std::shared_ptr<void> go(CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle), gone(CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle);
    const ULONGLONG from = GetTickCount64();
    EXPECT_FALSE(PatientCall(L"a test", [go, gone] {
        WaitForSingleObject(go.get(), 20000);
        SetEvent(gone.get());
    }));
    EXPECT_LT(GetTickCount64() - from, 10000u);
    EXPECT_FALSE(PatientCallUnderWay());
    bool ran = false;
    EXPECT_FALSE(PatientCall(L"a test", [&] { ran = true; })) << "not while the first still waits";
    EXPECT_FALSE(ran);
    SetEvent(go.get());
    WaitForSingleObject(gone.get(), 5000);
    bool again = false;
    for (int i = 0; i < 200 && !again; ++i) // it is free a moment after
        again = PatientCall(L"a test", [&] { ran = true; }) || WaitForSingleObject(GetCurrentThread(), 10) == WAIT_OBJECT_0;
    EXPECT_TRUE(again && ran);
    PatientFrames(nullptr, 0);
    DestroyWindow(window);
}

TEST(PatientCallTest, AStripAskedForWhileAnotherIsLaidOut)
{
    const HWND window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    ASSERT_NE(window, nullptr);
    SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&AskAgain));
    g_strip = window;
    g_height = 1;
    g_within = 0;
    HoldAppBars(window);
    PatientFrames(window, kFrame);
    APPBARDATA abd{sizeof(abd)};
    abd.hWnd = window;
    UINT_PTR out = 0;
    EXPECT_TRUE(AnswerAppBar(ABM_NEW, abd, out) && out);
    for (int i = 0; i < 100 && g_within < 3; ++i) {
        PostMessageW(window, kFrame, 0, 0);
        EXPECT_TRUE(AskForStrip(i % 2 ? 1 : 2));
    }
    EXPECT_GE(g_within, 1) << "none came in between: nothing tried";
    PatientFrames(nullptr, 0);
    MONITORINFO mi{sizeof(mi)};
    AskForStrip(2);
    ReleaseAppBars(true);
    EXPECT_TRUE(GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi));
    EXPECT_EQ(mi.rcWork.top, mi.rcMonitor.top) << "all given back";
    DestroyWindow(window);
}
