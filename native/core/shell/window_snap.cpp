#include "shell/window_snap.h"

#include "log.h"
#include "settings.h"

#include <dwmapi.h>

#include <array>
#include <cwchar>
#include <string>

namespace wuyou::window_snap {

namespace {

struct Part {
    UINT get, set;
    const wchar_t* saved; // its name among the user's settings
};
constexpr Part kArranging{SPI_GETWINARRANGING, SPI_SETWINARRANGING, L"WindowArrangementActive"};
constexpr std::array kAtEdges{Part{SPI_GETDOCKMOVING, SPI_SETDOCKMOVING, L"DockMoving"}, Part{SPI_GETSNAPSIZING, SPI_SETSNAPSIZING, L"SnapSizing"}};
constexpr UINT kDragMs = 30;

bool g_off = false;
HWND g_dragged = nullptr;
UINT_PTR g_timer = 0;

std::wstring MarkPath() { return DataDirectory() + L"\\snap.txt"; }

bool Is(const Part& part)
{
    BOOL on = TRUE;
    return !SystemParametersInfoW(part.get, 0, &on, 0) || on;
}

// What the user has chosen in Windows' settings.
bool Saved(const Part& part)
{
    wchar_t text[8]{};
    DWORD size = sizeof(text);
    return RegGetValueW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", part.saved, RRF_RT_REG_SZ, nullptr, text, &size) != ERROR_SUCCESS ||
           wcscmp(text, L"0") != 0;
}

void Set(const Part& part, bool on)
{
    if (Is(part) == on)
        return;
    SystemParametersInfoW(part.set, on, nullptr, 0);
    if (Is(part) != on) // some versions take it the other way
        SystemParametersInfoW(part.set, 0, reinterpret_cast<void*>(INT_PTR(on)), 0);
}

bool MaximizedSeen()
{
    bool seen = false;
    EnumWindows(
        [](HWND h, LPARAM found) -> BOOL {
            DWORD cloaked = 0;
            if (!IsWindowVisible(h) || !IsZoomed(h) || IsIconic(h) ||
                (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked))
                return TRUE;
            *reinterpret_cast<bool*>(found) = true;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&seen));
    return seen;
}

void Back()
{
    Set(kArranging, true); // the others can be set only while it is on
    for (const Part& part : kAtEdges)
        Set(part, Saved(part));
    Set(kArranging, Saved(kArranging));
    DeleteFileW(MarkPath().c_str());
}

void CALLBACK OnDragTimer(HWND, UINT, UINT_PTR, DWORD) { Look(); }

void StopDrag()
{
    g_dragged = nullptr;
    if (g_timer)
        KillTimer(nullptr, g_timer);
    g_timer = 0;
}

} // namespace

void Hold(bool off)
{
    if (off == g_off)
        return;
    if (!off) {
        g_off = false;
        StopDrag();
        Back();
        Log(L"window snap: as the user has it again");
        return;
    }
    if (!WriteTextFile(MarkPath(), L"off")) { // nobody would know to put it back
        Log(L"window snap: left on, its mark cannot be written");
        return;
    }
    g_off = true;
    Set(kArranging, true);
    for (const Part& part : kAtEdges)
        Set(part, false);
    Look();
    Log(L"window snap: off while Stage Manager is on");
}

void Look()
{
    if (g_off)
        Set(kArranging, Saved(kArranging) && Allowed(g_dragged != nullptr, g_dragged && IsZoomed(g_dragged), !g_dragged && MaximizedSeen()));
}

void Drag(HWND window, bool start)
{
    StopDrag();
    if (!g_off)
        return;
    if (start) {
        g_dragged = window;
        g_timer = SetTimer(nullptr, 0, kDragMs, OnDragTimer);
    }
    Look();
}

void UndoLeftover()
{
    if (GetFileAttributesW(MarkPath().c_str()) == INVALID_FILE_ATTRIBUTES)
        return;
    Back();
    Log(L"window snap: was left off, as the user has it again");
}

} // namespace wuyou::window_snap
