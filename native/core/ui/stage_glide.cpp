#include "ui/stage_glide.h"

#include "clock.h"
#include "frame_thread.h"
#include "ui/stage_motion.h"
#include "ui/popup_theme.h"
#include "shell/stage_veil.h"

#include <dwmapi.h>

#include <cmath>
#include <iterator>
#include <string_view>
#include <utility>

namespace wuyou {

namespace {

constexpr UINT kMoveFlags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS;
constexpr double kOpenMs = 300;   // a maximized window gets this long to become an ordinary one
constexpr double kArriveMs = 400; // the last step: taken by then, or as good as it gets
constexpr auto kNoFrame = std::chrono::milliseconds(8); // DWM gives no frames (the screen is off), or does not wait for one
constexpr UINT kAskMs = 100;
constexpr double kVeilTryMs = 200;   // an app that is busy is asked again for so long; then it changes, seen or not
constexpr double kVeilMostMs = 2000; // unseen this long: something went wrong, seen again
constexpr double kNudgeMs = 120, kNudgeMostMs = 600; // a pixel less for so long; for an app that is slow to take it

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

void StageGlide::Under(HWND window, const RECT& frame, const End& end) { Cover(window, frame, end, false); }

void StageGlide::Unfold(HWND window, const RECT& frame) { Cover(window, frame, {}, true); }

void StageGlide::Cover(HWND window, const RECT& frame, const End& end, bool unfold)
{
    {
        std::lock_guard lock(lock_);
        jobs_.erase(window);
        const bool on = veils_.contains(window) && veils_[window].on;
        Veil veil;
        veil.since = ClockMs();
        veil.to = end.maximize ? RECT{} : frame;
        veil.on = on;
        veil.came = unfold;
        veils_[window] = veil;
        orders_.push_back({window, true, frame, end, unfold});
    }
    wake_.notify_all();
}

void StageGlide::Hide(HWND window)
{
    RECT is{};
    FrameOf(window, is);
    {
        std::lock_guard lock(lock_);
        jobs_.erase(window);
        Veil veil;
        veil.since = ClockMs();
        veil.to = is;
        veil.still = true;
        veils_[window] = veil;
        Order order;
        order.window = window;
        order.under = order.still = true;
        orders_.push_back(order);
    }
    wake_.notify_all();
}

bool StageGlide::Chromium(HWND window)
{
    wchar_t cls[32]{};
    return GetClassNameW(window, cls, int(std::size(cls))) && std::wstring_view(cls).starts_with(L"Chrome_WidgetWin_");
}

void StageGlide::Nudge(HWND window)
{
    {
        std::lock_guard lock(lock_);
        nudges_.try_emplace(window);
    }
    wake_.notify_all();
}

void StageGlide::WasVeiled(HWND window)
{
    {
        std::lock_guard lock(lock_);
        Veil veil;
        veil.since = ClockMs();
        veil.on = veil.came = true;
        veils_[window] = veil;
    }
    wake_.notify_all();
}

bool StageGlide::Veiled(HWND window) const
{
    std::lock_guard lock(lock_);
    const auto veil = veils_.find(window);
    return veil != veils_.end() && veil->second.on;
}

bool StageGlide::Unveilable(HWND window) const
{
    std::lock_guard lock(lock_);
    const auto veil = veils_.find(window);
    return veil != veils_.end() && veil->second.never;
}

double StageGlide::SizedFor(HWND window) const
{
    std::lock_guard lock(lock_);
    const auto veil = veils_.find(window);
    return veil != veils_.end() && veil->second.sized >= 0 ? ClockMs() - veil->second.sized : -1;
}

void StageGlide::Reveal(HWND window, bool atOnce)
{
    std::lock_guard lock(lock_);
    if (const auto veil = veils_.find(window); veil != veils_.end() && (veil->second.reveal < 0 || atOnce)) {
        veil->second.reveal = atOnce ? 0 : ClockMs();
        veil->second.down = false;
    }
}

void StageGlide::RevealDown(HWND window)
{
    std::lock_guard lock(lock_);
    if (const auto veil = veils_.find(window); veil != veils_.end() && veil->second.reveal < 0)
        veil->second.down = true;
}

void StageGlide::RevealAll()
{
    std::lock_guard lock(lock_);
    for (auto& [h, veil] : veils_)
        veil.reveal = 0;
}

// To its new place in one step.
bool StageGlide::Place(HWND h, const RECT& to, const End& end, bool unfold)
{
    if (!end.maximize && !IsZoomed(h) && !unfold) {
        const RECT at = Plus(to, BorderOf(h));
        return SetWindowPos(h, nullptr, at.left, at.top, at.right - at.left, at.bottom - at.top, kMoveFlags) != FALSE;
    }
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!GetWindowPlacement(h, &wp))
        return false;
    wp.showCmd = end.maximize ? SW_SHOWMAXIMIZED : SW_SHOWNOACTIVATE;
    wp.flags = WPF_ASYNCWINDOWPLACEMENT;
    if (end.maximize) {
        wp.rcNormalPosition = end.normal;
    } else {
        const UINT dpi = GetDpiForWindow(h); // the borders it will have once it is an ordinary window
        const int b =
            GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME ? GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi) : 0;
        wp.rcNormalPosition = RECT{to.left - b, to.top, to.right + b, to.bottom + b};
        MONITORINFO mi{sizeof(mi)};
        if (!(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) && GetMonitorInfoW(MonitorFromRect(&to, MONITOR_DEFAULTTONEAREST), &mi))
            OffsetRect(&wp.rcNormalPosition, mi.rcMonitor.left - mi.rcWork.left, mi.rcMonitor.top - mi.rcWork.top);
    }
    return SetWindowPlacement(h, &wp) != FALSE;
}

void StageGlide::ObeyNow(std::unique_lock<std::mutex>& lock)
{
    for (const Order& o : std::exchange(orders_, {})) {
        const auto wanted = veils_.find(o.window);
        const bool more = wanted != veils_.end() && ClockMs() - wanted->second.since < kVeilTryMs;
        lock.unlock();
        const stage_veil::Said said = o.under ? stage_veil::Try(o.window) : stage_veil::Said::Never;
        const bool on = said == stage_veil::Said::On;
        if (said == stage_veil::Said::Busy && more) {
            lock.lock();
            if (std::ranges::none_of(orders_, [&](const Order& next) { return next.window == o.window; }))
                orders_.push_back(o); // changed before it is unseen, it would show beside its picture
            continue;
        }
        if (o.under && !o.still)
            Place(o.window, o.to, o.end, o.unfold); // seen or not: its picture is over it
        else if (!o.under)
            stage_veil::Off(o.window);
        lock.lock();
        if (const auto veil = veils_.find(o.window); o.under && veil != veils_.end())
            veil->second.on = on, veil->second.never = !on;
    }
}

void StageGlide::StepVeils(double now)
{
    std::erase_if(veils_, [&](auto& kv) {
        auto& [h, veil] = kv;
        if (!IsWindow(h))
            return true;
        if (veil.still) {
            RECT is{};
            if (FrameOf(h, is) && !EqualRect(&is, &veil.to))
                veil.to = is, veil.sized = now;
            else if (veil.sized < 0 && now - veil.since > kArriveMs)
                veil.sized = now; // it stays as it is
        } else if (veil.sized < 0) {
            RECT is{};
            const bool there = IsRectEmpty(&veil.to) ? !IsIconic(h) && IsWindowVisible(h) : FrameOf(h, is) && StageNearRect(is, veil.to, 2);
            if (there || (!IsRectEmpty(&veil.to) && now - veil.since > kArriveMs)) // or as good as it gets (a least size)
                veil.sized = now;
            if (veil.sized >= 0 && veil.came && Chromium(h))
                nudges_.try_emplace(h);
        }
        if (veil.reveal < 0 && ((veil.down && IsIconic(h)) || now - veil.since > kVeilMostMs))
            veil.reveal = 0;
        if (veil.reveal < 0)
            return false;
        const double t = veil.reveal > 0 ? (now - veil.reveal) / kRevealMs : 1;
        if (t < 1) {
            if (veil.on)
                stage_veil::Alpha(h, BYTE(std::clamp(t, 0.0, 1.0) * 255));
            return false;
        }
        orders_.push_back({h, false, {}, {}, false});
        return true;
    });
}

void StageGlide::StepNudges(double now)
{
    std::erase_if(nudges_, [&](auto& kv) {
        auto& [h, push] = kv;
        RECT is{};
        if (!IsWindow(h) || IsIconic(h) || !IsWindowVisible(h) || !(GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME) || !GetWindowRect(h, &is))
            return true;
        const auto size = [&](LONG w, LONG t) { SetWindowPos(h, nullptr, 0, 0, w, t, kMoveFlags | SWP_NOMOVE); };
        if (push.at < 0) {
            if (jobs_.contains(h) || !links_.empty())
                return false; // it is being sized anyway: after that
            push.at = now;
            push.was = is;
            size(is.right - is.left, is.bottom - is.top - 1);
            return false;
        }
        const bool taken = !EqualRect(&is, &push.was);
        if (now - push.at < (taken ? kNudgeMs : kNudgeMostMs))
            return false;
        if (is.right - is.left == push.was.right - push.was.left && is.bottom - is.top >= push.was.bottom - push.was.top - 1 &&
            is.bottom - is.top <= push.was.bottom - push.was.top) // else sized by someone else meanwhile
            size(push.was.right - push.was.left, push.was.bottom - push.was.top);
        return true;
    });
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
    FrameThread();
    static std::once_flag swept; // left unseen by a WuYou that ended just then
    std::call_once(swept, stage_veil::Sweep);
    std::unique_lock lock(lock_);
    for (;;) {
        wake_.wait(lock,
                   [this] { return stop_ || !jobs_.empty() || !links_.empty() || !ask_.empty() || !veils_.empty() || !orders_.empty() || !nudges_.empty(); });
        if (stop_) {
            for (const auto& [h, veil] : veils_)
                stage_veil::Off(h);
            for (const Order& o : orders_)
                stage_veil::Off(o.window);
            return;
        }
        ObeyNow(lock);
        if (!ask_.empty())
            LearnNow(lock);
        const bool busy = !jobs_.empty();
        if (!busy && links_.empty() && veils_.empty() && nudges_.empty())
            continue;
        Tick(ClockMs());
        StepVeils(ClockMs());
        StepNudges(ClockMs());
        if (busy && jobs_.empty() && links_.empty())
            PostMessageW(notify_, message_, 0, 0);
        lock.unlock();
        const bool frame = WaitFrame();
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
    const float e = StageSlideEase(t);
    const RECT to = t >= 1 ? goal : Plus(StageRectAt(job.from, job.to, e), job.border);
    if (t >= 1)
        job.last = true, job.lastAt = now;
    if (EqualRect(&to, &is))
        return true;
    job.pace.Sent(is, to, now);
    return SetWindowPos(h, nullptr, to.left, to.top, to.right - to.left, to.bottom - to.top, kMoveFlags) != FALSE; // elevated: not ours to move
}

} // namespace wuyou
