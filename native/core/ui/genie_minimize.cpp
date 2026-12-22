#include "ui/genie_minimize.h"

#include "clock.h"
#include "log.h"
#include "screen_state.h"
#include "shell/keyboard_hook.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace atrium {

namespace {

constexpr UINT WM_GENIE_PICTURE = WM_APP + 0x5E;
constexpr UINT WM_GENIE_RESTORE = WM_APP + 0x5F;
constexpr UINT WM_GENIE_PRESS = WM_APP + 0x62, WM_GENIE_RELEASE = WM_APP + 0x63; // from the left-button gate (hook thread)
// ... a release in the zone whose press came before the gate moved there (the press brought the window to the front)
constexpr UINT WM_GENIE_LATE_RELEASE = WM_APP + 0x64;
constexpr UINT WM_GENIE_KEY = WM_APP + 0x65; // wParam: the window Win+Down (lParam 0) or Win+M (1) was pressed on (hook thread)
constexpr ULONGLONG kFrontFreshMs = 5000; // the picture of the window in front is taken again this much later, if it was used since
constexpr ULONGLONG kJustFrontMs = 600; // a window that goes down is told of a little late: another may be in front by then
constexpr UINT_PTR kWatchTimer = 0x4751, kIdleTimer = 0x4752, kFreshTimer = 0x4753, kStateTimer = 0x4754, kHwIdleTimer = 0x4755, kDeferTimer = 0x4756,
                   kForwardTimer = 0x4757, kAllDownTimer = 0x4758;
constexpr UINT kAllDownMs = 1200; // Win+M: Windows' own animation of the window in front stays off this long
constexpr UINT kWatchMs = 300, kNearWatchMs = 50, kStateMs = 16, kFreshMs = 180, kIdleMs = 4000;
// drawn: a window just in front may still be repainting; near: a picture's age at the buttons, band: around them
constexpr ULONGLONG kDrawnMs = 350, kNearMs = 1000, kBandMs = 4000, kReprobeMs = 2000;
constexpr unsigned kMaxBackoff = 5; // a picture that will not come is asked for again after 350 ms, 700 ms ... 11 s
constexpr DWORD kGateWaitMs = 150; // the longest a release waits for the cover (Windows' limit for the hook is 300 ms or more)
// A covered window still up this long after its flight began did not go down. An app acting on its button a
// while after the click (one whose title bar is its own, as File Explorer's, busy) has time to.
constexpr double kGateGraceMs = 650;
constexpr double kDeferredCoverMs = 45; // a release waits this long for the picture asked for at its press, then the one at hand covers
constexpr double kDeferredLateMs = 75;  // later than this, the cover would not show before the gate lets the release go
constexpr double kRiseLingerMs = 450; // the bar stays up this long after a window has landed in it (or come out)
constexpr double kDrawnProbeMs = 40; // a restored window still blank is looked at again this much later
constexpr double kPourSettleMs = 100; // the icon stays raised this long past the flight (a covered window waits for its app first)
constexpr double kHoldMs = 90;
constexpr int kRows = 64, kBoundsPadPx = 8;
constexpr float kStandInPx = 960, kSharpStandInPx = 2560; // a stand-in picture is drawn at most this many px across
// Pictures of windows not in front stay, for their caption-button minimize (and their way back out of the icon).
constexpr size_t kPictureBudget = 128ULL * 1024 * 1024, kSharpPictureBudget = 384ULL * 1024 * 1024;
// A picture stays of every open window, not only of the one in front: any of them can go down or come back
// without being in front (its minimize button clicked from behind, Win+M, the keyboard, the app itself).
// Those not in front are kept at most this many px either way (the one in front, at the screen's); sharp, whole.
constexpr int kBackPictureMax = 2560;
constexpr ULONGLONG kBackScanMs = 2000; // open windows with no picture of them are looked for this often, one picture each time
constexpr wchar_t kOverlayClass[] = L"AtriumGenieOverlay";

GenieMinimize* g_genie = nullptr; // the one effect, for its hook

void CALLBACK OnMinimizeStart(HWINEVENTHOOK, DWORD event, HWND h, LONG object, LONG, DWORD, DWORD)
{
    if (object != OBJID_WINDOW || !g_genie)
        return;
    if (event == EVENT_SYSTEM_MINIMIZESTART)
        g_genie->Minimizing(h);
    else if (event == EVENT_SYSTEM_MINIMIZEEND)
        g_genie->CameUp(h);
}

void CALLBACK OnForeground(HWINEVENTHOOK, DWORD, HWND, LONG object, LONG, DWORD, DWORD)
{
    if (object == OBJID_WINDOW && g_genie)
        g_genie->Foreground();
}

bool QueryTransitionsDisabled(HWND h, BOOL& disabled)
{
    disabled = FALSE;
    return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_TRANSITIONS_FORCEDISABLED, &disabled, sizeof(disabled)));
}

void SetTransitionsDisabled(HWND h, bool disabled)
{
    const BOOL off = disabled ? TRUE : FALSE;
    DwmSetWindowAttribute(h, DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof(off));
}

// Snapped to a half or a quarter of the screen: Win+Down moves it on there, it does not minimize it.
bool IsSnapped(HWND h)
{
    using Fn = BOOL(WINAPI*)(HWND);
    static const Fn arranged = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "IsWindowArranged")));
    return arranged && arranged(h);
}

// The user pressed a key or the mouse since `tick`.
bool UsedSince(ULONGLONG tick)
{
    LASTINPUTINFO last{sizeof(last)};
    if (!GetLastInputInfo(&last))
        return true;
    const DWORD idle = GetTickCount() - last.dwTime;
    return GetTickCount64() - idle > tick;
}

bool IsWindowCloaked(HWND h)
{
    BOOL cloaked = FALSE;
    return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != FALSE;
}

bool SameProcessKey(const WindowSnapshotKey& a, const WindowSnapshotKey& b)
{
    return a.pid == b.pid && a.creationTime.dwLowDateTime == b.creationTime.dwLowDateTime && a.creationTime.dwHighDateTime == b.creationTime.dwHighDateTime;
}

RECT Frame(HWND h)
{
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))))
        GetWindowRect(h, &r);
    return r;
}

RECT MonitorRect(const RECT& r)
{
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi);
    return mi.rcMonitor;
}

template<class FlightRange> RECT CollectFlightBounds(const FlightRange& flights, const RECT& fallback)
{
    std::vector<RECT> rects;
    rects.reserve(flights.size() * 2);
    for (const auto& g : flights) {
        rects.push_back(g.from);
        // Room round the icon: the bar draws it risen, bouncing or magnified under the pointer, and the
        // flight pours into it where it is drawn (GenieRenderer::FlightTarget).
        const LONG room = std::max(g.to.right - g.to.left, g.to.bottom - g.to.top);
        rects.push_back(RECT{g.to.left - room, g.to.top - room, g.to.right + room, g.to.bottom + room});
    }
    if (rects.empty()) {
        if (IsRectEmpty(&fallback))
            return {};
        const RECT tight = ComputeTightFlightBounds(std::span<const RECT>(&fallback, 1), MonitorRect(fallback), kBoundsPadPx);
        return IsRectEmpty(&tight) ? MonitorRect(fallback) : tight;
    }
    RECT clampBounds{};
    for (const RECT& r : rects) {
        const RECT m = MonitorRect(r);
        if (IsRectEmpty(&clampBounds))
            clampBounds = m;
        else
            UnionRect(&clampBounds, &clampBounds, &m);
    }
    const RECT tight = ComputeTightFlightBounds(rects, clampBounds, kBoundsPadPx);
    return IsRectEmpty(&tight) ? MonitorRect(rects.front()) : tight;
}

// The large picture at the window's monitor resolution (1:1 for a 4K window), never below the old 1600 px;
// sharp, 1:1 up to an 8K screen.
int LargePictureMax(HWND h, bool sharp)
{
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi))
        return 1600;
    const LONG side = std::max(mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top);
    return std::clamp(int(side), 1600, sharp ? 7680 : 3840);
}

bool CaptionButton(int hit) { return hit == HTMINBUTTON || hit == HTMAXBUTTON || hit == HTCLOSE; }

int AskHit(HWND window, POINT pt)
{
    DWORD_PTR hit = HTNOWHERE;
    if (!SendMessageTimeoutW(window, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y), SMTO_ABORTIFHUNG, 25, &hit))
        return HTNOWHERE;
    return int(static_cast<LRESULT>(hit));
}

// What `window` says is at `pt` (screen px): HTMINBUTTON for its minimize button, as Windows draws it and as
// browsers, UWP and WinUI apps draw theirs; HTCLIENT where an app draws its own. Never more than a moment.
// Where it names no caption button, the window of its own at the point is asked too: a title bar that is a
// window of its own over the frame (WinUI's, as in File Explorer) answers for its buttons there.
int CaptionHit(HWND window, POINT pt)
{
    const int hit = AskHit(window, pt);
    if (CaptionButton(hit))
        return hit;
    const HWND under = WindowFromPoint(pt);
    if (!under || under == window || GetAncestor(under, GA_ROOTOWNER) != window)
        return hit;
    const int inner = AskHit(under, pt);
    return CaptionButton(inner) ? inner : hit;
}

// A press or release on the window itself, or on a window of its own over it (a title bar of its own): one on
// another window over it there (a notification card) is not its button's.
bool PressedOn(HWND window, POINT pt)
{
    const HWND under = WindowFromPoint(pt);
    return window && under && GetAncestor(under, GA_ROOTOWNER) == window;
}

bool SameSize(const RECT& a, const RECT& b);

// `pt` (screen px) inside `button`, a caption button given in px from the top right of `probed`, the frame it
// was found at: the window `frame` now, of the same size (moved since: the button with it).
bool InButton(const RECT& button, const RECT& probed, const RECT& frame, POINT pt)
{
    if (IsRectEmpty(&button) || !SameSize(probed, frame))
        return false;
    const LONG x = pt.x - frame.right, y = pt.y - frame.top;
    return x >= button.left && x < button.right && y >= button.top && y < button.bottom;
}

bool SameSize(const RECT& a, const RECT& b)
{
    return std::abs((a.right - a.left) - (b.right - b.left)) <= 2 && std::abs((a.bottom - a.top) - (b.bottom - b.top)) <= 2;
}

// A window covering its whole monitor (fullscreen video, presentations): no layer is laid over it ahead of time.
// A maximized window is not one of them: with Windows' taskbar hidden it covers its monitor too, and the
// windows people minimize most (an editor, a browser) are maximized; unprepared, their first frame came late.
bool FullscreenLike(HWND window, const RECT& frame)
{
    const RECT m = MonitorRect(frame);
    return !IsZoomed(window) && frame.left <= m.left && frame.top <= m.top && frame.right >= m.right && frame.bottom >= m.bottom;
}

// An app's own window that can go down: no minimize box asked for, as apps drawing their own title bar
// (WeChat, WeCom) minimize from their own button; the genie pours only on an actual minimize anyway.
bool AppsDark()
{
    DWORD light = 1, size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr,
                 &light, &size);
    return light == 0;
}

// Where a minimized window comes back to, screen px, as its picture would show it: its restored place less
// the resize borders it does not draw, or its monitor's work area if it comes back maximized. (Its placement
// is in workspace coordinates: off by the work area's corner where a bar sits at the top or left.)
RECT ComebackFrame(HWND h, bool& maximized)
{
    WINDOWPLACEMENT wp{sizeof(wp)};
    maximized = false;
    if (!GetWindowPlacement(h, &wp))
        return RECT{};
    RECT r = wp.rcNormalPosition;
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi))
        return r;
    if (!(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
        OffsetRect(&r, mi.rcWork.left - mi.rcMonitor.left, mi.rcWork.top - mi.rcMonitor.top);
    if (wp.flags & WPF_RESTORETOMAXIMIZED) {
        maximized = true;
        return mi.rcWork;
    }
    if (GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME) {
        const UINT dpi = GetDpiForWindow(h);
        const int b = GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi) - 1;
        if (r.right - r.left > 4 * b && r.bottom - r.top > 4 * b) {
            r.left += b;
            r.right -= b;
            r.bottom -= b;
        }
    }
    return r;
}

// A stand-in for a window with no picture of it: a plain panel `frame`'s shape with `icon` in the middle,
// drawn at most kStandInPx across (the GPU stretches it to the frame).
std::shared_ptr<const WindowPicture> StandInPicture(const RECT& frame, const IconImage& icon, float corner, float g)
{
    const int fw = frame.right - frame.left, fh = frame.bottom - frame.top;
    if (fw < 16 || fh < 16)
        return nullptr;
    const int w = std::max(8, int(std::lround(fw * g))), h = std::max(8, int(std::lround(fh * g)));
    const uint8_t tone = AppsDark() ? 0x20 : 0xF3;
    std::vector<uint8_t> px(size_t(w) * h * 4);
    for (size_t i = 0; i < size_t(w) * h; ++i) {
        px[i * 4] = px[i * 4 + 1] = px[i * 4 + 2] = tone;
        px[i * 4 + 3] = 255;
    }
    if (const uint8_t* src = icon.Data(); src && icon.ByteSize() >= size_t(icon.width) * icon.height * 4) {
        const int ox = (w - icon.width) / 2, oy = (h - icon.height) / 2;
        for (int y = std::max(0, -oy); y < icon.height && oy + y < h; ++y)
            for (int x = std::max(0, -ox); x < icon.width && ox + x < w; ++x) {
                const uint8_t* sp = &src[(size_t(y) * icon.width + x) * 4]; // premultiplied
                uint8_t* d = &px[(size_t(oy + y) * w + ox + x) * 4];
                const int inv = 255 - sp[3];
                for (int c = 0; c < 3; ++c)
                    d[c] = uint8_t(std::min(255, sp[c] + d[c] * inv / 255));
            }
    }
    WindowPicture picture = BuildWindowPictureFromBgra(px.data(), w, h, w * 4, w, h, corner, false);
    if (!picture.ok)
        return nullptr;
    return std::make_shared<const WindowPicture>(std::move(picture));
}

bool Minimizable(HWND h)
{
    const LONG_PTR style = GetWindowLongPtrW(h, GWL_STYLE);
    const LONG_PTR exStyle = GetWindowLongPtrW(h, GWL_EXSTYLE);
    return h && IsWindowVisible(h) && !IsIconic(h) && (style & WS_CAPTION) == WS_CAPTION && !(exStyle & WS_EX_TOOLWINDOW) && !GetWindow(h, GW_OWNER);
}

void PaintGenieSoftwareFlight(Canvas& c, const RECT& origin, const std::wstring& key, const WindowPicture& pic, const RECT& from, const RECT& to, float t,
                              float alpha, int rows, std::optional<GenieDirection> dock)
{
    const float opacity = (1 - GenieSmoothStep(0.86f, 1.f, t)) * alpha;
    if (opacity <= 0.002f)
        return;
    GenieMeshInput in;
    in.fromRect = from;
    in.toRect = to;
    in.direction = GenieDirectionToward(from, to, dock);
    in.inferDirection = false;
    const detail::GenieRowSlices s = detail::ComputeGenieRows(in, t, rows);
    if (!s.valid)
        return;
    const float pw = float(pic.width), ph = float(pic.height), pad = float(kPicturePad), invS = 1.f / c.scale;
    const float ox = float(s.vertical ? origin.left : origin.top), oy = float(s.vertical ? origin.top : origin.left);
    const float hair = 0.5f * c.scale;
    // Rows end at the icon's far edge (ComputeGenieRows); those through the icon lie close together, so rows
    // too thin to draw are drawn together with the next.
    for (int i = 0, j = 0; i < rows; i = j) {
        j = i + 1;
        while (j < rows && s.a[static_cast<size_t>(j)] - s.a[static_cast<size_t>(i)] < 0.55f * c.scale)
            ++j;
        const auto i0 = static_cast<size_t>(i), i1 = static_cast<size_t>(j);
        const float p0 = s.a[i0];
        const float p1 = s.a[i1] + (j < rows ? hair : 0.f);
        if (p1 - p0 < 0.05f * c.scale)
            continue;
        const float lo0 = (s.lo[i0] - ox) * invS, hi0 = (s.hi[i0] - ox) * invS;
        const float lo1 = (s.lo[i1] - ox) * invS, hi1 = (s.hi[i1] - ox) * invS;
        const float y0 = (s.sign * p0 - oy) * invS, y1 = (s.sign * p1 - oy) * invS;
        const float v0 = s.v[i0], v1 = s.v[i1];
        const float s0 = s.sign > 0 ? v0 : 1 - v1, s1 = s.sign > 0 ? v1 : 1 - v0;
        std::array<D2D1_POINT_2F, 4> quad{};
        D2D1_RECT_F src{};
        if (s.vertical) {
            quad = s.sign > 0 ? std::array{D2D1::Point2F(lo0, y0), D2D1::Point2F(hi0, y0), D2D1::Point2F(hi1, y1), D2D1::Point2F(lo1, y1)} :
                                std::array{D2D1::Point2F(lo1, y1), D2D1::Point2F(hi1, y1), D2D1::Point2F(hi0, y0), D2D1::Point2F(lo0, y0)};
            src = D2D1::RectF(pad, pad + s0 * ph, pad + pw, pad + s1 * ph);
        } else {
            quad = s.sign > 0 ? std::array{D2D1::Point2F(y0, lo0), D2D1::Point2F(y1, lo1), D2D1::Point2F(y1, hi1), D2D1::Point2F(y0, hi0)} :
                                std::array{D2D1::Point2F(y1, lo1), D2D1::Point2F(y0, lo0), D2D1::Point2F(y0, hi0), D2D1::Point2F(y1, hi1)};
            src = D2D1::RectF(pad + s0 * pw, pad, pad + s1 * pw, pad + ph);
        }
        c.ImageQuad(key, pic.image, src, quad, opacity);
    }
}

} // namespace

LRESULT CALLBACK GenieMinimize::OverlayProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<GenieMinimize*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self)
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    if (msg == WM_NCHITTEST)
        return HTTRANSPARENT;
    if (msg == WM_GENIE_FRAME_PRESENTED) {
        const auto packed = static_cast<uint64_t>(lParam);
        self->OnHardwareFramePresented(static_cast<uint64_t>(wParam), packed >> 1, (packed & 1ULL) != 0);
        return 0;
    }
    if (msg == WM_GENIE_DEVICE_LOST) {
        self->OnHardwareDeviceLost(static_cast<uint64_t>(wParam));
        return 0;
    }
    if (msg == WM_TIMER && wParam == kStateTimer) {
        self->TickHardwareFlights(ClockMs());
        return 0;
    }
    if (msg == WM_TIMER && wParam == kHwIdleTimer) {
        KillTimer(hwnd, kHwIdleTimer);
        if (self->hwFlights_.empty()) {
            ShowWindow(hwnd, SW_HIDE);
            if (self->hardwareHost_)
                self->hardwareHost_->ClearGenieFlights();
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

GenieMinimize::GenieMinimize(HINSTANCE instance, std::function<std::optional<RECT>(HWND)> target, std::function<bool(HWND)> skip)
    : instance_(instance),
      surface_(instance, L"Atrium Genie", false, 0, false, true),
      snapshots_(surface_.Hwnd(), WM_GENIE_PICTURE),
      target_(std::move(target)),
      skip_(std::move(skip))
{
    pictureCache_.SetMaxBytes(kPictureBudget);
    surface_.SetGlassless(true);
    surface_.SetRegionNone(); // over everything and out of the way until something pours
    surface_.paint = [this](Canvas& c) { Paint(c); };
    surface_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT&) {
        if (m == WM_TIMER && w == kWatchTimer) {
            Watch();
        } else if (m == WM_GENIE_PRESS) {
            OnPress(POINT{GET_X_LPARAM(l), GET_Y_LPARAM(l)});
        } else if (m == WM_GENIE_RELEASE || m == WM_GENIE_LATE_RELEASE) {
            OnRelease(uint32_t(w), POINT{GET_X_LPARAM(l), GET_Y_LPARAM(l)}, m == WM_GENIE_LATE_RELEASE);
        } else if (m == WM_GENIE_KEY && l == 1) {
            EndAllDown();
            Quiet(allDown_ = reinterpret_cast<HWND>(w), true); // it pours from its picture: nothing of Windows' beneath
            SetTimer(surface_.Hwnd(), kAllDownTimer, kAllDownMs, nullptr);
        } else if (m == WM_TIMER && w == kAllDownTimer) {
            EndAllDown();
        } else if (m == WM_GENIE_KEY) {
            const HWND window = reinterpret_cast<HWND>(w);
            const auto minimize = [window] { PostMessageW(window, WM_SYSCOMMAND, SC_MINIMIZE, 0); };
            if (!Minimize(window, minimize))
                minimize();
        } else if (m == WM_TIMER && w == kIdleTimer) {
            KillTimer(surface_.Hwnd(), kIdleTimer);
            if (flights_.empty())
                surface_.Hide(false);
        } else if (m == WM_TIMER && w == kFreshTimer) {
            RunPending();
        } else if (m == WM_TIMER && w == kForwardTimer) {
            RunForward(); // its fresh picture did not come in time: the one at hand, if any
        } else if (m == WM_TIMER && w == kDeferTimer) {
            RunDeferredCover(); // the picture asked for at the press did not come in time: the one at hand
        } else if (m == WM_GENIE_RESTORE) {
            RunRestores();
        } else if (m == WM_GENIE_PICTURE) {
            for (WindowSnapshots::Result& r : snapshots_.Take()) {
                if (r.shrinkGen != 0) { // a picture of a window not in front, made smaller (KeepSmaller)
                    const auto meta = pictureMeta_.find(r.window);
                    if (sharp_ || meta == pictureMeta_.end() || meta->second.shrinkGen != r.shrinkGen || meta->second.shrunkFrom != meta->second.pictureId ||
                        !r.large.ok)
                        continue; // sharp since it was asked for: kept whole
                    if (r.window == front_ || InFlight(r.window)) { // in front again, or on its way: whole; looked at again later
                        meta->second.shrunkFrom = 0;
                        continue;
                    }
                    const WindowPictureCache::Entry* e = pictureCache_.Find(r.window, meta->second.key.pid, meta->second.key.creationTime);
                    if (!e)
                        continue;
                    const WindowSnapshotKey key = e->key;
                    const RECT frame = e->frame;
                    if (pictureCache_.Put(key, frame, std::make_shared<const WindowPicture>(std::move(r.large))))
                        meta->second.shrunkFrom = meta->second.pictureId = ++nextPictureId_;
                    continue;
                }
                for (HardwareFlight& hf : hwFlights_)
                    if (hf.probing && hf.window == r.window) { // a restored window looked at: drawn yet, or blank
                        hf.probing = false;
                        hf.drawn = r.picture.ok;
                        hf.probeAtMs = ClockMs() + kDrawnProbeMs;
                    }
                if (!r.large.ok || !pictureMeta_.contains(r.window) || r.key.pid == 0)
                    continue;
                WindowSnapshotKey key{};
                if (!QueryWindowSnapshotKey(r.window, ++nextPictureGen_, key) || !SnapshotMatchesLiveIdentity(r.key, key))
                    continue;
                PictureMeta& meta = EnsureProcessMeta(r.window, key);
                const RECT frame = IsIconic(r.window) ? meta.frame : Frame(r.window);
                if (pictureCache_.Put(key, frame, std::make_shared<const WindowPicture>(std::move(r.large)))) {
                    meta.frame = frame;
                    meta.pictureId = ++nextPictureId_;
                    meta.tries = 0;
                }
                if (r.window == deferred_.window)
                    RunDeferredCover();
                else if (r.window == pending_)
                    RunPending();
                else if (r.window == forward_)
                    RunForward();
                else if (r.window == front_)
                    Watch(); // ready now (primed, held), not on the next watch: a minimize in between would go without it
            }
        } else {
            return false;
        }
        return true;
    };
}

GenieMinimize::~GenieMinimize()
{
    SetHardwareHost(nullptr);
    SetEnabled(false);
    Shutdown();
    DestroyOverlayWindow();
}

void GenieMinimize::EnsureOverlayWindow()
{
    if (hwOverlay_)
        return;
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.hInstance = instance_;
        wc.lpfnWndProc = &GenieMinimize::OverlayProc;
        wc.lpszClassName = kOverlayClass;
        RegisterClassExW(&wc);
        registered = true;
    }
    hwOverlay_ = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_NOREDIRECTIONBITMAP | WS_EX_TRANSPARENT | WS_EX_LAYERED,
                                 kOverlayClass, L"Atrium Genie Overlay", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance_, nullptr);
    if (hwOverlay_) {
        SetLayeredWindowAttributes(hwOverlay_, 0, 255, LWA_ALPHA);
        SetWindowLongPtrW(hwOverlay_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    }
}

void GenieMinimize::DestroyOverlayWindow()
{
    if (!hwOverlay_)
        return;
    SetWindowLongPtrW(hwOverlay_, GWLP_USERDATA, 0);
    DestroyWindow(hwOverlay_);
    hwOverlay_ = nullptr;
}

void GenieMinimize::SetHardwareHost(GenieHost* host)
{
    if (host == hardwareHost_)
        return;
    if (hardwareHost_) {
        ++hardwareEpoch_;
        CancelHardwareFlights();
        hardwareHost_->SetGenieOverlay(nullptr, 0);
    }
    hardwareHost_ = host;
    if (hardwareHost_) {
        surface_.SetRegionNone();
        surface_.Hide(false);
        EnsureOverlayWindow();
        ++hardwareEpoch_;
        hardwareHost_->SetGenieOverlay(hwOverlay_, hardwareEpoch_);
    }
}

GenieMinimize::PictureMeta& GenieMinimize::EnsureProcessMeta(HWND window, const WindowSnapshotKey& key)
{
    PictureMeta& meta = pictureMeta_[window];
    if (meta.key.pid != 0 && key.pid != 0 && !SameProcessKey(meta.key, key)) {
        pictureCache_.Erase(window);
        meta = PictureMeta{};
    }
    if (key.pid != 0)
        meta.key = key;
    return meta;
}

std::vector<std::function<void()>> GenieMinimize::DrainHardwareFlights()
{
    if (hwOverlay_) {
        KillTimer(hwOverlay_, kStateTimer);
        KillTimer(hwOverlay_, kHwIdleTimer);
        ShowWindow(hwOverlay_, SW_HIDE);
    }
    std::vector<std::function<void()>> pendingCallbacks = stateMachine_.DrainOnShutdown([](HWND h) { return IsWindow(h) != FALSE; });
    for (HardwareFlight& f : hwFlights_) {
        if ((!f.isRestore || f.turned) && f.window == held_)
            Release(f.window);
        if (f.restoreTransitions) {
            f.restoreTransitions = false;
            ReleaseTransitions(f.window, !(skip_ && skip_(f.window)));
        }
    }
    hwFlights_.clear();
    if (hardwareHost_)
        hardwareHost_->ClearGenieFlights();
    return pendingCallbacks;
}

void GenieMinimize::Shutdown()
{
    if (g_genie == this)
        g_genie = nullptr;
    if (hook_)
        UnhookWinEvent(hook_);
    if (fgHook_)
        UnhookWinEvent(fgHook_);
    hook_ = fgHook_ = nullptr;
    keyWindow_ = nullptr;
    if (keyToken_)
        KeyboardHook::Instance().Remove(std::exchange(keyToken_, 0));
    primed_ = nullptr;
    primedPicture_ = 0;
    SetGate(nullptr, RECT{});
    KillTimer(surface_.Hwnd(), kWatchTimer);
    watchMs_ = 0;
    KillTimer(surface_.Hwnd(), kIdleTimer);
    RunPending();
    Release(held_, !held_ || !(skip_ && skip_(held_)));

    std::vector<std::function<void()>> hwCallbacks = DrainHardwareFlights();
    std::vector<std::function<void()>> pendingRestores = DrainGenieShutdownRestores(
        flights_, [](HWND h) { return IsWindow(h) != FALSE; }, [this](const std::wstring& key) { surface_.ForgetImage(key); },
        [this](HWND h) { ReleaseTransitions(h, !(skip_ && skip_(h))); });
    transitionLeases_.Clear([this](HWND h) { return skip_ && skip_(h); }, [](HWND h) { return IsWindow(h) != FALSE; }, SetTransitionsDisabled);
    pictureCache_.Clear();
    pictureMeta_.clear();
    front_ = nullptr;
    surface_.SetRegionNone();
    surface_.Hide(false);
    for (const auto& cb : hwCallbacks)
        cb();
    for (const auto& restore : pendingRestores)
        restore();
}

void GenieMinimize::SetEnabled(bool on)
{
    if (on == enabled_)
        return;
    enabled_ = on;
    if (on) {
        g_genie = this;
        hook_ = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, OnMinimizeStart, 0, 0,
                                WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (!keyToken_)
            keyToken_ = KeyboardHook::Instance().Add(&GenieMinimize::OnKey, this);
        fgHook_ =
            SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, OnForeground, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        Pace(false);
    } else {
        Shutdown();
    }
    ANIMATIONINFO ai{sizeof(ai)};
    const bool windowsAnimates = !SystemParametersInfoW(SPI_GETANIMATION, sizeof(ai), &ai, 0) || ai.iMinAnimate != 0;
    BOOL effects = TRUE;
    const bool effectsOn = !SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &effects, 0) || effects;
    // Off, a window that goes down without the genie (not held yet) simply vanishes, and windows open, close,
    // maximize and restore in one frame (Windows' own animations, which Atrium leaves to Windows): worth
    // knowing in a report.
    Log(L"genie: %s (Windows' own window animations %s, animation effects %s)", on ? L"on" : L"off", windowsAnimates ? L"on" : L"off",
        effectsOn ? L"on" : L"off");
}

void GenieMinimize::SetTiming(double flightMs, double dissolveMs)
{
    flightMs_ = std::isfinite(flightMs) ? std::clamp(flightMs, 80.0, 5000.0) : kGenieFlightMs;
    dissolveMs_ = std::isfinite(dissolveMs) ? std::clamp(dissolveMs, 30.0, 2000.0) : kGenieDissolveMs;
    GenieFlightConfig cfg = stateMachine_.Config();
    cfg.flightMs = flightMs_;
    cfg.dissolveMs = dissolveMs_;
    stateMachine_.SetConfig(cfg);
}

void GenieMinimize::AcquireTransitions(HWND window) { transitionLeases_.Acquire(window, QueryTransitionsDisabled, SetTransitionsDisabled); }

void GenieMinimize::ReleaseTransitions(HWND window, bool restoreAttribute)
{
    transitionLeases_.Release(window, restoreAttribute, [](HWND h) { return IsWindow(h) != FALSE; }, SetTransitionsDisabled);
}

void GenieMinimize::Quiet(HWND window, bool on)
{
    if (on) {
        AcquireTransitions(window);
        return;
    }
    ReleaseTransitions(window, true);
    // Up now, and no hold of the genie's on it: its own animations (maximize, restore, close), whatever they were
    // while it was down (Stage Manager turns them off for a window it puts away).
    if (!transitionLeases_.Contains(window) && IsWindow(window) && !IsIconic(window))
        SetTransitionsDisabled(window, false);
}

// Win+Down on the window in front, where Windows would minimize it: kept from Windows and done as the bar's
// click is, under a fresh picture, so no animation of Windows' runs beneath. Any other use of it (a maximized
// window restored, a snapped one moved on) and any other window stay Windows'. On the hook thread.
bool GenieMinimize::OnKey(void* context, DWORD vk, DWORD, bool extended, bool down, bool, ULONG_PTR extraInfo)
{
    auto* self = static_cast<GenieMinimize*>(context);
    if (vk == 'M' && down && extraInfo != kAtriumSyntheticKey && ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) &&
        !(GetAsyncKeyState(VK_SHIFT) & 0x8000)) {
        if (const HWND front = self->keyWindow_.load(std::memory_order_acquire); front && GetForegroundWindow() == front)
            PostMessageW(self->surface_.Hwnd(), WM_GENIE_KEY, reinterpret_cast<WPARAM>(front), 1);
        return false; // Windows' own, all the same
    }
    if (vk != VK_DOWN || extraInfo == kAtriumSyntheticKey)
        return false;
    if (!down)
        return std::exchange(self->keyKept_, false);
    if (self->keyKept_)
        return true; // held down: once is enough
    auto held = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
    const HWND window = self->keyWindow_.load(std::memory_order_acquire);
    if (!extended || !window || !(held(VK_LWIN) || held(VK_RWIN)) || held(VK_SHIFT) || held(VK_CONTROL) || held(VK_MENU))
        return false;
    if (GetForegroundWindow() != window || IsZoomed(window) || IsIconic(window) || IsSnapped(window))
        return false;
    if (!PostMessageW(self->surface_.Hwnd(), WM_GENIE_KEY, reinterpret_cast<WPARAM>(window), 0))
        return false;
    // Windows did not see the arrow: another key in its place, or the Windows key would seem pressed alone
    // and open the start menu as it comes up (Atrium's too, WinKey: it goes by any other key).
    INPUT mask[2]{};
    mask[0].type = mask[1].type = INPUT_KEYBOARD;
    mask[0].ki.wVk = mask[1].ki.wVk = 0xE8; // assigned to nothing
    mask[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, mask, sizeof(INPUT));
    self->keyKept_ = true;
    return true;
}

void GenieMinimize::EndAllDown()
{
    KillTimer(surface_.Hwnd(), kAllDownTimer);
    if (const HWND window = std::exchange(allDown_, nullptr))
        Quiet(window, false);
}

void GenieMinimize::Release(HWND window, bool restoreTransitions)
{
    if (window && window == held_) {
        held_ = nullptr;
        ReleaseTransitions(window, restoreTransitions);
    }
}

void GenieMinimize::Hold(HWND window)
{
    if (window == held_ && (!window || transitionLeases_.Contains(window)))
        return;
    Release(held_, !held_ || !(skip_ && skip_(held_)));
    if (window && IsWindow(window)) {
        AcquireTransitions(window);
        held_ = window;
    }
}

std::optional<GenieMinimize::CachedPictureHit> GenieMinimize::LookupCachedPicture(HWND window)
{
    WindowSnapshotKey key{};
    if (!QueryWindowSnapshotKey(window, 0, key)) {
        pictureCache_.Erase(window);
        pictureMeta_.erase(window);
        return std::nullopt;
    }
    const WindowPictureCache::Entry* entry = pictureCache_.Find(window, key.pid, key.creationTime);
    if (!entry || !entry->picture || !entry->picture->ok || entry->picture->image.Empty()) {
        if (const auto it = pictureMeta_.find(window); it != pictureMeta_.end() && !SameProcessKey(it->second.key, key))
            pictureMeta_.erase(it);
        return std::nullopt;
    }
    const auto metaIt = pictureMeta_.find(window);
    const RECT frame = (metaIt != pictureMeta_.end() && !IsRectEmpty(&metaIt->second.frame)) ? metaIt->second.frame : entry->frame;
    const uint64_t pictureId = (metaIt != pictureMeta_.end() && metaIt->second.pictureId != 0) ? metaIt->second.pictureId : ++nextPictureId_;
    return CachedPictureHit{entry->picture, frame, pictureId};
}

std::optional<GenieMinimize::CachedPictureHit> GenieMinimize::StandIn(HWND window)
{
    if (!IsWindow(window) || !IsIconic(window))
        return std::nullopt;
    bool maximized = false;
    const RECT frame = ComebackFrame(window, maximized);
    const int fw = frame.right - frame.left, fh = frame.bottom - frame.top;
    if (fw < 16 || fh < 16)
        return std::nullopt;
    const float s = float(GetDpiForWindow(window)) / 96.f;
    const float g = std::min(1.f, (sharp_ ? kSharpStandInPx : kStandInPx) / float(std::max(fw, fh)));
    // Its icon about 96 DIP across on screen.
    IconImage icon;
    if (standInIcon_)
        for (const int px : {std::clamp(int(std::lround(96.f * s * g)), 32, 256), 128, 96, 64, 48, 32}) {
            icon = standInIcon_(window, px);
            if (!icon.Empty())
                break;
        }
    std::shared_ptr<const WindowPicture> picture = StandInPicture(frame, icon, maximized ? 0.f : 8.f * s * g, g);
    if (!picture)
        return std::nullopt;
    return CachedPictureHit{std::move(picture), frame, ++nextPictureId_};
}

void GenieMinimize::CameUp(HWND window)
{
    // Ours pour out of the icon (the bar's click); a window of which a picture was kept for that, coming up
    // some other way (Alt+Tab, its app, Windows), shows Windows' own animation: noted, it tells which it was.
    if (!enabled_ || std::ranges::any_of(hwFlights_, [window](const HardwareFlight& f) { return f.window == window; }) ||
        std::ranges::any_of(flights_, [window](const Flight& f) { return f.window == window; }))
        return;
    const auto meta = pictureMeta_.find(window);
    if (meta != pictureMeta_.end() && meta->second.poured)
        Log(L"genie: %p came up not from its icon (Alt+Tab, its app or Windows)", window);
}

bool GenieMinimize::HasActiveHardwareMinimize(HWND window) const
{
    return std::ranges::any_of(hwFlights_, [window](const HardwareFlight& f) { return f.window == window && !f.isRestore; });
}

RECT GenieMinimize::FlightBounds(const RECT& fallback) const { return CollectFlightBounds(flights_, fallback); }

RECT GenieMinimize::HardwareFlightBounds() const { return CollectFlightBounds(hwFlights_, RECT{}); }

void GenieMinimize::Arm(const RECT& frame)
{
    if (hardwareHost_)
        return;
    const RECT bounds = FlightBounds(frame);
    if (!surface_.Visible()) {
        surface_.Show(bounds, false, POINT{bounds.left, bounds.top}, false);
    } else {
        const RECT now = surface_.Rect();
        if (!EqualRect(&now, &bounds))
            surface_.Move(bounds);
    }
    SetTimer(surface_.Hwnd(), kIdleTimer, kIdleMs, nullptr);
}

// The window in front: a picture of it while the pointer is near its caption buttons, and the gate on them.
void GenieMinimize::Watch()
{
    if (pending_)
        return;
    // No one sees the screen: no pictures taken, nothing followed, until input comes (screen_state.h).
    if (ScreenAsleep()) {
        Pace(false);
        return;
    }
    HWND fg = GetForegroundWindow();
    HWND root = fg ? GetAncestor(fg, GA_ROOTOWNER) : nullptr;
    DWORD pid = 0;
    if (root)
        GetWindowThreadProcessId(root, &pid);
    // Why a window come to the front is not one the genie pours, once (core.log).
    const HWND seen = pid == GetCurrentProcessId() ? nullptr : root;
    const bool newSeen = seen != seen_;
    seen_ = seen;
    auto note = [&](const wchar_t* why) {
        if (newSeen && seen)
            Log(L"genie: %p in front: %s (style %08llX, ex %08llX)", seen, why, static_cast<unsigned long long>(GetWindowLongPtrW(seen, GWL_STYLE)),
                static_cast<unsigned long long>(GetWindowLongPtrW(seen, GWL_EXSTYLE)));
    };
    if (pid == GetCurrentProcessId() || !Minimizable(root)) {
        if (root && pid != GetCurrentProcessId() && IsWindowVisible(root) && !IsIconic(root))
            note(L"not one that minimizes (no caption, a tool window, or owned)");
        root = nullptr;
    }
    // A window another animation owns: only the gate on its buttons, for its owner to cover it (HandOff).
    const bool handed = HandedOff(root);
    if (!handed)
        PrimeHanded(nullptr);
    if (root && !handed && skip_ && skip_(root)) {
        note(L"Stage Manager's");
        root = nullptr;
    }
    const ULONGLONG now = GetTickCount64();
    const bool sameFront = root == front_;
    if (!sameFront) {
        if (!held_ || !HasActiveHardwareMinimize(held_))
            Release(held_, !(skip_ && skip_(held_)));
        if (front_)
            wasFront_ = front_;
        front_ = root;
        frontSince_ = now;
        keyWindow_ = nullptr; // until this one is known to pour
    }
    // Pictures stay of every window still open or gone down, whichever way it went, so each one pours into its
    // icon and back out of it as itself (a stand-in only for one never seen); those not in front are kept
    // smaller. A window gone, or hidden away (closed to its tray), has its picture dropped.
    std::erase_if(pictureMeta_, [&](const auto& kv) {
        const HWND h = kv.first;
        if (h == root || h == pending_ || h == forward_ || InFlight(h) || (IsWindow(h) && IsWindowVisible(h)))
            return false;
        pictureCache_.Erase(h);
        return true;
    });
    KeepSmaller(handed ? nullptr : root);
    PictureBackground(handed ? nullptr : root);
    if (primed_ && (primed_ != root || now > primedUntil_))
        Unprime();
    WindowSnapshotKey key{};
    const auto known = sameFront && root ? pictureMeta_.find(root) : pictureMeta_.end();
    if (known != pictureMeta_.end() && known->second.key.pid != 0)
        key = known->second.key; // the same window in front: its process is still the one asked last time
    else if (root && !QueryWindowSnapshotKey(root, 0, key)) {
        note(L"its process cannot be asked");
        root = nullptr;
    }
    if (!root) {
        keyWindow_ = nullptr;
        SetGate(nullptr, RECT{});
        Pace(false);
        return;
    }
    PictureMeta& meta = EnsureProcessMeta(root, key);
    const RECT was = meta.frame;
    meta.frame = Frame(root);
    // Up in front: a picture of it is no longer one of it gone down. Not while it goes down under its picture
    // (its flight under way, the app not done yet): marked up then, its picture was dropped once it had landed
    // and the next restore had none, so the window came back without pouring out of its icon.
    if (!HasActiveHardwareMinimize(root))
        meta.poured = false;
    if (!SameSize(was, meta.frame))
        meta.resizedAt = now;
    const bool settled = now - frontSince_ >= kDrawnMs && now - meta.resizedAt >= kDrawnMs;
    if (handed) {
        keyWindow_ = nullptr;
        HandOffGate(root, meta, settled, now);
        return;
    }
    // A picture of the window as it is now: a stale one of another size would pour the wrong shape.
    const WindowPictureCache::Entry* cached = pictureCache_.Find(root, key.pid, key.creationTime);
    const bool fits = cached && cached->picture && cached->picture->ok && SameSize(cached->frame, meta.frame);
    const bool icon = target_ && target_(root).has_value();
    if (!icon)
        note(L"no icon of it on a bar");
    POINT pt{};
    GetCursorPos(&pt);
    const float s = float(GetDpiForWindow(root)) / 96.f;
    const RECT& r = meta.frame;
    RECT buttons{};
    const RECT zone{r.right - LONG(200 * s), r.top, r.right, r.top + LONG(56 * s)};
    IntersectRect(&buttons, &zone, &r);
    const RECT band{r.right - LONG(360 * s), r.top - LONG(40 * s), r.right + LONG(40 * s), r.top + LONG(120 * s)};
    const bool atButtons = PtInRect(&buttons, pt) != FALSE;
    const bool nearButtons = icon && PtInRect(&band, pt) != FALSE;
    // A game or a video filling its screen (not maximized) is left alone until the pointer is at its buttons.
    const bool quiet = FullscreenLike(root, r) && !nearButtons;
    // Its caption buttons are hit-tested once for each size it settles at (again near them, now and then,
    // if they did not answer: a busy app).
    if (icon && !quiet && (settled || nearButtons) && (!SameSize(meta.probed, r) || (!meta.hitButtons && nearButtons && now - meta.probedAt >= kReprobeMs)))
        ProbeButtons(root, meta);
    // Windows' own animations stay on: the gate turns its minimize animation off as its minimize button is
    // released. Held while the pointer is at the buttons only where the gate cannot tell that button (an app
    // drawing its own), or the layer cannot cover the window first (no hardware layer).
    const bool gated = hardwareHost_ && icon && !quiet && meta.hitButtons;
    keyWindow_ = hardwareHost_ && icon && !quiet && fits ? root : nullptr; // Win+Down (OnKey)
    if (atButtons && fits && icon && !gated)
        Hold(root);
    else if (held_ == root && !HasActiveHardwareMinimize(root))
        Release(root);
    // The gate is on the buttons of the window in front all the while it is in front, whatever its size, not
    // only once this watch has seen the pointer near them: it looks every 300 ms, and a quick click came first.
    SetGate(gated ? root : nullptr, buttons);
    if (atButtons && fits && icon) {
        Arm(r);
        Prime(root);
    }
    Pace(nearButtons);
    if (!icon || quiet || !settled)
        return;
    // One picture once the window has settled in front (at each size it takes), so a click straight on its
    // minimize button has one at hand; fresher ones while the pointer is near its buttons, and now and then
    // while it is used, for the ways down that do not say so before (Win+M, the app itself). A picture that
    // does not come is asked for again less and less often.
    if (fits ? now - meta.taken < (atButtons   ? kNearMs :
                                   nearButtons ? kBandMs :
                                                 kFrontFreshMs) ||
                   (!nearButtons && !UsedSince(meta.taken)) :
               now - meta.taken < (kDrawnMs << std::min(meta.tries, kMaxBackoff)))
        return;
    meta.taken = now;
    if (!fits)
        ++meta.tries;
    snapshots_.Request(root, 64, 64, 0, LargeMax(root));
}

// The gate on the caption buttons of a window another animation owns (HandedOff), its buttons hit-tested
// as the genie's own; no pictures taken, nothing held: its owner covers it as its minimize button is released.
void GenieMinimize::HandOffGate(HWND window, PictureMeta& meta, bool settled, ULONGLONG now)
{
    if (held_ == window && !HasActiveHardwareMinimize(window))
        Release(window, false);
    if (primed_ == window)
        Unprime();
    POINT pt{};
    GetCursorPos(&pt);
    const float s = float(GetDpiForWindow(window)) / 96.f;
    const RECT& r = meta.frame;
    RECT buttons{};
    const RECT zone{r.right - LONG(200 * s), r.top, r.right, r.top + LONG(56 * s)};
    IntersectRect(&buttons, &zone, &r);
    const RECT band{r.right - LONG(360 * s), r.top - LONG(40 * s), r.right + LONG(40 * s), r.top + LONG(120 * s)};
    const bool nearButtons = PtInRect(&band, pt) != FALSE;
    if ((settled || nearButtons) && (!SameSize(meta.probed, r) || (!meta.hitButtons && nearButtons && now - meta.probedAt >= kReprobeMs)))
        ProbeButtons(window, meta);
    SetGate(meta.hitButtons ? window : nullptr, buttons);
    // Its cover drawn ahead while the pointer is near its buttons: on the release only shown.
    PrimeHanded(nearButtons && meta.hitButtons ? window : nullptr);
    Pace(nearButtons);
}

void GenieMinimize::PrimeHanded(HWND window)
{
    if (!handPrime_ || (!window && !handPrimed_))
        return;
    handPrimed_ = window;
    handPrime_(window); // again for the same window too: its picture or frame may have changed
}

bool GenieMinimize::InFlight(HWND window) const
{
    return std::ranges::any_of(flights_, [window](const Flight& f) { return f.window == window; }) ||
           std::ranges::any_of(hwFlights_, [window](const HardwareFlight& f) { return f.window == window; });
}

// Each picture of a window not in front is looked at once: a larger one than kBackPictureMax is made smaller
// on the snapshot worker (the result replaces it, WM_GENIE_PICTURE), so many windows' pictures fit the budget.
void GenieMinimize::KeepSmaller(HWND front)
{
    if (sharp_)
        return; // kept whole
    for (auto& [h, meta] : pictureMeta_) {
        if (h == front || h == pending_ || h == forward_ || meta.pictureId == 0 || meta.shrunkFrom == meta.pictureId || InFlight(h))
            continue;
        meta.shrunkFrom = meta.pictureId;
        const WindowPictureCache::Entry* e = pictureCache_.Find(h, meta.key.pid, meta.key.creationTime);
        if (!e || !e->picture || !e->picture->ok || std::max(e->picture->width, e->picture->height) <= kBackPictureMax)
            continue;
        meta.shrinkGen = ++nextShrinkGen_;
        snapshots_.RequestShrink(h, meta.shrinkGen, e->picture, kBackPictureMax);
    }
}

// Open windows with an icon and no picture of them at their size (not in front since Atrium started, or
// resized behind others): one is taken every kBackScanMs, smaller, so each has its own if it goes down or
// comes back without having been in front. Not while a game or a video fills the screen in front.
void GenieMinimize::PictureBackground(HWND front)
{
    const ULONGLONG now = GetTickCount64();
    if (now < backScanAt_ || (front && FullscreenLike(front, Frame(front))))
        return;
    backScanAt_ = now + kBackScanMs;
    std::vector<HWND> open;
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            if (Minimizable(h))
                reinterpret_cast<std::vector<HWND>*>(lp)->push_back(h);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&open));
    for (const HWND h : open) {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (h == front || h == pending_ || h == forward_ || pid == GetCurrentProcessId() || IsWindowCloaked(h) || (skip_ && skip_(h)) || !target_ ||
            !target_(h))
            continue;
        const RECT frame = Frame(h);
        if (FullscreenLike(h, frame) || PictureFits(h))
            continue;
        // Only into room the budget has: pictures from behind never push out others (nor each other, round
        // and round); one that will not come is given up on here, and tried again only once it is in front.
        const LONG w = frame.right - frame.left, hh = frame.bottom - frame.top;
        const int largeMax = sharp_ ? LargeMax(h) : std::min(LargeMax(h), kBackPictureMax);
        const double scale = std::min(1.0, double(largeMax) / double(std::max<LONG>(1, std::max(w, hh))));
        const size_t bytes = size_t(double(w) * scale) * size_t(double(hh) * scale) * 4;
        if (w <= 0 || hh <= 0 || pictureCache_.TotalBytes() + bytes > pictureCache_.MaxBytes())
            continue;
        WindowSnapshotKey key{};
        if (!QueryWindowSnapshotKey(h, 0, key))
            continue;
        PictureMeta& meta = EnsureProcessMeta(h, key);
        if (meta.tries > kMaxBackoff || now - meta.taken < (kDrawnMs << std::min(meta.tries, kMaxBackoff)))
            continue;
        meta.taken = now;
        ++meta.tries;
        meta.frame = frame;
        snapshots_.Request(h, 64, 64, 0, largeMax);
        return; // one at a time
    }
}

void GenieMinimize::Pace(bool nearButtons)
{
    const UINT ms = nearButtons ? kNearWatchMs : kWatchMs;
    if (!enabled_ || ms == watchMs_)
        return;
    watchMs_ = ms;
    SetTimer(surface_.Hwnd(), kWatchTimer, ms, nullptr);
}

// Whether the window's caption buttons answer hit-testing: three points along its top right, where Windows,
// browsers, UWP and WinUI apps put close, maximize and minimize (46 DIP each).
void GenieMinimize::ProbeButtons(HWND window, PictureMeta& meta)
{
    const bool resized = !SameSize(meta.probed, meta.frame);
    meta.probed = meta.frame;
    meta.probedAt = GetTickCount64();
    meta.hitButtons = false;
    meta.minButton = RECT{};
    const float s = float(GetDpiForWindow(window)) / 96.f;
    const LONG y = meta.frame.top + LONG(12 * s);
    std::array<int, 3> hits{HTNOWHERE, HTNOWHERE, HTNOWHERE};
    constexpr std::array<float, 3> kAt{23.f, 69.f, 115.f};
    // On to the minimize button, wherever it is among them (it is remembered: OnMinButton); not past one that
    // does not answer (a busy app, each ask a moment of this thread's).
    for (size_t i = 0; i < kAt.size(); ++i) {
        hits[i] = CaptionHit(window, POINT{meta.frame.right - LONG(kAt[i] * s), y});
        if (hits[i] == HTMINBUTTON) {
            // Its middle 40 DIP across and the top 28 DIP down: on it, however tall the app's caption is.
            meta.minButton = RECT{-LONG((kAt[i] + 20) * s), 0, -LONG((kAt[i] - 20) * s), LONG(28 * s)};
            break;
        }
        if (hits[i] == HTNOWHERE)
            break;
    }
    // The gate only where it knows the minimize button: one whose close and maximize answered, its minimize not
    // (File Explorer's, at times), was gated and never poured; held at its buttons, it is.
    meta.hitButtons = !IsRectEmpty(&meta.minButton);
    // Once for each size it takes: an app whose buttons the gate cannot tell is covered only where it is held.
    if (!meta.hitButtons && resized)
        Log(L"genie: %p's minimize button does not answer (%d %d %d): held at its buttons instead", window, hits[0], hits[1], hits[2]);
}

void GenieMinimize::SetGate(HWND window, const RECT& zone)
{
    if (!window || IsRectEmpty(&zone)) {
        if (!gateWindow_)
            return;
        gateWindow_ = nullptr;
        pressHit_ = HTNOWHERE;
        pressPictureMs_ = 0;
        deferred_ = DeferredCover{};
        KillTimer(surface_.Hwnd(), kDeferTimer);
        KeyboardHook::Instance().ClearLeftButtonGate();
        const std::lock_guard l(gate_->lock);
        gate_->zone = RECT{};
        gate_->pressedIn = false;
        SetEvent(gate_->released); // a release still waiting goes on
        return;
    }
    if (!gate_) {
        auto gate = std::make_shared<ButtonGate>();
        gate->notify = surface_.Hwnd();
        gate->released = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!gate->released)
            return;
        gate_ = std::move(gate);
    }
    {
        const std::lock_guard l(gate_->lock);
        gate_->zone = zone;
        if (gateWindow_ != window)
            ++gate_->zoneGen;
    }
    if (gateWindow_ == window)
        return;
    const bool wasSet = gateWindow_ != nullptr;
    gateWindow_ = window;
    pressHit_ = HTNOWHERE;
    if (wasSet)
        return; // already in: its zone is this window's now
    // On the hook thread: a press in the zone is looked at here (OnPress); the release after it waits until
    // OnRelease has the window covered, or let it go.
    KeyboardHook::Instance().SetLeftButtonGate([g = gate_](bool down, POINT pt) {
        std::unique_lock l(g->lock);
        const bool in = PtInRect(&g->zone, pt) != FALSE;
        if (down) {
            g->pressedIn = in;
            g->pressAt = pt;
            g->pressGen = g->zoneGen;
            if (in)
                PostMessageW(g->notify, WM_GENIE_PRESS, 0, MAKELPARAM(pt.x, pt.y));
            return;
        }
        // A press on the buttons of a window behind others brings it to the front, and the gate moves to it
        // only then: its release on the same buttons is looked at as one pressed there (OnRelease, late).
        const bool late = !g->pressedIn && g->pressGen != g->zoneGen && PtInRect(&g->zone, g->pressAt) != FALSE;
        if (!(std::exchange(g->pressedIn, false) || late) || !in)
            return;
        const uint32_t seq = ++g->seq;
        ResetEvent(g->released);
        if (!PostMessageW(g->notify, late ? WM_GENIE_LATE_RELEASE : WM_GENIE_RELEASE, seq, MAKELPARAM(pt.x, pt.y)))
            return;
        const HANDLE released = g->released;
        l.unlock();
        WaitForSingleObject(released, kGateWaitMs);
    });
    Log(L"genie: gate on %p's caption buttons", window);
}

bool GenieMinimize::PictureFits(HWND window)
{
    const auto meta = pictureMeta_.find(window);
    const WindowPictureCache::Entry* e = meta != pictureMeta_.end() ? pictureCache_.Find(window, meta->second.key.pid, meta->second.key.creationTime) : nullptr;
    if (!e || !e->picture || !e->picture->ok || !SameSize(e->frame, Frame(window)))
        return false;
    if (!sharp_)
        return true;
    // Sharp: a picture made smaller (before it was sharp) is taken again whole. One a few px short of the frame
    // (as Windows.Graphics.Capture gives some windows) is whole.
    const LONG side = std::max(e->frame.right - e->frame.left, e->frame.bottom - e->frame.top);
    return float(std::max(e->picture->width, e->picture->height)) >= 0.97f * float(std::min<LONG>(side, LargeMax(window)));
}

int GenieMinimize::LargeMax(HWND h) const { return LargePictureMax(h, sharp_); }

bool GenieMinimize::OnMinButton(HWND window, POINT pt, int live)
{
    if (live == HTMINBUTTON)
        return true;
    if (live == HTMAXBUTTON || live == HTCLOSE)
        return false;
    const auto meta = pictureMeta_.find(window);
    if (meta == pictureMeta_.end() || !InButton(meta->second.minButton, meta->second.probed, Frame(window), pt))
        return false;
    Log(L"genie: %p's minimize button by where it is (it said %d)", window, live);
    return true;
}

bool GenieMinimize::ReleasedOnMin(HWND window, POINT pt)
{
    const auto meta = pictureMeta_.find(window);
    if (meta != pictureMeta_.end() && InButton(meta->second.minButton, meta->second.probed, Frame(window), pt))
        return true;
    return OnMinButton(window, pt, CaptionHit(window, pt));
}

void GenieMinimize::SetSharp(bool sharp)
{
    if (sharp == sharp_)
        return;
    sharp_ = sharp;
    pictureCache_.SetMaxBytes(sharp ? kSharpPictureBudget : kPictureBudget);
    if (!sharp)
        for (auto& [h, meta] : pictureMeta_)
            meta.shrunkFrom = 0; // each looked at again, made smaller (KeepSmaller)
    Log(L"genie: pictures %s", sharp ? L"sharp: whole, at the screen's resolution" : L"efficient: smaller ones of windows not in front");
}

void GenieMinimize::OnPress(POINT pt)
{
    pressPictureMs_ = 0;
    const bool on = enabled_ && PressedOn(gateWindow_, pt);
    pressHit_ = on ? CaptionHit(gateWindow_, pt) : HTNOWHERE;
    if (on && pressHit_ != HTMINBUTTON && OnMinButton(gateWindow_, pt, pressHit_))
        pressHit_ = HTMINBUTTON;
    if (!on && enabled_ && gateWindow_)
        if (const auto meta = pictureMeta_.find(gateWindow_);
            meta != pictureMeta_.end() && InButton(meta->second.minButton, meta->second.probed, Frame(gateWindow_), pt)) {
            const HWND under = WindowFromPoint(pt);
            wchar_t cls[64] = {};
            if (under)
                GetClassNameW(under, cls, int(std::size(cls)));
            Log(L"genie: a press on %p's minimize button went to %p (%s), another window over it", gateWindow_, under, cls[0] ? cls : L"?");
        }
    if (pressHit_ == HTMINBUTTON && HandedOff(gateWindow_))
        PrimeHanded(gateWindow_);
    const auto meta = pressHit_ == HTMINBUTTON && !HandedOff(gateWindow_) ? pictureMeta_.find(gateWindow_) : pictureMeta_.end();
    if (meta == pictureMeta_.end())
        return;
    // Its minimize button: its layer made ready for the release, and the window as it is now, unless a
    // picture was taken a moment ago (the one at hand may be from when it came to the front).
    const bool fits = PictureFits(gateWindow_);
    if (fits)
        Prime(gateWindow_);
    if (fits && GetTickCount64() - meta->second.taken < kNearMs)
        return;
    meta->second.taken = GetTickCount64();
    pressPictureMs_ = ClockMs();
    snapshots_.Request(gateWindow_, 64, 64, 0, LargeMax(gateWindow_), true);
}

// The minimize button released (it was pressed too): the window's picture over it first, then the release
// goes to the app, which minimizes it under the picture; Minimizing finds the flight under way.
void GenieMinimize::OnRelease(uint32_t seq, POINT pt, bool late)
{
    const HWND window = gateWindow_;
    int pressed = std::exchange(pressHit_, HTNOWHERE);
    if (HandedOff(window)) {
        if (late)
            pressed = enabled_ && PressedOn(window, pt) && OnMinButton(window, pt, CaptionHit(window, pt)) ? HTMINBUTTON : HTNOWHERE;
        if (enabled_ && pressed == HTMINBUTTON && IsWindow(window) && !IsIconic(window) && PressedOn(window, pt) && ReleasedOnMin(window, pt) &&
            handOff_(window, [this, seq] { OpenGate(seq); }))
            return;
        return OpenGate(seq);
    }
    if (late) { // pressed before the gate was on it (OnPress did not see it): its picture kept from behind covers it
        pressed = enabled_ && PressedOn(window, pt) && OnMinButton(window, pt, CaptionHit(window, pt)) ? HTMINBUTTON : HTNOWHERE;
        pressPictureMs_ = 0;
        if (pressed == HTMINBUTTON) {
            Log(L"genie: %p minimize button pressed from behind", window);
            // Its picture from behind is of another size (resized there): one now, a moment for it below.
            WindowSnapshotKey key{};
            if (!PictureFits(window) && QueryWindowSnapshotKey(window, 0, key)) {
                EnsureProcessMeta(window, key).taken = GetTickCount64();
                pressPictureMs_ = ClockMs();
                snapshots_.Request(window, 64, 64, 0, LargeMax(window), true);
            }
        }
    }
    if (pressed != HTMINBUTTON)
        return OpenGate(seq);
    const bool up = window && IsWindow(window) && !IsIconic(window), on = up && PressedOn(window, pt) && ReleasedOnMin(window, pt);
    const bool icon = target_ && target_(window).has_value();
    if (!enabled_ || !hardwareHost_ || !up || pending_ || HasActiveHardwareMinimize(window) || !on || !icon) {
        // Why a click on the minimize button is not poured (core.log).
        if (enabled_)
            Log(L"genie: %p minimize button released, not covered (layer %d, up %d, busy %d, on it %d, icon %d)", window, hardwareHost_ != nullptr, up,
                pending_ != nullptr || (up && HasActiveHardwareMinimize(window)), on, icon);
        return OpenGate(seq);
    }
    // The picture asked for at the press is on its way: a moment for it (RunDeferredCover as it comes, or
    // kDeferTimer), then the one at hand covers the window.
    if (std::exchange(pressPictureMs_, 0.0) > ClockMs() - 400) {
        deferred_ = DeferredCover{window, seq, ClockMs()};
        SetTimer(surface_.Hwnd(), kDeferTimer, UINT(kDeferredCoverMs), nullptr);
        return;
    }
    if (CoverForRelease(window, seq))
        return;
    Log(L"genie: %p minimize button, no picture of it as it is: Windows animates it", window);
    OpenGate(seq);
}

bool GenieMinimize::CoverForRelease(HWND window, uint32_t seq)
{
    const auto meta = pictureMeta_.find(window);
    const std::optional<CachedPictureHit> hit = meta != pictureMeta_.end() && PictureFits(window) ? LookupCachedPicture(window) : std::nullopt;
    const std::optional<RECT> to = target_ ? target_(window) : std::nullopt;
    if (!hit || !to)
        return false;
    Hold(window);
    eventMs_ = ClockMs();
    meta->second.poured = true;
    LaunchHardwareFlight(window, *hit, *to, [this, seq] { OpenGate(seq); }, false, true);
    return true;
}

void GenieMinimize::RunDeferredCover()
{
    KillTimer(surface_.Hwnd(), kDeferTimer);
    const DeferredCover d = std::exchange(deferred_, DeferredCover{});
    if (!d.window)
        return;
    const double late = ClockMs() - d.atMs;
    if (late <= kDeferredLateMs && enabled_ && hardwareHost_ && IsWindow(d.window) && !IsIconic(d.window) && !HasActiveHardwareMinimize(d.window) &&
        CoverForRelease(d.window, d.seq)) {
        Log(L"genie: %p minimize button, covered %.0f ms after the release", d.window, late);
        return;
    }
    Log(L"genie: %p minimize button, no picture of it as it is in time (%.0f ms): Windows animates it", d.window, late);
    OpenGate(d.seq);
}

void GenieMinimize::OpenGate(uint32_t seq) const
{
    if (!gate_)
        return;
    const std::lock_guard l(gate_->lock);
    if (gate_->seq == seq)
        SetEvent(gate_->released);
}

void GenieMinimize::PlaceOverlay(const RECT& bounds)
{
    // Over everything, the bars too (as macOS draws the genie over the Dock): the whole picture in one layer,
    // never split at a bar's edge. A bar raised again puts it back on top (Bar::KeepGenieOverlayOnTop).
    if (hwOverlay_)
        SetWindowPos(hwOverlay_, HWND_TOPMOST, bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void GenieMinimize::Prime(HWND window)
{
    if (!hardwareHost_ || !hwFlights_.empty())
        return;
    const std::optional<CachedPictureHit> hit = LookupCachedPicture(window);
    const std::optional<RECT> to = target_ ? target_(window) : std::nullopt;
    if (!hit || !to || FullscreenLike(window, hit->frame))
        return;
    const std::array<HardwareFlight, 1> probe{HardwareFlight{0, hit->pictureId, hit->picture, hit->frame, *to, window}};
    const RECT bounds = CollectFlightBounds(probe, RECT{});
    primedUntil_ = GetTickCount64() + kIdleMs;
    if (primed_ == window && primedPicture_ == hit->pictureId && EqualRect(&primedBounds_, &bounds))
        return;
    EnsureOverlayWindow();
    if (!hwOverlay_ || IsRectEmpty(&bounds))
        return;
    KillTimer(hwOverlay_, kHwIdleTimer);
    PlaceOverlay(bounds);
    primed_ = window;
    primedPicture_ = hit->pictureId;
    primedBounds_ = bounds;
    GenieSceneSnapshot scene{0, hardwareEpoch_, hwOverlay_, bounds, {}};
    scene.primes.push_back(GenieFlightDraw{0, hit->pictureId, std::shared_ptr<const IconImage>(hit->picture, &hit->picture->image), hit->picture->width,
                                           hit->picture->height, kPicturePad, hit->frame, *to, GenieFlightPhase::CoverWait});
    hardwareHost_->SubmitGenieFlights(std::move(scene));
}

void GenieMinimize::Unprime()
{
    primed_ = nullptr;
    primedPicture_ = 0;
    if (hwFlights_.empty())
        PublishHardwareFlights();
}

void GenieMinimize::Minimizing(HWND window)
{
    if (!enabled_)
        return;
    // Under its picture (its minimize button's, the bar's click): the picture has waited over it, unbent,
    // for this moment, and flies now that the window has gone.
    if (HasActiveHardwareMinimize(window)) {
        for (HardwareFlight& f : hwFlights_)
            if (f.window == window && !f.isRestore) {
                if (f.gated && !f.confirmed)
                    Log(L"genie: %p went down %.0f ms after its picture was put over it", window, ClockMs() - f.launchedMs);
                f.confirmed = true;
            }
        if (const auto meta = pictureMeta_.find(window); meta != pictureMeta_.end())
            meta->second.poured = true; // its picture stays for its restore
        stateMachine_.NotifyWindowDown(window, ClockMs());
        Release(window);
        if (front_ == window)
            front_ = nullptr;
        TickHardwareFlights(ClockMs());
        return;
    }
    if (window != held_ && skip_ && skip_(window)) {
        if (front_ == window)
            front_ = nullptr; // another animation's (Stage Manager's): not the genie's to note
        return;
    }
    if (window != held_) {
        // Told of only now that it is down (Win+M, its menu, the app itself), another window in front by then,
        // maybe. The picture taken while it was in front, or behind the others, starts from its place and pours
        // over Windows' own animation. Windows of Atrium's own other animations never come here (skip_).
        const bool front = window == front_ || (window == wasFront_ && GetTickCount64() - frontSince_ < kJustFrontMs);
        if (front_ == window)
            front_ = nullptr;
        const auto meta = front ? pictureMeta_.find(window) : pictureMeta_.end();
        if (meta == pictureMeta_.end())
            return;
        meta->second.poured = true;
        const WindowPictureCache::Entry* e = pictureCache_.Find(window, meta->second.key.pid, meta->second.key.creationTime);
        const bool fits = e && e->picture && e->picture->ok && SameSize(e->frame, meta->second.frame);
        const std::optional<RECT> icon = target_ ? target_(window) : std::nullopt;
        if (!hardwareHost_ || !fits || !icon || IsRectEmpty(&meta->second.frame)) {
            Log(L"genie: %p went down not held (picture %d, same size %d, icon %d)", window, e != nullptr, fits, icon.has_value());
            return;
        }
        // Moved since the last look, its size the same: from where it was as it went.
        bool maximized = false;
        if (const RECT place = ComebackFrame(window, maximized); !maximized && SameSize(place, meta->second.frame))
            meta->second.frame = place;
        const std::optional<CachedPictureHit> hit = LookupCachedPicture(window);
        if (!hit)
            return;
        eventMs_ = ClockMs();
        LaunchHardwareFlight(window, *hit, *icon, nullptr, false, false);
        Log(L"genie: %p went down on its own, poured from its picture", window);
        return;
    }
    if (skip_ && skip_(window)) {
        Release(window, false);
        front_ = nullptr;
        return;
    }
    eventMs_ = ClockMs();
    const std::optional<CachedPictureHit> hit = LookupCachedPicture(window);
    if (hit && !hardwareHost_)
        Rise(window); // drawn by the bar's thread: it comes up after the first frame (OnHardwareFramePresented)
    const std::optional<RECT> to = target_ ? target_(window) : std::nullopt;
    Release(window);
    front_ = nullptr;
    if (!hit || !to) {
        Log(L"genie: %p went down without it (picture %d, icon %d)", window, hit.has_value(), to.has_value());
        return;
    }
    pictureMeta_[window].poured = true;
    if (hardwareHost_) {
        LaunchHardwareFlight(window, *hit, *to, nullptr, false, false);
        return;
    }
    Launch(Flight{hit->picture, {}, hit->frame, *to, 0, window});
}

bool GenieMinimize::Minimize(HWND window, std::function<void()> minimize)
{
    if (!enabled_ || !Minimizable(window))
        return false;
    if ((skip_ && skip_(window)) || !target_ || !target_(window)) {
        Log(L"genie: minimize of %p without it (icon %d, other owner %d)", window, target_ && target_(window).has_value(), skip_ && skip_(window));
        return false;
    }
    if (pending_) {
        // An app's windows going into its icon together: one after another, each with its fresh picture.
        if (window != pending_ && std::ranges::none_of(queued_, [window](const auto& q) { return q.first == window; }))
            queued_.emplace_back(window, std::move(minimize));
        return true;
    }
    WindowSnapshotKey key{};
    QueryWindowSnapshotKey(window, 0, key);
    PictureMeta& meta = EnsureProcessMeta(window, key);
    meta.frame = Frame(window);
    meta.taken = GetTickCount64();
    Hold(window);
    front_ = window;
    Arm(meta.frame);
    pending_ = window;
    pendingMinimize_ = std::move(minimize);
    // The overlay made ready over it (its swap chain, the picture there is) while the fresh one is taken:
    // the flight's first frame is then one draw and one present, over the window before it goes.
    Prime(window);
    snapshots_.Request(window, 64, 64, 0, LargeMax(window), true);
    SetTimer(surface_.Hwnd(), kFreshTimer, kFreshMs, nullptr);
    return true;
}

void GenieMinimize::RunPending()
{
    RunPendingOne();
    // The next of an app's windows going down together, now that this one is on its way.
    while (!pending_ && !queued_.empty()) {
        auto [window, minimize] = std::move(queued_.front());
        queued_.erase(queued_.begin());
        if (IsWindow(window) && !IsIconic(window) && !Minimize(window, minimize))
            minimize(); // no picture for it to pour (or the effect is off): down as Windows does it
    }
}

void GenieMinimize::RunPendingOne()
{
    KillTimer(surface_.Hwnd(), kFreshTimer);
    const HWND window = std::exchange(pending_, nullptr);
    std::function<void()> minimize = std::exchange(pendingMinimize_, nullptr);
    if (!window || !minimize)
        return;
    const std::optional<CachedPictureHit> hit = LookupCachedPicture(window);
    if (enabled_ && hit && !hardwareHost_)
        Rise(window);
    const std::optional<RECT> to = target_ ? target_(window) : std::nullopt;
    if (!enabled_ || !hit || !to) {
        if (enabled_)
            Log(L"genie: minimize of %p without it (picture %d, icon %d)", window, hit.has_value(), to.has_value());
        Release(window);
        minimize();
        return;
    }
    pictureMeta_[window].poured = true;
    if (hardwareHost_) {
        eventMs_ = ClockMs();
        LaunchHardwareFlight(window, *hit, *to, std::move(minimize), false, true, kGenieDockCoverTimeoutMs);
        return;
    }
    minimize();
}

bool GenieMinimize::Forward(HWND window, std::function<void()> raise)
{
    if (!enabled_ || !hardwareHost_ || !window || !IsWindow(window) || !IsWindowVisible(window) || IsIconic(window) || IsWindowCloaked(window))
        return false;
    if ((skip_ && skip_(window)) || !target_ || !target_(window)) {
        Log(L"genie: %p to the front without it (icon %d, other owner %d)", window, target_ && target_(window).has_value(), skip_ && skip_(window));
        return false;
    }
    const RECT frame = Frame(window);
    if (FullscreenLike(window, frame))
        return false;
    if (forward_) // clicked again while the last one waits for its picture: that one comes up now
        RunForward();
    WindowSnapshotKey key{};
    QueryWindowSnapshotKey(window, 0, key);
    PictureMeta& meta = EnsureProcessMeta(window, key);
    forward_ = window;
    forwardStep_ = std::move(raise);
    // A picture of it as it is now, unless one of its size was taken a moment ago (it was in front then).
    if (PictureFits(window) && GetTickCount64() - meta.taken < kNearMs) {
        RunForward();
        return true;
    }
    meta.taken = GetTickCount64();
    snapshots_.Request(window, 64, 64, 0, LargeMax(window), true);
    SetTimer(surface_.Hwnd(), kForwardTimer, kFreshMs, nullptr);
    return true;
}

void GenieMinimize::RunForward()
{
    KillTimer(surface_.Hwnd(), kForwardTimer);
    const HWND window = std::exchange(forward_, nullptr);
    std::function<void()> raise = std::exchange(forwardStep_, nullptr);
    if (!window || !raise)
        return;
    const std::optional<CachedPictureHit> hit = enabled_ && IsWindow(window) && !IsIconic(window) ? LookupCachedPicture(window) : std::nullopt;
    const std::optional<RECT> to = hit && target_ ? target_(window) : std::nullopt;
    if (!hit || !to || !hardwareHost_) {
        if (enabled_)
            Log(L"genie: %p to the front without it (picture %d, icon %d)", window, hit.has_value(), to.has_value());
        raise();
        return;
    }
    Log(L"genie: %p comes to the front out of its icon", window);
    eventMs_ = ClockMs();
    LaunchHardwareFlight(window, *hit, *to, std::move(raise), true, false);
}

void GenieMinimize::Rise(HWND window) const
{
    if (rise_)
        rise_(window, flightMs_ + dissolveMs_ + kRiseLingerMs, flightMs_ + dissolveMs_ + kPourSettleMs);
}

bool GenieMinimize::Restore(HWND window, std::function<void()> restore)
{
    if (!enabled_)
        return false;
    if (skip_ && skip_(window)) {
        Log(L"genie: restore of %p left to its other owner", window);
        return false;
    }
    const std::optional<RECT> to = target_ ? target_(window) : std::nullopt;
    if (!to) {
        Log(L"genie: restore of %p without it: no icon of it on a bar", window);
        return false;
    }
    std::optional<CachedPictureHit> hit = LookupCachedPicture(window);
    if (!hit) {
        // No picture of it (it went down before one was taken, or behind other windows): it still pours out
        // of its icon, as a stand-in that dissolves into it, never coming up at once.
        hit = StandIn(window);
        Log(L"genie: restore of %p with no picture of it: %s", window, hit ? L"a stand-in pours out" : L"none either, Windows animates it");
        if (!hit)
            return false;
    }
    if (!hardwareHost_)
        Rise(window); // drawn by the bar's thread: it comes up after the first frame (OnHardwareFramePresented)
    eventMs_ = ClockMs();
    if (hardwareHost_) {
        LaunchHardwareFlight(window, *hit, *to, std::move(restore), true, false);
        return true;
    }
    Launch(Flight{hit->picture, {}, hit->frame, *to, 0, window, std::move(restore)});
    return true;
}

void GenieMinimize::LaunchHardwareFlight(HWND window, const CachedPictureHit& hit, const RECT& to, std::function<void()> cb, bool isRestore, bool waitForCover,
                                         double coverTimeoutMs)
{
    const bool ready = PrepareHardwareFlightLaunch(
        cb,
        [this] {
            EnsureOverlayWindow();
            return hwOverlay_ != nullptr;
        },
        [this] { return SetTimer(hwOverlay_, kStateTimer, kStateMs, nullptr) != 0; }, [this, window] { Release(window); },
        [](const wchar_t* msg) { Log(L"%s", msg); });
    if (!ready)
        return;

    const double nowMs = ClockMs();
    primed_ = nullptr;
    primedPicture_ = 0;
    // Sent down again while the picture it came up under is still over it (quick, back and forth): that
    // picture goes, the new one over the window as it is now is the one that pours into the icon.
    if (!isRestore)
        for (const GenieFlightFrame& fr : stateMachine_.ActiveFrames())
            if (fr.window == window && fr.isRestore && (fr.phase == GenieFlightPhase::RestoreHolding || fr.phase == GenieFlightPhase::Dissolving))
                stateMachine_.Cancel(fr.id);
    const bool turns = isRestore && stateMachine_.TurnsBack(window);
    const uint64_t id = isRestore ? stateMachine_.BeginRestore(window, nowMs, std::move(cb)) :
                                    stateMachine_.BeginMinimize(window, nowMs, std::move(cb), waitForCover, waitForCover, coverTimeoutMs);
    // The window's flight under way goes on (turned back, or already pouring out): no second one (#300).
    if (const auto it = std::ranges::find_if(hwFlights_, [id](const HardwareFlight& hf) { return hf.id == id; }); it != hwFlights_.end()) {
        if (turns) {
            it->isRestore = it->turned = true;
            const double startMs = stateMachine_.FlightStartMs(id);
            it->phaseStartMs = startMs > 0.0 ? startMs : nowMs;
        }
        PublishHardwareFlights();
        return;
    }
    hwFlights_.push_back(HardwareFlight{id, hit.pictureId, hit.picture, hit.frame, to, window, isRestore, false, false, nowMs, flightMs_, dissolveMs_});
    hwFlights_.back().launchedMs = nowMs;
    if (window && dock_)
        hwFlights_.back().dock = dock_(window);
    hwFlights_.back().gated = !isRestore && waitForCover; // over its window until it goes down (Minimizing), or dropped
    if (!isRestore && waitForCover && window && IsWindow(window)) {
        // The bar's minimize goes down under the layer once it covers the window: Windows' own animation
        // stays off for this window until the flight has landed, even when the next of its app's windows
        // going down together takes the hold (Hold) meanwhile.
        AcquireTransitions(window);
        hwFlights_.back().restoreTransitions = true;
    }
    PublishHardwareFlights();
}

void GenieMinimize::PublishHardwareFlights()
{
    if (!hardwareHost_)
        return;
    EnsureOverlayWindow();
    if (hwOverlay_)
        KillTimer(hwOverlay_, kHwIdleTimer);

    const RECT bounds = HardwareFlightBounds();
    if (hwFlights_.empty() || IsRectEmpty(&bounds)) {
        hardwareHost_->SubmitGenieFlights(GenieSceneSnapshot{0, hardwareEpoch_, hwOverlay_, {}, {}});
        if (hwOverlay_)
            SetTimer(hwOverlay_, kHwIdleTimer, kIdleMs, nullptr);
        return;
    }
    PlaceOverlay(bounds);

    const std::vector<GenieFlightFrame> frames = stateMachine_.ActiveFrames();
    GenieSceneSnapshot scene{0, hardwareEpoch_, hwOverlay_, bounds, {}};
    scene.flights.reserve(hwFlights_.size());
    for (HardwareFlight& hf : hwFlights_) {
        const auto frameIt = std::ranges::find_if(frames, [&](const GenieFlightFrame& fr) { return fr.id == hf.id; });
        if (frameIt == frames.end() || !hf.picture || !hf.picture->ok || hf.picture->image.Empty())
            continue;
        GenieFlightDraw flightDraw{hf.id,
                                   hf.pictureId,
                                   std::shared_ptr<const IconImage>(hf.picture, &hf.picture->image),
                                   hf.picture->width,
                                   hf.picture->height,
                                   kPicturePad,
                                   hf.from,
                                   hf.to,
                                   frameIt->phase,
                                   hf.isRestore,
                                   hf.phaseStartMs};
        flightDraw.flightMs = hf.flightMs;
        flightDraw.dissolveMs = hf.dissolveMs;
        flightDraw.direction = GenieDirectionToward(hf.from, hf.to, hf.dock);
        flightDraw.inferDirection = false;
        scene.flights.push_back(std::move(flightDraw));
    }
    hardwareHost_->SubmitGenieFlights(std::move(scene));
}

void GenieMinimize::TickHardwareFlights(double nowMs)
{
    if (!hardwareHost_ || hwFlights_.empty()) {
        if (hwOverlay_)
            KillTimer(hwOverlay_, kStateTimer);
        return;
    }
    const std::vector<GenieFlightFrame> before = stateMachine_.ActiveFrames();
    for (const GenieFlightFrame& fr : before) {
        if (fr.phase != GenieFlightPhase::RestoreHolding || fr.restoreObserved)
            continue;
        auto it = std::ranges::find_if(hwFlights_, [&](const HardwareFlight& hf) { return hf.id == fr.id; });
        if (it == hwFlights_.end())
            continue;
        if (!it->holdPrimed) {
            it->holdPrimed = true;
            continue;
        }
        // Up again under its picture: the picture dissolves into it once it is seen drawn (a browser comes up
        // blank for a moment, and dissolving into that showed an empty window) and a bar giving way to it
        // has gone. Looked at with a small picture of it, again every kDrawnProbeMs while it is blank.
        // Looked at as soon as it is up, while the bar still goes, so the picture waits for whichever is later.
        const bool gone = !IsWindow(it->window);
        if (!gone && (!IsWindowVisible(it->window) || IsIconic(it->window) || IsWindowCloaked(it->window)))
            continue;
        if (!gone && !it->drawn) {
            if (!it->probing && nowMs >= it->probeAtMs) {
                it->probing = true;
                ++it->probes;
                snapshots_.Request(it->window, 32, 32, 0, 0, true);
            }
            continue;
        }
        if (nowMs < it->clearAtMs)
            continue;
        Log(L"genie: restore of %p drawn, %.0f ms after it was told to come up (%d look%s)", it->window, nowMs - it->askedAtMs, it->probes,
            it->probes == 1 ? L"" : L"s");
        stateMachine_.NotifyRestoreContentObserved(fr.id, nowMs);
    }

    // A covered window gone down without its minimize event (or before it): its flight starts. One still up
    // a while after: the app did not minimize it, and its picture is taken away.
    for (HardwareFlight& hf : hwFlights_) {
        if (!hf.gated || hf.confirmed)
            continue;
        const bool up = IsWindow(hf.window) && IsWindowVisible(hf.window) && !IsIconic(hf.window) && !IsWindowCloaked(hf.window);
        if (!up) {
            hf.confirmed = true;
            Log(L"genie: %p went down %.0f ms after its picture was put over it (seen down)", hf.window, nowMs - hf.launchedMs);
            stateMachine_.NotifyWindowDown(hf.window, nowMs);
        } else if (nowMs - hf.launchedMs >= kGateGraceMs) {
            hf.confirmed = true;
            Log(L"genie: %p stayed up under its picture %.0f ms; the picture is taken away", hf.window, nowMs - hf.launchedMs);
            stateMachine_.Cancel(hf.id);
        }
    }
    const std::vector<std::function<void()>> due = stateMachine_.Tick(nowMs);
    const std::vector<GenieFlightFrame> after = stateMachine_.ActiveFrames();
    bool needRepublish = false;
    std::vector<uint64_t> landed; // out of the icon this tick: their windows are told to come up below
    for (HardwareFlight& hf : hwFlights_) {
        const auto prevIt = std::ranges::find_if(before, [&](const GenieFlightFrame& fr) { return fr.id == hf.id; });
        const auto nextIt = std::ranges::find_if(after, [&](const GenieFlightFrame& fr) { return fr.id == hf.id; });
        if (nextIt == after.end()) {
            needRepublish = true;
            continue;
        }
        if (prevIt == before.end() || prevIt->phase != nextIt->phase) {
            needRepublish = true;
            hf.phaseStartMs = nowMs;
            if (nextIt->phase == GenieFlightPhase::RestoreHolding && hf.window && IsWindow(hf.window) && !hf.restoreTransitions) {
                AcquireTransitions(hf.window);
                hf.restoreTransitions = true;
            }
            // Out of its icon, about to come up maximized over a bar: the bar goes now, under the picture,
            // and the picture waits for it, so the window shows whole, never its bottom strip a moment later.
            if (nextIt->phase == GenieFlightPhase::RestoreHolding && hf.window && IsWindow(hf.window)) {
                if (land_)
                    hf.clearAtMs = nowMs + land_(hf.window);
                landed.push_back(hf.id);
            }
            if (nextIt->phase == GenieFlightPhase::Dissolving && hf.isRestore && !hf.drawn && hf.window && IsWindow(hf.window))
                Log(L"genie: restore of %p not seen drawn %.0f ms after it was told to come up (%d look%s); its picture dissolves", hf.window,
                    nowMs - hf.askedAtMs, hf.probes, hf.probes == 1 ? L"" : L"s");
        }
    }
    for (const auto& cb : due)
        cb();
    // The restore steps just run can wait on the app (a busy browser takes its time to come up): each
    // picture's hold counts from when its window was told, so a slow app does not lose its picture at once.
    // (By id: a restore step waiting on its app can let other events in, and those can change the flights.)
    for (const uint64_t id : landed) {
        const auto hf = std::ranges::find_if(hwFlights_, [id](const HardwareFlight& f) { return f.id == id; });
        if (hf == hwFlights_.end())
            continue;
        hf->askedAtMs = ClockMs();
        stateMachine_.RestoreAsked(hf->window, hf->askedAtMs);
        Log(L"genie: restore of %p out of its icon; told to come up in %.0f ms%s", hf->window, hf->askedAtMs - nowMs,
            hf->clearAtMs > nowMs ? L", the bar under it goes" : L"");
    }

    for (auto it = hwFlights_.begin(); it != hwFlights_.end();) {
        if (std::ranges::any_of(after, [&](const GenieFlightFrame& fr) { return fr.id == it->id; })) {
            ++it;
            continue;
        }
        if ((!it->isRestore || it->turned) && it->window == held_)
            Release(it->window);
        if (it->restoreTransitions) {
            it->restoreTransitions = false;
            ReleaseTransitions(it->window, !(skip_ && skip_(it->window)));
        }
        it = hwFlights_.erase(it);
        needRepublish = true;
    }
    if (hwFlights_.empty() && hwOverlay_)
        KillTimer(hwOverlay_, kStateTimer);
    if (needRepublish)
        PublishHardwareFlights();
}

void GenieMinimize::OnHardwareFramePresented(uint64_t flightId, uint64_t epoch, bool pourFinished)
{
    if (!hardwareHost_ || epoch != hardwareEpoch_)
        return;
    double nowMs = ClockMs();
    if (auto it = std::ranges::find_if(hwFlights_, [flightId](const HardwareFlight& hf) { return hf.id == flightId; }); it != hwFlights_.end()) {
        if (!it->framed) {
            it->framed = true;
            Log(L"genie: %s of %p, first frame %.0f ms after it began", it->isRestore ? L"restore" : L"minimize", it->window, nowMs - it->launchedMs);
            // An auto-hidden bar comes up now, not as the flight begins: its thread draws the flight too, and
            // waking it and sliding the bar in first left the window gone a few frames before the picture showed.
            Rise(it->window);
        }
        stateMachine_.NotifyCoverPresented(flightId, nowMs);
        if (pourFinished)
            nowMs = std::max(nowMs, it->phaseStartMs + it->flightMs);
    }
    TickHardwareFlights(nowMs);
}

void GenieMinimize::OnHardwareDeviceLost(uint64_t epoch)
{
    if (epoch != hardwareEpoch_)
        return;
    Log(L"genie: hardware device lost; completing pending callbacks safely");
    CancelHardwareFlights();
}

void GenieMinimize::CancelHardwareFlights()
{
    for (const auto& cb : DrainHardwareFlights())
        cb();
}

// Software fallback (no hardware host): the flights painted on GenieMinimize's own surface.
void GenieMinimize::Launch(Flight f)
{
    f.key = L"genie|" + std::to_wstring(++flightGen_);
    f.flightMs = flightMs_;
    f.dissolveMs = dissolveMs_;
    if (f.window && dock_)
        f.dock = dock_(f.window);
    flights_.push_back(std::move(f));
    Arm(flights_.back().from);
    const RECT origin = surface_.Rect();
    const float s = surface_.Scale();
    const float maxW = float(origin.right - origin.left) / s, maxH = float(origin.bottom - origin.top) / s;
    D2D1_RECT_F area = D2D1::RectF(1e9f, 1e9f, -1e9f, -1e9f);
    for (const Flight& g : flights_)
        for (const RECT& r : {g.from, g.to})
            area = D2D1::RectF(std::min(area.left, float(r.left - origin.left) / s), std::min(area.top, float(r.top - origin.top) / s),
                               std::max(area.right, float(r.right - origin.left) / s), std::max(area.bottom, float(r.bottom - origin.top) / s));
    area =
        D2D1::RectF(std::clamp(area.left, 0.f, maxW), std::clamp(area.top, 0.f, maxH), std::clamp(area.right, 0.f, maxW), std::clamp(area.bottom, 0.f, maxH));
    if (area.right > area.left && area.bottom > area.top)
        surface_.SetRegion(area);
    else
        surface_.SetRegionNone();
    surface_.Invalidate();
}

// Out of the icon and landed: the window comes back under its picture, without an animation of its own.
void GenieMinimize::RunRestores()
{
    std::vector<std::function<void()>> due;
    for (Flight& f : flights_)
        if (f.restoreDue && f.restore) {
            std::function<void()> restore = std::exchange(f.restore, nullptr);
            if (f.window && IsWindow(f.window)) {
                if (!f.restoreTransitions) {
                    AcquireTransitions(f.window);
                    f.restoreTransitions = true;
                }
                due.push_back(std::move(restore));
            }
        }
    for (const auto& restore : due)
        restore();
}

void GenieMinimize::Paint(Canvas& c)
{
    for (auto it = flights_.begin(); it != flights_.end();) {
        if (PaintOne(c, *it)) {
            if (it->restoreTransitions) {
                it->restoreTransitions = false;
                ReleaseTransitions(it->window, !(skip_ && skip_(it->window)));
            }
            surface_.ForgetImage(it->key);
            it = flights_.erase(it);
        } else {
            ++it;
        }
    }
    if (!flights_.empty()) {
        c.Continue();
    } else {
        surface_.SetRegionNone();
        SetTimer(surface_.Hwnd(), kIdleTimer, kIdleMs, nullptr);
    }
}

bool GenieMinimize::PaintOne(Canvas& c, Flight& f)
{
    if (f.startMs <= 0) {
        f.startMs = c.now;
        Log(L"genie: %s of %p, first frame %.0f ms after it began", f.restore ? L"restore" : L"minimize", f.window, c.now - eventMs_);
    }
    const double ms = c.now - f.startMs;
    const double flightMs = std::max(1.0, f.flightMs);
    const double dissolveMs = std::max(1.0, f.dissolveMs);
    const float t = float(std::clamp(ms / flightMs, 0.0, 1.0));
    if (!f.restore && !f.restoreDue) {
        PaintFlight(c, f, t, 1);
        return t >= 1;
    }
    if (t >= 1 && !f.restoreDue) {
        f.restoreDue = true;
        PostMessageW(surface_.Hwnd(), WM_GENIE_RESTORE, 0, 0);
    }
    const float fade = 1 - GenieSmoothStep(float(flightMs + kHoldMs), float(flightMs + kHoldMs + dissolveMs), float(ms));
    PaintFlight(c, f, 1 - t, fade);
    return ms >= flightMs + kHoldMs + dissolveMs && !f.restore;
}

void GenieMinimize::PaintFlight(Canvas& c, const Flight& f, float t, float alpha)
{
    PaintGenieSoftwareFlight(c, surface_.Rect(), f.key, *f.picture, f.from, f.to, t, alpha, kRows, f.dock);
}

} // namespace atrium
