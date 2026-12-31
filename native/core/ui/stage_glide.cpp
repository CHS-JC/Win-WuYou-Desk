#include "ui/stage_glide.h"

#include "clock.h"
#include "frame_thread.h"
#include "log.h"
#include "ui/stage_motion.h"
#include "ui/stage_way.h"
#include "ui/popup_theme.h"
#include "shell/screen_air.h"
#include "shell/stage_aside.h"
#include "shell/stage_veil.h"
#include "shell/window_border.h"

#include <algorithm>
#include <array>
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
constexpr double kComesMs = 6000;    // one that is slow to come up from being minimized
constexpr int kRightMost = 5;        // while it is unseen it is put to its place so often
constexpr double kRightMs = 50;      // and the longer between, the more often it was
constexpr double kLetGoMs = 500;     // Grab: the button up, and Drop() has not come
constexpr double kHungMs = 3000;     // one that has not come to its messages for so long: no longer waited for
constexpr double kBusyMs = 1500;     // one that is busy is waited for
constexpr LONG kTakenPx = 2;
constexpr double kAsideStepMs = 14;  // between two sizes beside the screens: each is to be drawn
constexpr UINT kHeedMs = 40;
constexpr double kHeededMs = 14;     // after that an app has done what it put off
constexpr double kAsideOutMs = 300;  // an app that does not go there in this time stays where it is
constexpr double kAsideBackMs = 15'000; // told to come back, it is waited for so long
constexpr double kBackStepMs = 90, kBackMostMs = 1200; // changed by the user meanwhile: looked at so often, for so long
constexpr double kWorkedMs = 1000;      // after the work area changed, apps put themselves into it
constexpr double kPulledMs = 60;        // one that did is asked again so soon, as it does not listen for a moment
constexpr double kPulledMostMs = 2000;  // and for so long
constexpr int kAsideAgain = 2;       // an app that takes another size than asked is asked so often
constexpr double kNudgeMs = 120, kNudgeMostMs = 600; // a pixel less for so long; for an app that is slow to take it
constexpr double kNudgeStillMs = 60;                 // not before it has kept its size for so long
constexpr double kNudgeGiveUpMs = 8000;              // always on its way: none

LONG_PTR StyleOf(HWND h) { return GetWindowLongPtrW(h, GWL_STYLE) & WS_CAPTION; }

RECT WorkAt(const RECT& r)
{
    MONITORINFO mi{sizeof(mi)};
    return GetMonitorInfoW(MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST), &mi) ? mi.rcWork : RECT{};
}

RECT Plus(const RECT& a, const RECT& b) { return RECT{a.left + b.left, a.top + b.top, a.right + b.right, a.bottom + b.bottom}; }

bool TakesMore(const RECT& is, const RECT& asked)
{
    return is.right - is.left > asked.right - asked.left + kTakenPx || is.bottom - is.top > asked.bottom - asked.top + kTakenPx;
}

// One that is built on Chromium does not listen for a moment after it has put itself somewhere; others have a reason.
int RightMost(HWND window) { return StageGlide::Chromium(window) ? kRightMost : 2; }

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
        if (beside_.erase(window))
            stage_aside::Unmark(window);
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
    grabbed_ = {};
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

void StageGlide::Grab(HWND window, const RECT& frame, POINT at, int x, int y)
{
    Learn(window);
    {
        std::lock_guard lock(lock_);
        grabbed_ = {window, frame, at, x, y};
    }
    wake_.notify_all();
}

bool StageGlide::Drop(HWND window)
{
    std::lock_guard lock(lock_);
    if (!grabbed_.window || grabbed_.window != window)
        return false;
    if (const auto job = jobs_.find(window); job != jobs_.end() && job->second.follow)
        jobs_.erase(job); // Windows has put it where it was let go
    return std::exchange(grabbed_, {}).sized;
}

void StageGlide::StepGrab()
{
    POINT p{};
    if (!grabbed_.window || !GetCursorPos(&p))
        return;
    const bool down = (GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0;
    grabbed_.upAt = down ? -1 : grabbed_.upAt < 0 ? ClockMs() : grabbed_.upAt;
    if (!IsWindow(grabbed_.window) || IsIconic(grabbed_.window) || (!down && ClockMs() - grabbed_.upAt > kLetGoMs)) {
        grabbed_ = {};
        return;
    }
    if (!down)
        return; // it stays where it was let go
    const auto takes = takes_.find(grabbed_.window);
    const RECT to = StageDragEdge(grabbed_.frame, POINT{p.x - grabbed_.at.x, p.y - grabbed_.at.y}, grabbed_.x, grabbed_.y,
                                  takes != takes_.end() ? takes->second.least : SIZE{});
    if (!grabbed_.sized && StageNearRect(to, grabbed_.frame, GetSystemMetrics(SM_CXDRAG)))
        return; // only clicked, as yet
    grabbed_.sized = true;
    Job& job = jobs_[grabbed_.window];
    if (job.follow && EqualRect(&job.to, &to))
        return;
    job.to = to;
    job.follow = true;
    job.last = false;
    job.end = End{};
}

void StageGlide::Learn(HWND window)
{
    {
        std::lock_guard lock(lock_);
        if (!takes_.try_emplace(window).second)
            return;
        ask_.push_back(window);
    }
    wake_.notify_all();
}

SIZE StageGlide::Least(HWND window) const
{
    std::lock_guard lock(lock_);
    const auto it = takes_.find(window);
    return it != takes_.end() ? it->second.least : SIZE{};
}

SIZE StageGlide::Most(HWND window) const
{
    std::lock_guard lock(lock_);
    const auto it = takes_.find(window);
    return it != takes_.end() ? it->second.most : SIZE{};
}

bool StageGlide::Refused(HWND window, SIZE frame) const
{
    std::lock_guard lock(lock_);
    const auto it = refused_.find(window);
    return it != refused_.end() && it->second.cx == frame.cx && it->second.cy == frame.cy;
}

bool StageGlide::OneSize(HWND window) const
{
    std::lock_guard lock(lock_);
    const auto it = takes_.find(window);
    return it != takes_.end() && it->second.one;
}

void StageGlide::Forget(HWND window)
{
    std::lock_guard lock(lock_);
    jobs_.erase(window);
    takes_.erase(window);
    refused_.erase(window);
    expects_.erase(window);
    asked_.erase(window);
    told_.erase(window);
    put_.erase(window);
    clear_.erase(window);
}

void StageGlide::Ask(HWND window, int answers)
{
    Asked& a = asked_[window];
    a.left = std::max(a.left, answers + a.under); // the one that is on its way was sent before
    a.since = ClockMs();
}

bool StageGlide::Heard(HWND window) const { return !asked_.contains(window); }

// From this thread, which sees the answers come (PeekMessage in Run).
void StageGlide::SendAsks(std::unique_lock<std::mutex>& lock)
{
    const double now = ClockMs();
    std::vector<HWND> to;
    std::erase_if(asked_, [&](auto& kv) {
        Asked& a = kv.second;
        if (a.left <= 0 || now - a.since > kHungMs || !IsWindow(kv.first))
            return true;
        if (!a.under)
            a.under = true, to.push_back(kv.first);
        return false;
    });
    std::erase_if(told_, [this](const auto& kv) { return !asked_.contains(kv.first); });
    if (to.empty())
        return;
    lock.unlock();
    std::erase_if(to, [this](HWND h) { return SendMessageCallbackW(h, WM_NULL, 0, 0, OnHeard, reinterpret_cast<ULONG_PTR>(this)) != FALSE; });
    lock.lock();
    for (const HWND h : to) // not ours to ask (elevated)
        asked_.erase(h);
}

void CALLBACK StageGlide::OnHeard(HWND window, UINT, ULONG_PTR self, LRESULT)
{
    StageGlide& glide = *reinterpret_cast<StageGlide*>(self);
    std::lock_guard lock(glide.lock_);
    if (const auto a = glide.asked_.find(window); a != glide.asked_.end())
        a->second.under = false, --a->second.left;
}

void StageGlide::Told(HWND window, bool up)
{
    {
        std::lock_guard lock(lock_);
        told_[window] = up;
        Ask(window);
    }
    wake_.notify_all();
}

bool StageGlide::ComingUp(HWND window) const
{
    std::lock_guard lock(lock_);
    const auto told = told_.find(window);
    return told != told_.end() && told->second;
}

bool StageGlide::GoingDown(HWND window) const
{
    std::lock_guard lock(lock_);
    const auto told = told_.find(window);
    return told != told_.end() && !told->second;
}

void StageGlide::Expect(HWND window, const std::optional<RECT>& frame)
{
    std::lock_guard lock(lock_);
    std::erase_if(expects_, [](const auto& e) { return !IsWindow(e.first); });
    if (frame)
        expects_[window] = *frame;
    else
        expects_.erase(window);
    if (const auto veil = veils_.find(window); frame && veil != veils_.end() && !veil->second.still && !veil->second.coming && !IsRectEmpty(&veil->second.to))
        veil->second.to = *frame, veil->second.sized = -1, veil->second.asked = 0, veil->second.since = ClockMs();
}

void StageGlide::Within(const RECT& area)
{
    std::lock_guard lock(lock_);
    within_ = area;
}

// It was asked for a place, has answered, and is larger: that is as small as it gets.
void StageGlide::NoteTaken(HWND window, const RECT& asked, const RECT& is)
{
    if (TakesMore(is, asked))
        refused_[window] = SIZE{asked.right - asked.left, asked.bottom - asked.top};
    else if (const auto old = refused_.find(window);
             old != refused_.end() && is.right - is.left <= old->second.cx + kTakenPx && is.bottom - is.top <= old->second.cy + kTakenPx)
        refused_.erase(old);
}

void StageGlide::Under(HWND window, const RECT& frame, const End& end) { Cover(window, frame, end, false); }

void StageGlide::Unfold(HWND window, const RECT& frame) { Cover(window, frame, {}, true); }

void StageGlide::Cover(HWND window, const RECT& frame, const End& end, bool unfold)
{
    {
        std::lock_guard lock(lock_);
        jobs_.erase(window);
        const bool on = veils_.contains(window) && veils_[window].on;
        beside_.erase(window); // (its mark goes as it is placed: ObeyNow)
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
    UpFrame(window, is); // else: none, and what it gets then is what it has had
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

void StageGlide::Again(HWND window)
{
    const auto b = [&] {
        std::lock_guard lock(lock_);
        const auto it = beside_.find(window);
        std::optional<Beside> was;
        if (it != beside_.end() && it->second.opened && it->second.landed < 0)
            was = it->second;
        if (it != beside_.end())
            beside_.erase(it);
        return was;
    }();
    if (!b) {
        Hide(window);
        return;
    }
    {
        std::lock_guard lock(lock_);
        Veil veil;
        veil.since = ClockMs();
        veil.to = Plus(b->home, RECT{-b->border.left, -b->border.top, -b->border.right, -b->border.bottom});
        veil.still = veil.coming = true;
        veils_[window] = veil;
        Order order;
        order.window = window;
        order.under = order.home = true;
        order.to = b->home;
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
        veil.comesAt = veil.since;
        if (const auto to = expects_.find(window); to != expects_.end())
            veil.to = to->second;
        veils_[window] = veil;
    }
    wake_.notify_all();
}

bool StageGlide::Veiled(HWND window) const
{
    std::lock_guard lock(lock_);
    const auto veil = veils_.find(window);
    return veil != veils_.end() && veil->second.on && !veil->second.coming;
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
    if (const auto b = beside_.find(window); b != beside_.end()) {
        if (b->second.landed >= 0)
            beside_.erase(b);
        else if (b->second.landing < 0)
            b->second.landing = 0;
    }
    if (const auto veil = veils_.find(window); veil != veils_.end() && (veil->second.reveal < 0 || atOnce)) {
        veil->second.reveal = atOnce ? 0 : ClockMs();
        veil->second.down = false;
    }
}

double StageGlide::ClearFor(HWND window) const
{
    std::lock_guard lock(lock_);
    if (veils_.contains(window))
        return -1;
    const auto at = clear_.find(window);
    return at == clear_.end() ? kVeilMostMs : at->second < 0 ? -1 : ClockMs() - at->second;
}

void StageGlide::Await(HWND window)
{
    std::lock_guard lock(lock_);
    if (const auto veil = veils_.find(window); veil != veils_.end() && veil->second.still && veil->second.sized < 0)
        veil->second.since = ClockMs();
}

void StageGlide::Listen(HWND window)
{
    {
        std::lock_guard lock(lock_);
        Ask(window, 3);
    }
    wake_.notify_all();
}

bool StageGlide::Listened(HWND window) const
{
    std::lock_guard lock(lock_);
    return Heard(window);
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
    for (auto& [h, b] : beside_)
        if (b.landing < 0)
            b.landing = 0;
}

void StageGlide::Aside(HWND window, const StageAsidePlace& place, SIZE size, const std::optional<RECT>& to)
{
    {
        std::lock_guard lock(lock_);
        jobs_.erase(window);
        std::erase_if(put_, [](const auto& p) { return !IsWindow(p.first); });
        Beside b;
        b.place = place;
        b.want = size;
        b.to = to;
        b.since = b.told = ClockMs();
        if (Chromium(window)) {
            b.from = b.since + kHeedMs + kHeededMs;
            heed_.push_back(window);
        }
        beside_[window] = b;
    }
    wake_.notify_all();
}

// An app built on Chromium puts itself into the work area at the first word about its place after the bars left another one,
// whatever that said, and does not listen to the next: told to go beside the screens then, it was seen in the corner of the
// screen for a moment. So that first word is one that says nothing, and what comes a moment later is heard.
void StageGlide::HeedNow(std::unique_lock<std::mutex>& lock)
{
    for (const HWND h : std::exchange(heed_, {})) {
        lock.unlock();
        WINDOWPOS nothing{h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOREDRAW};
        DWORD_PTR result = 0;
        SendMessageTimeoutW(h, WM_WINDOWPOSCHANGING, 0, reinterpret_cast<LPARAM>(&nothing), SMTO_ABORTIFHUNG, kHeedMs, &result);
        lock.lock();
        if (const auto b = beside_.find(h); b != beside_.end())
            b->second.from = ClockMs() + kHeededMs;
    }
}

void StageGlide::Size(HWND window, SIZE frame)
{
    std::lock_guard lock(lock_);
    const auto b = beside_.find(window);
    if (b == beside_.end() || b->second.landing >= 0)
        return;
    b->second.told = ClockMs();
    if (b->second.want.cx != frame.cx || b->second.want.cy != frame.cy)
        b->second.want = frame, b->second.again = 0;
}

void StageGlide::Home(HWND window, const RECT& to)
{
    std::lock_guard lock(lock_);
    if (const auto b = beside_.find(window); b != beside_.end()) {
        b->second.to = to;
        b->second.told = ClockMs();
        b->second.landing = b->second.landed = -1;
        if (b->second.opened) {
            b->second.home = Plus(to, b->second.border);
            stage_aside::Mark(window, b->second.home);
        }
    }
}

void StageGlide::Land(HWND window, bool unseen)
{
    {
        std::lock_guard lock(lock_);
        const auto b = beside_.find(window);
        if (b == beside_.end())
            return;
        if (!unseen) {
            if (b->second.landing < 0)
                b->second.landing = 0;
            return;
        }
        RECT home = b->second.home;
        if (!b->second.opened && !UpRect(window, home))
            home = stage_aside::NormalOf(window);
        Veil veil;
        veil.since = ClockMs();
        veil.to =
            b->second.opened ? Plus(home, RECT{-b->second.border.left, -b->second.border.top, -b->second.border.right, -b->second.border.bottom}) : RECT{};
        veils_[window] = veil;
        Order order;
        order.window = window;
        order.under = order.home = true;
        order.to = home;
        orders_.push_back(order);
        beside_.erase(b);
    }
    wake_.notify_all();
}

bool StageGlide::Away(HWND window) const
{
    std::lock_guard lock(lock_);
    return beside_.contains(window);
}

bool StageGlide::HomeOf(HWND window, RECT& frame) const
{
    std::lock_guard lock(lock_);
    const auto b = beside_.find(window);
    if (b == beside_.end() || b->second.zoomed || (!b->second.opened && !b->second.to))
        return false;
    const RECT& e = b->second.border;
    frame = b->second.opened ? Plus(b->second.home, RECT{-e.left, -e.top, -e.right, -e.bottom}) : *b->second.to;
    return true;
}

double StageGlide::AsideFor(HWND window) const
{
    std::lock_guard lock(lock_);
    const auto b = beside_.find(window);
    return b != beside_.end() && b->second.at >= 0 ? ClockMs() - b->second.at : -1;
}

double StageGlide::LandedFor(HWND window) const
{
    std::lock_guard lock(lock_);
    const auto b = beside_.find(window);
    return b != beside_.end() && b->second.landed >= 0 ? ClockMs() - b->second.landed : -1;
}

bool StageGlide::PlaceMoved(HWND window, RECT& frame)
{
    std::lock_guard lock(lock_);
    const auto b = beside_.find(window);
    if (b == beside_.end() || !std::exchange(b->second.moved, false))
        return false;
    const RECT& e = b->second.border;
    frame = Plus(b->second.home, RECT{-e.left, -e.top, -e.right, -e.bottom});
    return true;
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
        const UINT dpi = GetDpiForWindow(h);
        const LONG b =
            GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME ? GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi) : 0;
        wp.rcNormalPosition = Plus(to, end.border.value_or(RECT{-b, 0, b, b}));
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
        const bool left = !o.under && !beside_.contains(o.window);
        lock.unlock();
        const stage_veil::Said said = o.under ? stage_veil::Try(o.window) : stage_veil::Said::Never;
        const bool on = said == stage_veil::Said::On;
        if (said == stage_veil::Said::Busy && more) {
            lock.lock();
            if (std::ranges::none_of(orders_, [&](const Order& next) { return next.window == o.window; }))
                orders_.push_back(o); // changed before it is unseen, it would show beside its picture
            continue;
        }
        if (o.home) {
            if (stage_aside::Is(o.window))
                stage_aside::Put(o.window, IsZoomed(o.window) != FALSE);
        } else if (o.under && !o.still) {
            Place(o.window, o.to, o.end, o.unfold); // seen or not: its picture is over it
            stage_aside::Unmark(o.window);
        } else if (!o.under) {
            if (left && stage_aside::Is(o.window)) // this overtook what was to bring it home
                stage_aside::Put(o.window, IsZoomed(o.window) != FALSE);
            stage_veil::Off(o.window);
        }
        lock.lock();
        if (const auto b = beside_.find(o.window); !o.under && b != beside_.end() && b->second.given && b->second.at < 0)
            b->second.at = ClockMs(); // seen again, beside the screens
        if (!o.under) {
            std::erase_if(clear_, [](const auto& kv) { return !IsWindow(kv.first); });
            clear_[o.window] = ClockMs();
        }
        if (const auto veil = veils_.find(o.window); o.under && veil != veils_.end())
            veil->second.on = on, veil->second.never = !on;
    }
}

// Not where it is to be: it did not listen, or put itself elsewhere (an app built on Chromium does, once the work area is
// another one). Nobody sees it yet, so it is put there at once, not after everything has come to rest.
bool StageGlide::PutRight(HWND h, Veil& veil, const RECT& is, double now)
{
    const bool changed = !EqualRect(&is, &veil.before), most = veil.asked >= RightMost(h);
    const bool answered = veil.asked > 0 && (changed || most || (!Chromium(h) && Heard(h)));
    if (IsZoomed(h) || !IsWindowVisible(h))
        return false;
    if (veil.asked > 0 && (now - veil.askedAt < kRightMs * veil.asked || (!changed && !Heard(h) && now - veil.askedAt < kBusyMs)))
        return true;
    if (answered && TakesMore(is, veil.to)) {
        NoteTaken(h, veil.to, is);
        const RECT stays = StageShift(is, veil.to, within_);
        if (EqualRect(&stays, &is))
            return false;
        veil.to = stays;
    }
    if (most)
        return false;
    ++veil.asked;
    veil.askedAt = now;
    veil.before = is;
    Ask(h);
    const RECT to = Plus(veil.to, BorderOf(h));
    const UINT size = GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME ? 0 : SWP_NOSIZE;
    return SetWindowPos(h, nullptr, to.left, to.top, to.right - to.left, to.bottom - to.top, kMoveFlags | size) != FALSE;
}

void StageGlide::StepVeils(double now)
{
    std::erase_if(veils_, [&](auto& kv) {
        auto& [h, veil] = kv;
        if (!IsWindow(h))
            return true;
        if (veil.coming) {
            RECT is{};
            if ((UpFrame(h, is) && StageNearRect(is, veil.to, 2)) || now - veil.since > kArriveMs)
                veil.coming = false, veil.to = is, veil.since = now;
        } else if (veil.still) {
            RECT is{};
            if (UpFrame(h, is) && !EqualRect(&is, &veil.to))
                veil.to = is, veil.sized = now;
            else if (veil.sized < 0 && now - veil.since > kArriveMs)
                veil.sized = now; // it stays as it is
        } else if (veil.sized < 0) {
            RECT is{};
            const bool up = UpFrame(h, is), any = IsRectEmpty(&veil.to) != FALSE,
                       there = up && (any ? IsWindowVisible(h) != FALSE : StageNearRect(is, veil.to, 2));
            if (!up && veil.comesAt > 0 && now - veil.comesAt < kComesMs)
                veil.since = now; // it takes its time to come up: what it does then counts
            const bool more = up && !any && !there && (veil.came || now - veil.since > kRightMs) && PutRight(h, veil, is, now);
            if (there || (!any && !more && now - veil.since > (veil.asked > 0 ? kRightMs : kArriveMs))) // or as good as it gets (a least size)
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
        clear_[h] = -1;
        return true;
    });
}

void StageGlide::StepBeside(double now)
{
    std::erase_if(beside_, [&](auto& kv) { return !StepOne(kv.first, kv.second, now); });
}

// Seen from beside the screens on one of them: its app put it into the new work area by itself. That is no place anyone
// gave it, whatever way it came there: the area changes twice at times, and what is asked of the app meanwhile is not heard.
bool StageGlide::Pulled(HWND h, Beside& b, const RECT& is, double now)
{
    const RECT work = WorkAt(b.home), was = b.work;
    if (!EqualRect(&work, &b.work))
        b.work = work, b.workedAt = now;
    if (b.zoomed || !Chromium(h) || EqualRect(&is, &b.pace.before) || EqualRect(&is, &b.pace.sent))
        return EqualRect(&is, &b.pulled) != FALSE;
    if (now - b.workedAt < kWorkedMs || EqualRect(&is, &b.pulled) ||
        std::ranges::any_of(
            std::array{work, was}, [&](const RECT& area) { return StagePulled(is, b.pace.before, area) || StagePulled(is, b.pace.sent, area); }))
        b.pulled = is;
    return EqualRect(&is, &b.pulled) != FALSE;
}

bool StageGlide::StepOne(HWND h, Beside& b, double now)
{
    RECT is{};
    if (!IsWindow(h) || !GetWindowRect(h, &is))
        return false;
    if (b.landed >= 0)
        return now - b.landed < kVeilMostMs;
    if (IconPlace(is) && !IsIconic(h))
        return true; // on its way up
    if (!b.opened) {
        b.opened = true;
        b.zoomed = IsZoomed(h) != FALSE;
        b.border = BorderOf(h);
        b.home = b.to ? Plus(*b.to, b.border) : is;
        if (b.zoomed)
            b.normal = stage_aside::NormalOf(h);
        b.pace.sent = is;
        b.style = StyleOf(h);
        b.work = WorkAt(b.home);
        if (IsIconic(h) || !IsWindowVisible(h) || !stage_aside::Mark(h, b.home))
            return false;
    }
    // Minimized, closed into its tray, maximized or made an ordinary window by the user meanwhile: that is what counts now.
    if (IsIconic(h) || !IsWindowVisible(h) || (IsZoomed(h) != FALSE) != b.zoomed) {
        stage_aside::Put(h, b.zoomed);
        if (const RECT normal = b.zoomed ? b.normal : b.home; !IsRectEmpty(&normal))
            backs_[h] = {normal, now, now};
        return false;
    }
    const RECT frame{is.left - b.border.left, is.top - b.border.top, is.right - b.border.right, is.bottom - b.border.bottom};
    const bool out = (b.place.right ? frame.left >= b.place.at.x - 1 : frame.right <= b.place.at.x + 1) ||
                     (b.place.bottom ? frame.top >= b.place.at.y - 1 : frame.bottom <= b.place.at.y + 1);
    if (const LONG_PTR style = StyleOf(h); style != std::exchange(b.style, style)) {
        // Full screen in the middle of it (F11, a video), or out of it again: there it belongs now. What it was told since
        // would be the last word.
        MONITORINFO mi{sizeof(mi)};
        const bool bare = style != WS_CAPTION && !b.zoomed; // (many an app gives up its title bar as it is maximized)
        if ((bare ? !b.windowed : b.windowed.has_value()) && GetMonitorInfoW(MonitorFromRect(&b.home, MONITOR_DEFAULTTONEAREST), &mi)) {
            const std::pair was{b.home, b.border};
            b.home = bare ? mi.rcMonitor : b.windowed->first;
            b.border = bare ? RECT{} : b.windowed->second;
            if (bare)
                b.windowed = was;
            else
                b.windowed.reset();
            b.moved = true;
            b.told = b.landing >= 0 ? 0 : now;
            stage_aside::Mark(h, b.home);
        }
    }
    const bool pulled = !out && b.at >= 0 && Pulled(h, b, is, now);
    if (b.landing < 0 && now - b.told > kVeilMostMs)
        b.landing = 0; // nobody asks for it any more: back it comes by itself
    if (b.landing >= 0) {
        const auto put = [&] { SetWindowPos(h, nullptr, b.home.left, b.home.top, b.home.right - b.home.left, b.home.bottom - b.home.top, kMoveFlags); };
        if (b.landing == 0) {
            b.landing = b.told = now;
            put_[h] = b.home;
            put();
        }
        const bool there = std::abs(is.left - b.home.left) <= 2 && std::abs(is.top - b.home.top) <= 2 && !EqualRect(&is, &b.pace.sent);
        // An app that is busy comes once it is not: what is seen of it stays until then (StageManager::StepLive).
        if (!there && !EqualRect(&is, &b.home) && now - b.landing <= (out ? kAsideBackMs : pulled ? kPulledMostMs : kArriveMs)) {
            if (now - b.told > (pulled ? kPulledMs : kArriveMs))
                b.told = now, put();
            return true;
        }
        if (b.given && b.at < 0)
            return now - b.landing <= kVeilMostMs; // unseen still: that first
        stage_aside::PutOwned(h, b.pace.sent, b.home);
        stage_aside::Unmark(h);
        b.landed = now;
        if (const RECT work = WorkAt(b.home); Chromium(h) && !EqualRect(&work, &b.work))
            heed_.push_back(h); // another one came while it was away: it would put itself into it at the next word (HeedNow)
        return true;
    }
    if (out && b.at < 0 && !b.given) {
        b.given = true;
        if (veils_.erase(h))
            orders_.push_back({h, false, {}, {}, false}); // seen again: b.at once it is
        else
            b.at = now;
    }
    if (!out && b.at < 0 && now - b.since > kAsideOutMs) { // it does not go
        stage_aside::Put(h, b.zoomed);
        return false;
    }
    if (!out && b.at >= 0 && !EqualRect(&is, &b.pace.before) && !EqualRect(&is, &b.pace.sent)) {
        b.again = 0;
        const auto last = put_.find(h);
        const bool late = last != put_.end() && EqualRect(&last->second, &is); // what it was told before it went, taken only now
        if (!pulled && !late) { // put elsewhere by something else (the bars leave another area): that is where it belongs now
            Log(L"stage: %p was put to (%ld,%ld,%ld,%ld) while it was away, from (%ld,%ld,%ld,%ld), told (%ld,%ld,%ld,%ld)", h, is.left, is.top, is.right,
                is.bottom, b.pace.before.left, b.pace.before.top, b.pace.before.right, b.pace.before.bottom, b.pace.sent.left, b.pace.sent.top,
                b.pace.sent.right, b.pace.sent.bottom);
            // A maximized one is put into each step of a work area that is known already: it belongs into the last of them.
            RECT known{};
            const bool step = b.zoomed && IsZoomed(h) && screen_air::Known(MonitorFromRect(&is, MONITOR_DEFAULTTONEAREST), GetTickCount64(), known);
            b.home = step ? Plus(known, b.border) : is;
            b.moved = true;
            stage_aside::Mark(h, b.home);
        }
    }
    if (now < b.from)
        return true;
    const RECT to = Plus(StageAsideRect(b.place, b.want), b.border);
    if (EqualRect(&to, &is) || now - b.pace.at < kAsideStepMs || !b.pace.Ready(is, now))
        return true;
    if (pulled && now - b.pace.at < kPulledMs && EqualRect(&to, &b.pace.sent))
        return true;
    if (EqualRect(&to, &b.pace.sent) && !pulled && b.again++ >= kAsideAgain) {
        if (is.right - is.left > to.right - to.left + 1 || is.bottom - is.top > to.bottom - to.top + 1) { // it takes more (else it only hangs)
            refused_[h] = b.want;
            // So large it goes to its place, and there it must not reach over the edge.
            const RECT home = Plus(b.home, RECT{-b.border.left, -b.border.top, -b.border.right, -b.border.bottom});
            const RECT stays = StageShift(frame, home, within_);
            if (!b.zoomed && b.landing < 0 && TakesMore(frame, home) && !StageNearRect(stays, home, kTakenPx)) {
                b.home = Plus(stays, b.border);
                b.moved = true;
                stage_aside::Mark(h, b.home);
            }
        }
        return true;
    }
    b.pace.Sent(is, to, now);
    if (SetWindowPos(h, nullptr, to.left, to.top, to.right - to.left, to.bottom - to.top, kMoveFlags))
        return true;
    stage_aside::Put(h, b.zoomed); // not ours to move
    return false;
}

void StageGlide::StepBacks(double now)
{
    std::erase_if(backs_, [&](auto& kv) {
        auto& [h, back] = kv;
        if (!IsWindow(h) || now - back.since > kBackMostMs || jobs_.contains(h) || beside_.contains(h) || veils_.contains(h))
            return true;
        if (now - back.at < kBackStepMs)
            return false; // time to answer the last
        back.at = now;
        if (const auto told = told_.find(h); told != told_.end() && told->second && IsIconic(h))
            return false; // about to come up: its place given now would put it down again
        if (!stage_aside::Settled(h, back.normal))
            stage_aside::Settle(h, back.normal);
        return false;
    });
}

void StageGlide::StepNudges(std::unique_lock<std::mutex>& lock)
{
    // Sizes are given to it one after the other, and each goes for what the window was when it was asked for: a pixel less
    // than a size it is just about to lose would be the last of them, and stay. So it has to answer first, and to keep its
    // size for a moment from then on.
    const auto busy = [&](HWND h) { return jobs_.contains(h) || beside_.contains(h) || backs_.contains(h) || !links_.empty(); };
    double now = ClockMs();
    std::vector<HWND> ask;
    for (auto& [h, push] : nudges_) {
        if (push.since < 0)
            push.since = now;
        if (RECT is{}; push.at < 0 && push.still < 0 && now >= push.next && !busy(h) && UpRect(h, is))
            ask.push_back(h);
    }
    if (!ask.empty()) {
        std::vector<std::pair<HWND, bool>> said;
        lock.unlock();
        for (HWND h : ask) {
            DWORD_PTR result = 0;
            said.emplace_back(h, SendMessageTimeoutW(h, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, kAskMs, &result) != 0);
        }
        lock.lock();
        now = ClockMs();
        for (const auto& [h, yes] : said)
            if (const auto it = nudges_.find(h); it != nudges_.end()) {
                it->second.next = now + kNudgeMs;
                if (yes && UpRect(h, it->second.was))
                    it->second.still = now;
            }
    }
    std::erase_if(nudges_, [&](auto& kv) {
        auto& [h, push] = kv;
        RECT is{};
        if (!IsWindow(h) || IsIconic(h) || !IsWindowVisible(h) || !(GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME) || !GetWindowRect(h, &is))
            return true;
        const auto size = [&](LONG w, LONG t) { SetWindowPos(h, nullptr, 0, 0, w, t, kMoveFlags | SWP_NOMOVE); };
        if (push.at < 0) {
            if (now - push.since > kNudgeGiveUpMs)
                return true;
            if (busy(h) || IconPlace(is)) // it is being sized anyway: after that
                push.still = -1;
            if (push.still < 0)
                return false;
            if (!EqualRect(&is, &push.was))
                push.was = is, push.still = now;
            if (now - push.still < kNudgeStillMs)
                return false;
            push.at = now;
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
    std::vector<std::pair<HWND, Takes>> said;
    for (HWND h : ask) {
        if (!IsWindow(h) || !(GetWindowLongPtrW(h, GWL_STYLE) & WS_THICKFRAME))
            continue;
        const UINT dpi = GetDpiForWindow(h);
        const SIZE any{GetSystemMetricsForDpi(SM_CXMAXTRACK, dpi), GetSystemMetricsForDpi(SM_CYMAXTRACK, dpi)};
        MINMAXINFO info{};
        info.ptMinTrackSize = POINT{GetSystemMetricsForDpi(SM_CXMINTRACK, dpi), GetSystemMetricsForDpi(SM_CYMINTRACK, dpi)};
        info.ptMaxTrackSize = POINT{any.cx, any.cy};
        DWORD_PTR result = 0;
        if (!SendMessageTimeoutW(h, WM_GETMINMAXINFO, 0, reinterpret_cast<LPARAM>(&info), SMTO_ABORTIFHUNG | SMTO_BLOCK, kAskMs, &result))
            continue;
        const RECT border = OrdinaryBorderOf(h);
        const SIZE wider{border.right - border.left, border.bottom - border.top};
        const LONG w = info.ptMinTrackSize.x - wider.cx, t = info.ptMinTrackSize.y - wider.cy;
        // Less than Windows lets any window have, but none that makes no sense.
        const auto most = [](LONG says, LONG others, LONG least, LONG less) { return says > 0 && says < others && says >= least ? says - less : 0; };
        // An app that says "only this size" (or nonsense) is taken at its word only as far as a screen goes.
        const bool one = info.ptMaxTrackSize.x <= info.ptMinTrackSize.x + 2 && info.ptMaxTrackSize.y <= info.ptMinTrackSize.y + 2;
        said.emplace_back(h, Takes{{std::clamp<LONG>(w, 0, 4000), std::clamp<LONG>(t, 0, 4000)},
                                   {most(info.ptMaxTrackSize.x, any.cx, info.ptMinTrackSize.x, wider.cx),
                                    most(info.ptMaxTrackSize.y, any.cy, info.ptMinTrackSize.y, wider.cy)},
                                   one});
    }
    lock.lock();
    for (const auto& [h, takes] : said)
        if (const auto it = takes_.find(h); it != takes_.end())
            it->second = takes;
}

void StageGlide::Run()
{
    FrameThread();
    static std::once_flag swept; // left unseen by a WuYou that ended just then
    std::call_once(swept, [] {
        stage_aside::Sweep();
        stage_veil::Sweep();
    });
    std::unique_lock lock(lock_);
    for (;;) {
        wake_.wait(lock, [this] {
            return stop_ || !jobs_.empty() || Leads() || !ask_.empty() || !heed_.empty() || !veils_.empty() || !orders_.empty() || !nudges_.empty() ||
                   !beside_.empty() || !backs_.empty() || !asked_.empty();
        });
        if (stop_) {
            for (const auto& [h, b] : beside_)
                stage_aside::Put(h, b.zoomed);
            for (const auto& [h, veil] : veils_)
                stage_veil::Off(h);
            for (const Order& o : orders_)
                stage_veil::Off(o.window);
            return;
        }
        ObeyNow(lock);
        HeedNow(lock);
        if (!ask_.empty())
            LearnNow(lock);
        const bool busy = !jobs_.empty();
        if (!busy && !Leads() && veils_.empty() && nudges_.empty() && beside_.empty() && backs_.empty() && asked_.empty())
            continue;
        Tick(ClockMs());
        StepBeside(ClockMs());
        StepVeils(ClockMs());
        StepBacks(ClockMs());
        StepNudges(lock);
        if (busy && jobs_.empty() && !Leads())
            PostMessageW(notify_, message_, 0, 0);
        SendAsks(lock);
        lock.unlock();
        const bool frame = WaitFrame();
        MSG none{};
        PeekMessageW(&none, nullptr, 0, 0, PM_NOREMOVE); // OnHeard
        lock.lock();
        if (!frame)
            wake_.wait_for(lock, kNoFrame, [this] { return stop_; });
    }
}

void StageGlide::Tick(double now)
{
    StepLink();
    StepGrab();
    std::erase_if(jobs_, [&](auto& kv) { return !Step(kv.first, kv.second, now); });
}

// The window the user has hold of: where it is now decides where the others go.
void StageGlide::StepLink()
{
    if (links_.empty())
        return;
    RECT window{};
    if (!IsWindow(links_[held_].window) || !UpRect(links_[held_].window, window))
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
    if (IconPlace(is)) { // on its way up
        job.upAt = job.upAt < 0 ? now : job.upAt;
        return now - job.upAt < kArriveMs;
    }
    if (!job.opened) {
        if (IsZoomed(h)) {
            if (job.openAt < 0) {
                // An ordinary window first, as large as it is: from there it goes on.
                job.openAt = now;
                RECT frame{};
                WINDOWPLACEMENT wp{sizeof(wp)};
                MONITORINFO mi{sizeof(mi)};
                if (!UpFrame(h, frame) || !GetWindowPlacement(h, &wp) || !GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi))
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
        if (!std::exchange(job.bordered, true))
            job.border = BorderOf(h);
        job.from = RECT{is.left - job.border.left, is.top - job.border.top, is.right - job.border.right, is.bottom - job.border.bottom};
        job.start = now;
    } else if (IsZoomed(h)) {
        return false; // the user maximized it on its way
    }
    const RECT goal = Plus(job.to, job.border);
    if (job.last) {
        // It has the last step: as soon as it has taken it (or some of it: a least size), it is there.
        const bool chromium = Chromium(h), changed = !EqualRect(&is, &job.pace.before), most = job.asked >= RightMost(h);
        const bool heard = Heard(h), answered = changed || (heard && (!chromium || most));
        const double waits = changed ? 2 * StagePace::kWaitMs : !heard ? kBusyMs : kRightMs * (job.asked + 1);
        if (!EqualRect(&is, &goal) && now - job.lastAt < waits)
            return true;
        if (job.follow && Leads())
            return true; // more to come: kept, its borders known
        const RECT has{is.left - job.border.left, is.top - job.border.top, is.right - job.border.right, is.bottom - job.border.bottom};
        if (!job.end.maximize && !EqualRect(&is, &goal) && job.asked < RightMost(h) && !(answered && TakesMore(has, job.to))) {
            // It did not listen, or put itself elsewhere (PutRight).
            ++job.asked;
            job.lastAt = now;
            job.pace.Sent(is, goal, now);
            put_[h] = goal;
            Ask(h);
            return SetWindowPos(h, nullptr, goal.left, goal.top, goal.right - goal.left, goal.bottom - goal.top, kMoveFlags) != FALSE;
        }
        if (answered)
            NoteTaken(h, job.to, has);
        if (const RECT stays = StageShift(has, job.to, within_); !job.end.maximize && !EqualRect(&stays, &has)) { // it takes more: not over the edge
            const RECT at = Plus(stays, job.border);
            SetWindowPos(h, nullptr, at.left, at.top, 0, 0, kMoveFlags | SWP_NOSIZE);
        }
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
    if ((!Heard(h) && now - job.pace.at < StagePace::kMostMs) || !job.pace.Ready(is, now)) // the last one done, not only taken
        return true;
    const float t = job.follow || job.ms <= 0 ? 1.f : float(std::clamp((now - job.start) / job.ms, 0.0, 1.0));
    const float e = StageSlideEase(t);
    const RECT to = t >= 1 ? goal : Plus(StageRectAt(job.from, job.to, e), job.border);
    if (t >= 1)
        job.last = true, job.lastAt = now;
    Ask(h, t >= 1 && !(job.follow && Leads()) ? 2 : 1);
    if (EqualRect(&to, &is))
        return true;
    job.pace.Sent(is, to, now);
    put_[h] = to;
    return SetWindowPos(h, nullptr, to.left, to.top, to.right - to.left, to.bottom - to.top, kMoveFlags) != FALSE; // elevated: not ours to move
}

} // namespace wuyou
