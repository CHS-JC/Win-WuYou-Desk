#include "ui/stage_glide.h"

#include "clock.h"
#include "ui/stage_motion.h"

#include <dwmapi.h>

#include <cmath>
#include <utility>

namespace wuyou {

namespace {

constexpr UINT kMoveFlags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS;
constexpr double kOpenMs = 300;   // a maximized window gets this long to become an ordinary one
constexpr double kArriveMs = 400; // the last step: taken by then, or as good as it gets
constexpr auto kNoFrame = std::chrono::milliseconds(8); // DWM gives no frames (the screen is off), or does not wait for one
constexpr UINT kAskMs = 100;

bool FrameOf(HWND h, RECT& frame)
{
    return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))) || GetWindowRect(h, &frame);
}

// Its invisible borders: what its window rectangle has more than its frame, each side as an offset.
RECT BorderOf(HWND h)
{
    RECT window{}, frame{};
    if (!GetWindowRect(h, &window) || !FrameOf(h, frame))
        return RECT{};
    return RECT{window.left - frame.left, window.top - frame.top, window.right - frame.right, window.bottom - frame.bottom};
}

RECT Plus(const RECT& a, const RECT& b) { return RECT{a.left + b.left, a.top + b.top, a.right + b.right, a.bottom + b.bottom}; }

LONG Between(LONG a, LONG b, float t) { return a + LONG(std::lround(float(b - a) * t)); }

} // namespace

StageGlide::StageGlide(HWND notify, UINT message) : notify_(notify), message_(message), thread_([this] { Run(); }) {}

StageGlide::~StageGlide()
{
    {
        std::lock_guard lock(lock_);
        stop_ = true;
    }
    wake_.notify_all();
    thread_.join();
}

void StageGlide::To(HWND window, const RECT& frame, double ms, const End& end)
{
    {
        std::lock_guard lock(lock_);
        Job job;
        if (const auto old = jobs_.find(window); old != jobs_.end())
            job.pace = old->second.pace, job.border = old->second.border, job.bordered = old->second.bordered; // from where its last step leaves it
        job.to = frame;
        job.ms = ms;
        job.end = end;
        jobs_[window] = job;
    }
    wake_.notify_all();
}

void StageGlide::Stop(HWND window)
{
    std::lock_guard lock(lock_);
    jobs_.erase(window);
}

void StageGlide::StopAll()
{
    std::lock_guard lock(lock_);
    jobs_.clear();
    links_.clear();
}

bool StageGlide::Moving(HWND window) const
{
    std::lock_guard lock(lock_);
    return jobs_.contains(window);
}

bool StageGlide::Any() const
{
    std::lock_guard lock(lock_);
    return !jobs_.empty();
}

bool StageGlide::Target(HWND window, RECT& frame) const
{
    std::lock_guard lock(lock_);
    const auto job = jobs_.find(window);
    if (job == jobs_.end())
        return false;
    frame = job->second.to;
    return true;
}

void StageGlide::Link(std::vector<Linked> links, size_t k, const RECT& from, const RECT& area, LONG gap)
{
    if (k >= links.size())
        return;
    {
        std::lock_guard lock(lock_);
        heldBorder_ = BorderOf(links[k].window);
        links_ = std::move(links);
        held_ = k;
        heldFrom_ = heldLast_ = from;
        area_ = area;
        gap_ = gap;
        sized_ = false;
    }
    wake_.notify_all();
}

bool StageGlide::Unlink()
{
    std::lock_guard lock(lock_);
    links_.clear();
    return std::exchange(sized_, false);
}

void StageGlide::Learn(HWND window)
{
    {
        std::lock_guard lock(lock_);
        if (!least_.try_emplace(window, SIZE{}).second)
            return;
        ask_.push_back(window);
    }
    wake_.notify_all();
}

SIZE StageGlide::Least(HWND window) const
{
    std::lock_guard lock(lock_);
    const auto it = least_.find(window);
    return it != least_.end() ? it->second : SIZE{};
}

void StageGlide::Forget(HWND window)
{
    std::lock_guard lock(lock_);
    jobs_.erase(window);
    least_.erase(window);
}

// As Windows asks it before the user sizes it; an app that does not answer at once has said nothing.
void StageGlide::LearnNow(std::unique_lock<std::mutex>& lock)
{
    const std::vector<HWND> ask = std::exchange(ask_, {});
    lock.unlock();
    std::vector<std::pair<HWND, SIZE>> said;
    for (HWND h : ask) {
        if (!IsWindow(h) || !(GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME))
            continue;
        const UINT dpi = GetDpiForWindow(h);
        MINMAXINFO info{};
        info.ptMinTrackSize = POINT{GetSystemMetricsForDpi(SM_CXMINTRACK, dpi), GetSystemMetricsForDpi(SM_CYMINTRACK, dpi)};
        info.ptMaxTrackSize = POINT{GetSystemMetricsForDpi(SM_CXMAXTRACK, dpi), GetSystemMetricsForDpi(SM_CYMAXTRACK, dpi)};
        DWORD_PTR result = 0;
        if (!SendMessageTimeoutW(h, WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&info), SMTO_ABORTIFHUNG | SMTO_BLOCK, kAskMs, &result))
            continue;
        const RECT border = IsIconic(h) ? RECT{} : BorderOf(h);
        const LONG w = info.ptMinTrackSize.x - (border.right - border.left), t = info.ptMinTrackSize.y - (border.bottom - border.top);
        // An app that says "only this size" (or nonsense) is taken at its word only as far as a screen goes.
        said.emplace_back(h, SIZE{std::clamp<LONG>(w, 0, 4000), std::clamp<LONG>(t, 0, 4000)});
    }
    lock.lock();
    for (const auto& [h, size] : said)
        if (const auto it = least_.find(h); it != least_.end())
            it->second = size;
}

void StageGlide::Run()
{
    std::unique_lock lock(lock_);
    for (;;) {
        wake_.wait(lock, [this] { return stop_ || !jobs_.empty() || !links_.empty() || !ask_.empty(); });
        if (stop_)
            return;
        if (!ask_.empty())
            LearnNow(lock);
        const bool busy = !jobs_.empty();
        if (!busy && links_.empty())
            continue;
        Tick(ClockMs());
        if (busy && jobs_.empty() && links_.empty())
            PostMessageW(notify_, message_, 0, 0);
        const double before = ClockMs();
        lock.unlock();
        const bool frame = SUCCEEDED(DwmFlush()) && ClockMs() - before > 0.5;
        lock.lock();
        if (!frame)
            wake_.wait_for(lock, kNoFrame, [this] { return stop_; });
    }
}

void StageGlide::Tick(double now)
{
    StepLink();
    std::erase_if(jobs_, [&](auto& kv) { return !Step(kv.first, kv.second, now); });
}

// The window the user has hold of: where it is now decides where the others go.
void StageGlide::StepLink()
{
    if (links_.empty())
        return;
    RECT window{};
    if (!IsWindow(links_[held_].window) || IsIconic(links_[held_].window) || !GetWindowRect(links_[held_].window, &window))
        return;
    const RECT is{window.left - heldBorder_.left, window.top - heldBorder_.top, window.right - heldBorder_.right, window.bottom - heldBorder_.bottom};
    if (EqualRect(&is, &heldLast_))
        return;
    heldLast_ = is;
    if (!sized_ && std::abs((is.right - is.left) - (heldFrom_.right - heldFrom_.left)) <= 1 &&
        std::abs((is.bottom - is.top) - (heldFrom_.bottom - heldFrom_.top)) <= 1)
        return; // moved as a whole
    sized_ = true;
    std::vector<RECT> slots;
    std::vector<SIZE> least;
    for (const Linked& l : links_)
        slots.push_back(l.slot), least.push_back(l.tile.least);
    slots = StageResize(slots, held_, heldFrom_, is, least, gap_);
    for (size_t i = 0; i < links_.size(); ++i) {
        if (i == held_)
            continue;
        const RECT to = StageFit(links_[i].tile, slots[i], area_);
        auto [it, fresh] = jobs_.try_emplace(links_[i].window);
        Job& job = it->second;
        if (!fresh && job.follow && EqualRect(&job.to, &to))
            continue;
        job.to = to;
        job.follow = true;
        job.last = false;
        job.end = End{};
    }
}

bool StageGlide::Step(HWND h, Job& job, double now)
{
    RECT is{};
    if (!IsWindow(h) || !IsWindowVisible(h) || IsIconic(h) || !GetWindowRect(h, &is))
        return false;
    if (!job.opened) {
        if (IsZoomed(h)) {
            if (job.openAt < 0) {
                // An ordinary window first, as large as it is: from there it goes on.
                job.openAt = now;
                RECT frame{};
                WINDOWPLACEMENT wp{sizeof(wp)};
                MONITORINFO mi{sizeof(mi)};
                if (!FrameOf(h, frame) || !GetWindowPlacement(h, &wp) || !GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi))
                    return false;
                IntersectRect(&frame, &frame, &mi.rcWork);
                if (!(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) // placements start at the work area's corner
                    OffsetRect(&frame, mi.rcMonitor.left - mi.rcWork.left, mi.rcMonitor.top - mi.rcWork.top);
                wp.rcNormalPosition = frame;
                wp.showCmd = SW_SHOWNOACTIVATE;
                wp.flags = WPF_ASYNCWINDOWPLACEMENT;
                return SetWindowPlacement(h, &wp) != FALSE;
            }
            return now - job.openAt < kOpenMs;
        }
        job.opened = true;
        if (!std::exchange(job.bordered, true)) // still: on its way the two rectangles need not be of the same moment
            job.border = BorderOf(h);
        job.from = RECT{is.left - job.border.left, is.top - job.border.top, is.right - job.border.right, is.bottom - job.border.bottom};
        job.start = now;
    } else if (IsZoomed(h)) {
        return false; // the user maximized it on its way
    }
    const RECT goal = Plus(job.to, job.border);
    if (job.last) {
        // It has the last step: as soon as it has taken it (or some of it: a least size), it is there.
        if (!EqualRect(&is, &goal) && now - job.lastAt < (EqualRect(&is, &job.pace.before) ? kArriveMs : 2 * StagePace::kWaitMs))
            return true;
        if (job.follow && !links_.empty())
            return true; // more to come: kept, its borders known
        if (job.end.maximize) {
            WINDOWPLACEMENT wp{sizeof(wp)};
            if (GetWindowPlacement(h, &wp)) {
                wp.rcNormalPosition = job.end.normal;
                wp.showCmd = SW_SHOWMAXIMIZED;
                wp.flags = WPF_ASYNCWINDOWPLACEMENT;
                SetWindowPlacement(h, &wp);
            }
        }
        return false;
    }
    if (!job.pace.Ready(is, now))
        return true;
    const float t = job.follow || job.ms <= 0 ? 1.f : float(std::clamp((now - job.start) / job.ms, 0.0, 1.0));
    const float e = StageEase(t);
    const RECT to = t >= 1 ? goal :
                             Plus(RECT{Between(job.from.left, job.to.left, e), Between(job.from.top, job.to.top, e), Between(job.from.right, job.to.right, e),
                                       Between(job.from.bottom, job.to.bottom, e)},
                                  job.border);
    if (t >= 1)
        job.last = true, job.lastAt = now;
    if (EqualRect(&to, &is))
        return true;
    job.pace.Sent(is, to, now);
    return SetWindowPos(h, nullptr, to.left, to.top, to.right - to.left, to.bottom - to.top, kMoveFlags) != FALSE; // elevated: not ours to move
}

} // namespace wuyou
