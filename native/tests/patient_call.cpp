#include "shell/patient_call.h"

#include <gtest/gtest.h>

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
