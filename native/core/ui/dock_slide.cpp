#include "ui/dock_slide.h"

#include "clock.h"
#include "frame_thread.h"
#include "log.h"
#include "ui/stage_arrange.h"
#include "ui/stage_motion.h"
#include "ui/popup_theme.h"
#include "ui/window_place.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace wuyou {

namespace {

constexpr wchar_t kClass[] = L"WuYou.DockSlide";
constexpr UINT kMoveFlags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS;
constexpr int kSeenFrames = 2;     // after so many frames a change is on the screen
constexpr double kPartMs = 120;    // the window goes aside under its picture; longer, and the picture sets off all the same
constexpr double kLandMs = 400;    // and it comes back under it
constexpr double kStepMs = 34;     // a frame that took longer: the picture goes on from there rather than jumps
constexpr double kLeaveMs = 280, kNarrowerMs = 160, kNarrowerMost = 3; // over the edge; from a larger size longer, up to so many times that way
constexpr DWORD kNoFrameMs = 8;    // DWM gives no frames (the screen is off)
constexpr DWORD kIdleMs = 60'000;   // nothing to move: until it is told to (or a look around once a minute)

LRESULT CALLBACK FrameProc(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    switch (msg) {
    case WM_NCCALCSIZE: return 0; // all of it is the picture; the corners and the shadow are DWM's
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    default: return DefWindowProcW(h, msg, w, l);
    }
}

void Put(HWND h, const RECT& frame)
{
    RECT window{}, is{};
    RECT to = frame;
    if (GetWindowRect(h, &window) && FrameOf(h, is))
        to = RECT{frame.left + window.left - is.left, frame.top + window.top - is.top, frame.right + window.right - is.right,
                  frame.bottom + window.bottom - is.bottom};
    SetWindowPos(h, nullptr, to.left, to.top, to.right - to.left, to.bottom - to.top, kMoveFlags);
}

// A maximized one is an ordinary one first, somewhere under its picture.
void Unzoom(HWND h, const RECT& seen, SIZE size)
{
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!GetWindowPlacement(h, &wp))
        return;
    wp.showCmd = SW_SHOWNOACTIVATE;
    wp.flags = WPF_ASYNCWINDOWPLACEMENT;
    const LONG w = std::min(size.cx, seen.right - seen.left), t = std::min(size.cy, seen.bottom - seen.top);
    wp.rcNormalPosition = RECT{seen.left, seen.top, seen.left + w, seen.top + t};
    SetWindowPlacement(h, &wp);
}

unsigned long long ScreenFrames()
{
    DWM_TIMING_INFO info{};
    info.cbSize = sizeof(info);
    return SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &info)) ? info.cFrame : 0;
}

bool SamePlace(const RECT& a, const RECT& b) { return std::abs(a.left - b.left) <= 2 && std::abs(a.top - b.top) <= 2; }

} // namespace

float DockSlideEase(float t, bool in)
{
    t = std::clamp(t, 0.f, 1.f);
    if (!in)
        return t < 0.5f ? 4 * t * t * t : 1 - 4 * (1 - t) * (1 - t) * (1 - t);
    const float left = 1 - t;
    return 1 - left * left * left * left;
}

RECT DockSlideAt(const RECT& from, const RECT& to, float t, bool in)
{
    const float e = DockSlideEase(t, in);
    const auto at = [e](LONG a, LONG b) { return a + LONG(std::lround(float(b - a) * e)); };
    const LONG left = at(from.left, to.left), top = at(from.top, to.top);
    // Its size goes on its own: rounded with the place, one that only moves would be a pixel wider now and then.
    return RECT{left, top, left + at(from.right - from.left, to.right - to.left), top + at(from.bottom - from.top, to.bottom - to.top)};
}

float DockLeaveEase(float t)
{
    t = std::clamp(t, 0.f, 1.f);
    return t * t * (2 - t); // from rest, and still moving as it is over the edge
}

double DockLeaveMs(const RECT& from, const RECT& by, const RECT& to)
{
    const bool right = to.left >= by.left;
    const double narrower = right ? by.left - from.left : from.right - by.right, over = right ? to.left - by.left : by.right - to.right;
    return kLeaveMs + kNarrowerMs * std::clamp(narrower / std::max(1.0, over * kNarrowerMost), 0.0, 1.0);
}

RECT DockLeaveAt(const RECT& from, const RECT& by, const RECT& to, double elapsed, double ms)
{
    const float e = DockLeaveEase(ms > 0 ? float(elapsed / ms) : 1.f);
    const bool right = to.left >= by.left;
    const auto side = [right](const RECT& r) { return right ? r.left : r.right; };
    const LONG at = side(from) + LONG(std::lround(float(side(to) - side(from)) * e)), narrower = side(by) - side(from);
    // How far it is on its way to its size there; one that is as narrow already changes along the whole way.
    const bool gets = right ? narrower > 0 : narrower < 0;
    const float part = gets ? std::clamp(float(at - side(from)) / float(narrower), 0.f, 1.f) : e;
    const auto mixed = [part](LONG a, LONG b) { return a + LONG(std::lround(float(b - a) * part)); };
    const LONG width = mixed(from.right - from.left, by.right - by.left), height = mixed(from.bottom - from.top, by.bottom - by.top);
    const LONG top = mixed(from.top, by.top) + LONG(std::lround(float(to.top - by.top) * e));
    // While it gets narrower its other side goes from where it is to where it is docked.
    const LONG other = gets && part < 1 ? (right ? mixed(from.right, by.right) : mixed(from.left, by.left)) : right ? at + width : at - width;
    return right ? RECT{at, top, other, top + height} : RECT{other, top, at, top + height};
}

struct DockSlide::Job {
    Way way;
    HWND frame = nullptr;
    HTHUMBNAIL picture = nullptr;
    Phase phase = Phase::Cover;
    RECT at{}, source{};      // as shown
    double since = 0, last = 0, gone = 0;
    int frames = 0;
    bool sent = false, unzoomed = false;
    double began = 0, longest = 0; // told to go; the longest between two steps of its slide
    int steps = 0;
    unsigned long long screen = 0; // frames of the screen Windows had made as it set off

    void Close()
    {
        if (picture)
            DwmUnregisterThumbnail(std::exchange(picture, nullptr));
        if (frame)
            DestroyWindow(std::exchange(frame, nullptr));
    }
};

DockSlide::DockSlide(HWND notify, UINT message) : notify_(notify), message_(message), wake_(CreateEventW(nullptr, FALSE, FALSE, nullptr))
{
    thread_ = std::thread([this] { Run(); });
}

DockSlide::~DockSlide()
{
    {
        std::lock_guard lock(lock_);
        stop_ = true;
    }
    SetEvent(wake_);
    thread_.join();
    CloseHandle(wake_);
}

void DockSlide::Go(const Way& way)
{
    {
        std::lock_guard lock(lock_);
        std::erase_if(orders_, [&](const Way& o) { return o.window == way.window; });
        orders_.push_back(way);
        moving_.insert(way.window);
        failed_.erase(way.window);
    }
    SetEvent(wake_);
}

void DockSlide::Stop(HWND window)
{
    {
        std::lock_guard lock(lock_);
        failed_.erase(window);
        if (!moving_.erase(window))
            return;
        std::erase_if(orders_, [&](const Way& o) { return o.window == window; });
        Way stop;
        stop.window = window;
        stop.ms = -1;
        orders_.push_back(stop);
    }
    SetEvent(wake_);
}

bool DockSlide::Moving(HWND window) const
{
    std::lock_guard lock(lock_);
    return moving_.contains(window);
}

bool DockSlide::Failed(HWND window)
{
    std::lock_guard lock(lock_);
    return failed_.erase(window) > 0;
}

void DockSlide::Done(HWND window, bool failed)
{
    {
        std::lock_guard lock(lock_);
        if (std::ranges::any_of(orders_, [&](const Way& o) { return o.window == window; }))
            return; // told another way meanwhile
        moving_.erase(window);
        if (failed)
            failed_.insert(window);
    }
    PostMessageW(notify_, message_, 0, 0);
}

void DockSlide::Run()
{
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = FrameProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kClass;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);
    FrameThread();
    bool boosted = false;
    const auto boost = [&](bool on) {
        if (std::exchange(boosted, on) != on)
            HoldCompositorBoost(on);
    };
    for (;;) {
        boost(!jobs_.empty());
        if (jobs_.empty())
            MsgWaitForMultipleObjects(1, &wake_, FALSE, kIdleMs, QS_ALLINPUT);
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            DispatchMessageW(&msg);
        {
            std::lock_guard lock(lock_);
            if (stop_)
                break;
        }
        Obey();
        if (jobs_.empty())
            continue;
        const double now = ClockMs();
        std::erase_if(jobs_, [&](Job& job) {
            if (Step(job, now))
                return false;
            job.Close();
            Done(job.way.window, false);
            return true;
        });
        if (jobs_.empty())
            continue;
        if (!WaitFrame())
            MsgWaitForMultipleObjects(1, &wake_, FALSE, kNoFrameMs, QS_ALLINPUT);
    }
    boost(false);
    for (Job& job : jobs_) {
        if (IsWindow(job.way.window) && !IsIconic(job.way.window) && !IsZoomed(job.way.window))
            Put(job.way.window, job.way.to);
        job.Close();
    }
    jobs_.clear();
    UnregisterClassW(kClass, wc.hInstance);
}

void DockSlide::Obey()
{
    std::vector<Way> orders;
    {
        std::lock_guard lock(lock_);
        orders.swap(orders_);
    }
    for (Way& way : orders) {
        const auto old = std::ranges::find_if(jobs_, [&](const Job& j) { return j.way.window == way.window; });
        if (way.ms < 0) {
            if (old != jobs_.end()) {
                old->Close();
                jobs_.erase(old);
            }
            continue;
        }
        RECT is{};
        const bool there = FrameOf(way.window, is);
        if (old != jobs_.end()) { // turned on its way: on from where it is seen
            const Phase was = old->phase;
            way.from = old->at;
            old->way = way;
            old->since = old->last = ClockMs();
            old->gone = 0;
            if (was == Phase::Slide || was == Phase::Land) {
                old->phase = was == Phase::Slide ? Phase::Slide : Phase::Cover; // landing: it is under its picture again
                old->sent = old->unzoomed = false;
                if (was == Phase::Slide && there && (is.right - is.left != way.aside.right - way.aside.left || !SamePlace(is, way.aside)))
                    Put(way.window, way.aside);
            }
            continue;
        }
        Job job;
        const bool aside = there && !MonitorFromRect(&is, MONITOR_DEFAULTTONULL);
        const bool seen = !IsRectEmpty(&way.from); // else where it is
        if (!seen)
            way.from = is;
        if (aside) {
            job.phase = Phase::Slide;
            if (!StageNearRect(is, way.aside, 2)) // its size, or its place there, is another now
                Put(way.window, way.aside), way.from = seen ? way.from : way.aside;
        }
        job.way = way;
        if (!there || !Open(job)) {
            job.Close();
            Done(way.window, true);
            continue;
        }
        jobs_.push_back(std::move(job));
    }
}

bool DockSlide::Open(Job& job)
{
    const RECT& at = job.way.from;
    job.frame = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP, kClass, L"", WS_POPUP | WS_THICKFRAME, at.left,
                                at.top, at.right - at.left, at.bottom - at.top, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!job.frame)
        return false;
    const BOOL off = TRUE;
    DwmSetWindowAttribute(job.frame, DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof(off));
    const int round = 2; // DWMWA_WINDOW_CORNER_PREFERENCE: as the window's own
    DwmSetWindowAttribute(job.frame, 33, &round, sizeof(round));
    const MARGINS shadow{1, 1, 1, 1};
    DwmExtendFrameIntoClientArea(job.frame, &shadow);
    if (const HRESULT hr = DwmRegisterThumbnail(job.frame, job.way.window, &job.picture); FAILED(hr)) {
        job.picture = nullptr;
        Log(L"dock slide: no picture of %p (0x%08lX)", job.way.window, static_cast<unsigned long>(hr));
        return false;
    }
    job.since = job.last = job.began = ClockMs();
    Show(job, at);
    SetWindowPos(job.frame, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    return true;
}

void DockSlide::Show(Job& job, const RECT& at)
{
    SIZE size{};
    RECT source = job.source;
    if (SUCCEEDED(DwmQueryThumbnailSourceSize(job.picture, &size)) && size.cx > 0 && size.cy > 0)
        source = SourceOf(job.way.window, size);
    // Still larger than its place (it was maximized): cut, not squeezed.
    source.right = std::min(source.right, source.left + std::max<LONG>(1, at.right - at.left));
    source.bottom = std::min(source.bottom, source.top + std::max<LONG>(1, at.bottom - at.top));
    const bool sized = at.right - at.left != job.at.right - job.at.left || at.bottom - at.top != job.at.bottom - job.at.top;
    if (sized || !EqualRect(&source, &job.source)) {
        DWM_THUMBNAIL_PROPERTIES p{};
        p.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
        p.rcDestination = RECT{0, 0, at.right - at.left, at.bottom - at.top};
        p.rcSource = source;
        p.opacity = 255;
        p.fVisible = TRUE;
        p.fSourceClientAreaOnly = FALSE;
        DwmUpdateThumbnailProperties(job.picture, &p);
        job.source = source;
    }
    if (!EqualRect(&at, &job.at))
        SetWindowPos(job.frame, nullptr, at.left, at.top, at.right - at.left, at.bottom - at.top,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS | (sized ? 0u : UINT(SWP_NOSIZE)));
    job.at = at;
}

bool DockSlide::Step(Job& job, double now)
{
    const HWND h = job.way.window;
    RECT is{};
    if (!IsWindow(h) || !IsWindowVisible(h) || IsIconic(h) || !FrameOf(h, is))
        return false;
    ++job.frames;
    if (job.phase == Phase::Cover) {
        Show(job, job.at);
        if (job.frames <= kSeenFrames)
            return true;
        job.phase = Phase::Part;
        job.since = now;
        job.sent = false;
    }
    if (job.phase == Phase::Part) {
        if (IsZoomed(h)) {
            if (!std::exchange(job.unzoomed, true))
                Unzoom(h, job.at, SIZE{job.way.aside.right - job.way.aside.left, job.way.aside.bottom - job.way.aside.top});
        } else if (!std::exchange(job.sent, true)) {
            Put(h, job.way.aside);
        }
        Show(job, job.at);
        if (!(job.sent && SamePlace(is, job.way.aside)) && now - job.since < kPartMs)
            return true;
        job.phase = Phase::Slide;
        job.way.from = job.at;
        job.gone = 0;
        job.last = now;
    }
    if (job.phase == Phase::Slide) {
        if (job.steps++ == 0) {
            job.last = now; // the way begins with the first step seen
            job.screen = ScreenFrames();
        }
        job.longest = std::max(job.longest, now - job.last);
        job.gone += std::clamp(now - job.last, 0.0, kStepMs);
        job.last = now;
        const float t = job.way.ms > 0 ? float(job.gone / job.way.ms) : 1.f;
        const RECT at = t >= 1 ? job.way.to : DockSlideAt(job.way.from, job.way.to, t, job.way.in);
        Show(job, at);
        if (!EqualRect(&at, &job.way.to))
            return true;
        Log(L"dock slide: %p %s in %.0f ms, %d steps, the longest %.1f ms, %llu frames of the screen", h, job.way.in ? L"in" : L"out", now - job.began,
            job.steps, job.longest, ScreenFrames() - job.screen);
        if (!job.way.in)
            return false; // outside, where its window is
        Put(h, job.way.to);
        job.phase = Phase::Land;
        job.since = now;
        job.frames = 0;
        return true;
    }
    // The window comes under its picture; once it is seen there, the picture goes.
    Show(job, job.at);
    if (!SamePlace(is, job.way.to) && now - job.since < kLandMs)
        job.frames = 0;
    return job.frames <= kSeenFrames;
}

} // namespace wuyou
