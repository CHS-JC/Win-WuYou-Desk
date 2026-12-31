#include "ui/popup_theme.h"

#include "bar_edge.h"
#include "clock.h"
#include "frame_thread.h"
#include "log.h"
#include "performance.h"
#include "render/glass_panel.h"
#include "shell/patient_call.h"

#include <dwmapi.h>
#include <shellscalingapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <utility>

namespace wuyou {

namespace {

D2D1_COLOR_F Rgba(uint32_t rgb, float a) { return D2D1::ColorF(rgb, a); }

uint32_t g_tint = 0xFFFFFF;
double g_transparency = 0.95;
float g_corner = 30;

// Windows 11's compositor clock (dcomp.dll, build 22000 on), looked up at run time.
HMODULE Dcomp()
{
    static const HMODULE module = LoadLibraryW(L"dcomp.dll");
    return module;
}
using BoostClockFn = HRESULT(WINAPI*)(BOOL);
using WaitClockFn = DWORD(WINAPI*)(UINT, const HANDLE*, DWORD);
BoostClockFn BoostClock()
{
    static const auto fn = Dcomp() ? reinterpret_cast<BoostClockFn>(GetProcAddress(Dcomp(), "DCompositionBoostCompositorClock")) : nullptr;
    return fn;
}
WaitClockFn WaitClock()
{
    static const auto fn = Dcomp() ? reinterpret_cast<WaitClockFn>(GetProcAddress(Dcomp(), "DCompositionWaitForCompositorClock")) : nullptr;
    return fn;
}

std::mutex g_boostMutex;
int g_boostHolds = 0;
bool g_boosted = false, g_boostLogged = false;

// The boost is let go this long after the last frame wanted (a new animation soon after keeps it).
constexpr auto kBoostLingerMs = std::chrono::milliseconds(400);

// The compositor's clock as the frame pump sees it: its last tick (ClockMs) and its period (ms, read again every
// kPeriodEveryMs). FrameTime counts on from that tick for at most kTickFreshMs.
std::atomic<double> g_tickMs{0}, g_periodMs{0};
constexpr double kPeriodEveryMs = 500, kTickFreshMs = 250;
// How long a tick is waited for: while they come, a missing one costs an animation no more than two or three frames.
constexpr DWORD kTickMs = 100, kTickSoonMs = 20;

} // namespace

void HoldCompositorBoost(bool hold)
{
    const BoostClockFn boost = BoostClock();
    if (!boost)
        return;
    std::lock_guard g(g_boostMutex);
    g_boostHolds = std::max(0, g_boostHolds + (hold ? 1 : -1));
    const bool on = g_boostHolds > 0 && (g_boosted || !Lean());
    if (on == g_boosted)
        return;
    g_boosted = on;
    const HRESULT hr = boost(on ? TRUE : FALSE);
    if (!g_boostLogged || FAILED(hr)) {
        g_boostLogged = true;
        Log(L"frames: compositor clock boost %s (0x%08X), compositor at %.0f Hz", on ? L"on" : L"off", unsigned(hr), CompositorRate());
    }
}

void SetCorner(float dip) { g_corner = dip; }
float Corner(float height) { return std::min(g_corner, height / 2); }
float InnerCorner(float pad, float height) { return std::clamp(g_corner - pad, 4.f, std::max(4.f, height / 2)); }

double FrameTime(double nowMs)
{
    const double tick = g_tickMs.load(std::memory_order_relaxed), period = g_periodMs.load(std::memory_order_relaxed);
    if (tick <= 0 || period < 2 || period > 60 || nowMs < tick - 1 || nowMs - tick > kTickFreshMs)
        return nowMs;
    return tick + (std::floor(std::max(nowMs - tick, 0.0) / period) + 1) * period;
}

double FrameStepCap()
{
    const double period = g_periodMs.load(std::memory_order_relaxed);
    return period >= 2 && period <= 60 ? std::max(2.5 * period * FrameStep(1000 / period), 20.0) : 50.0;
}

bool WaitFrame()
{
    for (int left = FrameStep(CompositorRate()); left > 0; --left) {
        const double before = ClockMs();
        if (FAILED(DwmFlush()) || ClockMs() - before <= 0.5)
            return false;
    }
    return true;
}

bool ClockTicks() { return ClockMs() - g_tickMs.load(std::memory_order_relaxed) <= kTickFreshMs; }

void NotePace(int frames, double ms)
{
    static FramePace pace; // the UI thread's
    const double rate = CompositorRate();
    const int was = pace.step;
    pace.Ended(frames, ms, rate, FrameStep(rate), ClockMs());
    if (pace.step == was)
        return;
    g_paceStep.store(pace.step, std::memory_order_relaxed);
    Log(L"frames: every %d. of %.0f a second from now on, evenly", pace.step, rate);
}

double CompositorRate()
{
    DWM_TIMING_INFO info{};
    info.cbSize = sizeof(info);
    if (FAILED(DwmGetCompositionTimingInfo(nullptr, &info)) || info.rateRefresh.uiDenominator == 0)
        return 0;
    return double(info.rateRefresh.uiNumerator) / double(info.rateRefresh.uiDenominator);
}

float PopupScale(RECT bar)
{
    HMONITOR mon = MonitorFromRect(&bar, MONITOR_DEFAULTTOPRIMARY);
    UINT dpi = 96, dpiY = 96;
    GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dpi, &dpiY);
    return float(dpi) / 96.f;
}

RECT PopupRect(RECT bar, D2D1_SIZE_F sizeDip, PopupAlign align)
{
    HMONITOR mon = MonitorFromRect(&bar, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    const RECT& wa = mi.rcWork;
    const float s = PopupScale(bar);
    const int w = int(std::lround(sizeDip.width * s));
    const int h = int(std::lround(sizeDip.height * s));
    const int gap = int(std::lround(kPopupGapDip * s));
    const BarEdge edge = EdgeOf(bar);
    if (Vertical(edge)) {
        int top = int(wa.top + wa.bottom - h) / 2;
        if (align == PopupAlign::Left)
            top = int(bar.top);
        else if (align == PopupAlign::Right)
            top = int(bar.bottom) - h;
        top = std::max(int(wa.top) + gap, std::min(top, int(wa.bottom) - gap - h));
        const int bottom = std::min(int(wa.bottom) - gap, top + h);
        if (edge == BarEdge::Left) {
            const int left = std::max(int(wa.left) + gap, int(bar.right) + gap);
            return RECT{left, top, std::min(int(wa.right) - gap, left + w), bottom};
        }
        const int right = std::min(int(wa.right) - gap, int(bar.left) - gap);
        return RECT{std::max(int(wa.left) + gap, right - w), top, right, bottom};
    }
    int left = align == PopupAlign::Left ? int(bar.left) : align == PopupAlign::Right ? int(bar.right) - w : int(wa.left + wa.right - w) / 2;
    left = std::max(int(wa.left) + gap, std::min(left, int(wa.right) - gap - w));
    const int right = std::min(int(wa.right) - gap, left + w);
    if (edge == BarEdge::Top) {
        const int top = std::max(int(wa.top) + gap, int(bar.bottom) + gap);
        return RECT{left, top, right, std::min(int(wa.bottom) - gap, top + h)};
    }
    const int bottom = std::min(int(wa.bottom) - gap, int(bar.top) - gap);
    return RECT{left, std::max(int(wa.top) + gap, bottom - h), right, bottom};
}

POINT PopupAnchor(RECT bar, RECT rect)
{
    switch (EdgeOf(bar)) {
    case BarEdge::Top: return {(rect.left + rect.right) / 2, rect.bottom};
    case BarEdge::Left: return {rect.right, (rect.top + rect.bottom) / 2};
    case BarEdge::Right: return {rect.left, (rect.top + rect.bottom) / 2};
    default: return {(rect.left + rect.right) / 2, rect.top};
    }
}

POINT PopupOrigin(RECT bar, RECT popup, RECT anchor)
{
    const BarEdge edge = EdgeOf(bar);
    const POINT a = PopupAnchor(bar, anchor);
    if (Vertical(edge)) {
        const LONG y = anchor.bottom > anchor.top ? a.y : popup.top + (popup.bottom - popup.top) / 6;
        return {edge == BarEdge::Left ? popup.left : popup.right, y};
    }
    const LONG x = anchor.right > anchor.left ? a.x : popup.left + (popup.right - popup.left) / 6;
    return {x, edge == BarEdge::Top ? popup.top : popup.bottom};
}

FramePump& FramePump::Get()
{
    static FramePump pump;
    return pump;
}

FramePump::~FramePump() { Shutdown(); }

void FramePump::Want(HWND h)
{
    std::lock_guard g(mutex_);
    if (wanting_.empty())
        wantedAt_ = ClockMs();
    if (std::ranges::find(wanting_, h) == wanting_.end())
        wanting_.push_back(h);
    painter_ = GetCurrentThreadId();
    if (!thread_.joinable())
        thread_ = std::thread([this] { Run(); });
    cv_.notify_one();
}

void FramePump::Shutdown()
{
    {
        std::lock_guard g(mutex_);
        stop_ = true;
        wanting_.clear();
    }
    cv_.notify_one();
    if (thread_.joinable())
        thread_.join();
    std::lock_guard g(mutex_);
    stop_ = false;
}

void FramePump::Boost(bool on)
{
    boosted_ = on;
    HoldCompositorBoost(on);
    if (HANDLE painter = OpenThread(THREAD_SET_INFORMATION, FALSE, painter_)) {
        SetThreadPriority(painter, on ? THREAD_PRIORITY_ABOVE_NORMAL : THREAD_PRIORITY_NORMAL);
        if (on)
            FastCores(painter);
        CloseHandle(painter);
    }
}

void FramePump::Run()
{
    FrameThread();
    std::vector<HWND> due;
    double periodAt = -kPeriodEveryMs, toldAt = 0;
    const WaitClockFn waitClock = WaitClock();
    const auto wanted = [&] { return stop_ || !wanting_.empty(); };
    for (;;) {
        {
            std::unique_lock g(mutex_);
            // No frame wanted: the boost goes a moment later, unless one is wanted again by then.
            if (boosted_ && !cv_.wait_for(g, kBoostLingerMs, wanted))
                Boost(false);
            cv_.wait(g, wanted);
            if (stop_)
                break;
            if (!boosted_)
                Boost(true);
        }
        // The next tick of the compositor's clock (WAIT_OBJECT_0: no handles given, the clock is the first); none
        // within that time (nothing composed) is a frame all the same. With no clock (before Windows 11, or the display
        // off) the next composition, and failing that a short wait.
        const bool ticks = ClockTicks();
        const double waits = ClockMs();
        DWORD w = waitClock ? waitClock(0, nullptr, ticks ? kTickSoonMs : kTickMs) : WAIT_FAILED;
        bool ticked = w == WAIT_OBJECT_0 || w == WAIT_TIMEOUT;
        bool composed = w == WAIT_OBJECT_0;
        if (!ticked)
            ticked = composed = SUCCEEDED(DwmFlush());
        const double clock = ClockMs() - waits;
        double since = 0;
        if (composed) {
            // A tick of the compositor's clock, now: what FrameTime counts on from.
            const double at = ClockMs();
            if (at - periodAt >= kPeriodEveryMs) {
                const double rate = CompositorRate();
                g_periodMs.store(rate > 0 ? 1000.0 / rate : 0.0, std::memory_order_relaxed);
                periodAt = at;
            }
            g_tickMs.store(at, std::memory_order_relaxed);
            // Not every frame of a fast screen on battery (performance.h): this one passes.
            const double period = g_periodMs.load(std::memory_order_relaxed);
            if (const int step = period > 0 ? FrameStep(1000 / period) : 1; step > 1 && at - toldAt < (step - 0.5) * period)
                continue;
            toldAt = at;
        }
        {
            std::unique_lock g(mutex_);
            if ((!ticked && cv_.wait_for(g, std::chrono::milliseconds(8), [&] { return stop_; })) || stop_)
                break;
            due.swap(wanting_);
            since = wantedAt_;
        }
        NoteCalled(ClockMs(), composed, since, clock);
        for (HWND h : due)
            PostMessageW(h, WM_SURFACE_FRAME, 0, 0);
        due.clear();
    }
    if (boosted_)
        Boost(false);
}

void Theme::SetGlass(uint32_t tint, double transparency)
{
    g_tint = tint;
    g_transparency = transparency;
}

Theme Theme::For(bool darkInk)
{
    // The bar's inks and washes (BarPainter::DrawContent).
    Theme t;
    t.light = darkInk;
    PanelTone tone = PanelToneFor(g_tint, g_transparency);
    t.panel = Rgba(tone.tint, 0.96f);
    const uint32_t wash = darkInk ? 0x000000 : 0xFFFFFF, textRgb = darkInk ? 0x111317 : 0xFFFFFF;
    t.border = Rgba(wash, darkInk ? 0.10f : 0.30f);
    t.text = Rgba(textRgb, darkInk ? 0.92f : 0.96f);
    t.subtext = Rgba(textRgb, darkInk ? 0.66f : 0.76f);
    t.faint = Rgba(textRgb, darkInk ? 0.46f : 0.56f);
    t.hover = Rgba(wash, darkInk ? 0.10f : 0.20f);
    t.press = Rgba(wash, darkInk ? 0.16f : 0.28f);
    t.divider = Rgba(wash, darkInk ? 0.12f : 0.24f);
    t.card = Rgba(wash, darkInk ? 0.05f : 0.08f);
    t.cardHot = Rgba(wash, darkInk ? 0.10f : 0.20f);
    t.halo = Rgba(darkInk ? 0xFFFFFF : 0x000000, darkInk ? 0.35f : 0.32f);
    t.accent = Rgba(0x0A84FF, 1);
    t.accentText = Rgba(0xFFFFFF, 1);
    return t;
}

Theme Theme::Mix(float darkInk)
{
    if (darkInk <= 0.001f || darkInk >= 0.999f)
        return For(darkInk >= 0.5f);
    Theme a = For(false), b = For(true), t = b;
    auto mix = [&](D2D1_COLOR_F Theme::* c) {
        const D2D1_COLOR_F &x = a.*c, &y = b.*c;
        t.*c = D2D1::ColorF(x.r + (y.r - x.r) * darkInk, x.g + (y.g - x.g) * darkInk, x.b + (y.b - x.b) * darkInk, x.a + (y.a - x.a) * darkInk);
    };
    for (auto c : {&Theme::border, &Theme::text, &Theme::subtext, &Theme::faint, &Theme::hover, &Theme::press, &Theme::divider, &Theme::card, &Theme::cardHot,
                   &Theme::halo})
        mix(c);
    t.light = darkInk >= 0.5f;
    return t;
}

Theme Theme::Panel()
{
    Theme t = For(PanelToneFor(g_tint, g_transparency).light);
    t.halo = D2D1::ColorF(0, 0, 0, 0); // an opaque panel needs none
    return t;
}

} // namespace wuyou
