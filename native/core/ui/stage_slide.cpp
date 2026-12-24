// Windows on the stage going to another size there: their pictures slide, drawn by the graphics card, while the windows
// themselves are unseen (shell/stage_veil.h), take their new size once and have the way's time to draw themselves in it.
// The picture is not stretched: it keeps its size, cut where its place is smaller, plain in the window's own
// background colour where it is larger. Once the window has drawn itself in its new size, that comes over it, still on the way.
//
// A window the user maximizes or restores (its button, a double click on its title bar), or that is fitted into another
// work area, changes itself: its picture is over it first, then it is let do so, unseen, and the picture grows or shrinks
// to what it made of it (SlideOver).
//
// One that only moves goes itself (ui/stage_glide.h): nothing in it changes. So does one no picture is taken of in time.
#include "ui/stage_manager.h"

#include "log.h"
#include "ui/stage_motion.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace wuyou {

namespace {

constexpr double kSlideMs = 400;             // at normal speed (stageInSpeed)
constexpr LONG kSlidePx = 24;                // a smaller change of size is made by the window itself
constexpr ULONGLONG kPictureWaitMs = 200;    // for the pictures of all that go together
constexpr ULONGLONG kPictureSoonMs = 90;     // after that an earlier one does, about its size: standing still is seen, that is not
constexpr ULONGLONG kPictureNewMs = 250;     // one this new needs no other: what is in a window changes any moment (a chat, a page)
constexpr ULONGLONG kPictureOldMs = 1500;    // and an older one than this shows what is no longer there
constexpr double kLookMs = 70;               // a window in its new size this long is pictured, unseen (as good as drawn: kDrawnMs)
constexpr double kAfterMs = 150;             // that picture coming over the old one
constexpr double kVeilWaitMs = 120;          // the picture stands still over its window until that is unseen
constexpr double kDrawnMs = 110;             // a window in its new size this long has drawn itself
constexpr double kLateMs = 500;              // after landing: seen, drawn or not
constexpr double kSlideFadeMs = 140, kSlideStepMs = 34;
constexpr double kLetMs = 60;                // the longest a window waits to be let change itself, its picture over it
constexpr double kNewWayPart = 0.45;         // of the time, at least, for the way to where it really went

LONG At(LONG a, LONG b, float t) { return a + LONG(std::lround(float(b - a) * t)); }

bool Fits(const WindowPicture& p, const RECT& frame, bool about)
{
    const LONG w = frame.right - frame.left, h = frame.bottom - frame.top;
    return p.ok && std::abs(p.width - w) <= (about ? w / 3 : 2) && std::abs(p.height - h) <= (about ? h / 3 : 2);
}

} // namespace

RECT StageManager::SlideRect(const Slide& s) const
{
    const float e = StageEase(float(std::clamp(s.elapsed / s.ms, 0.0, 1.0)));
    return RECT{At(s.from.left, s.to.left, e), At(s.from.top, s.to.top, e), At(s.from.right, s.to.right, e), At(s.from.bottom, s.to.bottom, e)};
}

StageManager::Slide* StageManager::SlideOf(HWND h)
{
    const auto it = std::ranges::find_if(slides_, [h](const Slide& s) { return s.window == h; });
    return it != slides_.end() ? &*it : nullptr;
}

bool StageManager::Moving(HWND h) const
{
    return glide_.Moving(h) || std::ranges::any_of(slides_, [h](const Slide& s) { return s.window == h; });
}

// Another size: its picture slides there. False: it goes itself.
bool StageManager::SlideTo(HWND h, const RECT& to, const StageGlide::End& end, double part)
{
    Slide* old = SlideOf(h);
    RECT is{};
    if (old && old->going)
        is = SlideRect(*old);
    else if (!SeenFrame(h, is))
        return false;
    const bool sizes = std::abs((is.right - is.left) - (to.right - to.left)) > kSlidePx || std::abs((is.bottom - is.top) - (to.bottom - to.top)) > kSlidePx;
    if (!old && !sizes && !end.maximize && !IsZoomed(h))
        return false;
    glide_.Stop(h);
    Slide s;
    if (old) {
        LetChange(*old);
        s = std::move(*old);
        s.itself = s.waits = s.looked = false;
        if (s.after) { // what is seen of it by now
            s.large = std::exchange(s.after, nullptr);
            s.largeKey = std::exchange(s.afterKey, {});
            s.afterAt = -1;
        }
    } else
        slides_.emplace_back(), old = &slides_.back();
    s.window = h;
    s.from = is;
    s.to = to;
    s.end = end;
    s.ms = kSlideMs * (inMs_ / kStageInMs) * std::max(part, 0.75);
    s.elapsed = 0;
    s.revealed = s.fadeAt = -1;
    if (s.under) // turned on its way: its picture goes on from where it is
        glide_.Under(h, to, end);
    *old = std::move(s);
    if (!old->going) {
        old->since = GetTickCount64();
        if (!SlidePicture(*old) && !old->asked) {
            old->asked = true;
            Picture& p = pictures_[h];
            old->askedGen = p.gen;
            p.taken = old->since;
            RequestPicture(h, true);
        }
        SetTimer(surface_.Hwnd(), kSlideTimer, USER_TIMER_MINIMUM, nullptr); // once all that go together are told
    }
    return true;
}

// What is seen of it: a maximized one can lie a little over the screen's edges.
bool StageManager::SeenFrame(HWND h, RECT& frame) const
{
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))))
        return false;
    if (IsZoomed(h)) {
        const RECT screen = MonitorInfo().rcMonitor, whole = frame;
        IntersectRect(&frame, &whole, &screen);
    }
    return !IsRectEmpty(&frame);
}

bool StageManager::SlideOver(HWND h, const RECT& to, bool waits, std::function<void()>& release)
{
    if (!Active() || carrying_ || dragWindow_ || linked_ || !InStage(h) || !TileUp(h) || Flying(h) || Moving(h) || glide_.Veiled(h) || IsHungAppWindow(h))
        return false;
    Slide s;
    s.window = h;
    s.itself = s.asked = true; // there is no time for another picture
    if (!SeenFrame(h, s.from) || !SlidePicture(s))
        return false;
    s.to = to;
    s.waits = waits;
    s.ms = kSlideMs * (inMs_ / kStageInMs);
    s.since = GetTickCount64();
    s.going = true;
    s.release = std::move(release);
    SetTransitions(h, false);
    if (primedShown_ == h)
        primedShown_ = nullptr; // drawn ahead for a minimize: the same picture at the same place
    primed_ = nullptr;
    primedPicture_ = nullptr;
    slides_.push_back(std::move(s));
    Launch();
    return true;
}

void StageManager::LetChange(Slide& s)
{
    if (!s.release)
        return;
    releases_.push_back(std::exchange(s.release, nullptr)); // off any pass over the slides
    if (!PostMessageW(flight_.Hwnd(), kReleaseMessage, 0, 0))
        RunReleases();
}

// Its picture as it is now, at its own size (`about`: or one a little larger or smaller, cut or drawn out).
bool StageManager::SlidePicture(Slide& s, bool about)
{
    if (s.large)
        return true;
    const auto p = pictures_.find(s.window);
    if (p == pictures_.end() || !p->second.gen || !p->second.picture || !p->second.large || !Fits(*p->second.large, s.from, about) ||
        (about && std::abs(p->second.full.cx - p->second.large->width) > 2)) // (kept smaller: it is not in the screen's px)
        return false;
    const bool came = s.asked && !s.itself && p->second.gen != s.askedGen;
    if (!came && GetTickCount64() - p->second.seen > (s.itself ? kFreshMs : about ? kPictureOldMs : kPictureNewMs))
        return false;
    s.picture = p->second.picture;
    s.large = p->second.large;
    s.tone = PictureTone(*s.picture);
    s.key = L"stage|w|" + std::to_wstring(reinterpret_cast<uintptr_t>(s.window)) + L"|" + std::to_wstring(p->second.gen);
    s.largeKey = s.key + L"|L";
    return true;
}

// Those told to go set off together, once their pictures are there; one without goes itself.
void StageManager::StartSlides()
{
    const ULONGLONG now = GetTickCount64();
    bool late = false, waits = false;
    for (Slide& s : slides_)
        if (!s.going)
            late |= now - s.since >= kPictureWaitMs, waits |= !SlidePicture(s, now - s.since >= kPictureSoonMs);
    if (waits && !late)
        return; // the timer comes again
    KillTimer(surface_.Hwnd(), kSlideTimer);
    std::vector<Slide> without;
    bool any = false;
    for (Slide& s : slides_) {
        if (s.going)
            continue;
        if (!s.large || !IsWindow(s.window) || IsIconic(s.window) || Flying(s.window)) {
            without.push_back(s);
            continue;
        }
        s.going = any = true;
        SetTransitions(s.window, false); // it changes unseen (GlideDone gives them back)
    }
    std::erase_if(slides_, [](const Slide& s) { return !s.going; });
    for (const Slide& s : without)
        if (IsWindow(s.window) && !IsIconic(s.window) && !Flying(s.window)) {
            Log(L"stage: %p goes without a picture", s.window);
            glide_.To(s.window, s.to, s.ms, s.end);
        }
    if (any)
        Launch();
    SyncWatchTimer(now);
}

// It is wanted elsewhere: seen again where it is.
void StageManager::StopMove(HWND h)
{
    glide_.Stop(h);
    if (Slide* s = SlideOf(h))
        LetChange(*s);
    if (std::erase_if(slides_, [h](const Slide& s) { return s.window == h; }) > 0 && flight_.Visible())
        flight_.Invalidate();
    glide_.Reveal(h, true);
}

void StageManager::StopSlides()
{
    for (Slide& s : slides_)
        LetChange(s);
    slides_.clear();
    KillTimer(surface_.Hwnd(), kSlideTimer);
    glide_.RevealAll();
}

// A frame with their pictures was shown: their windows go under them.
void StageManager::SlidesShown()
{
    for (Slide& s : slides_)
        if (s.going && s.drawn && !s.under && ++s.shown >= 2) {
            s.under = true;
            s.itself ? glide_.Hide(s.window) : glide_.Under(s.window, s.to, s.end);
        } else if (s.release && s.under && (glide_.Veiled(s.window) || s.held >= kLetMs)) {
            LetChange(s);
        }
}

void StageManager::PaintSlide(Canvas& c, const Slide& s, const D2D1_RECT_F& at, float opacity)
{
    if (opacity < 0.004f)
        return;
    const float in = s.after ? StageEase(float(std::clamp((c.now - s.afterAt) / kAfterMs, 0.0, 1.0))) : 0.f;
    const bool whole = in >= 1 && float(s.after->width) + 1 >= (at.right - at.left) * c.scale && float(s.after->height) + 1 >= (at.bottom - at.top) * c.scale;
    if (opacity < 1)
        c.BeginLayer(opacity); // as one: the lower ones would show through the upper
    if (!whole) {
        c.Plain(at, s.large->corner, s.tone);
        c.ImageWithin(s.largeKey, s.large->image, float(kPicturePad), at, s.large->corner);
    }
    if (in > 0)
        c.ImageWithin(s.afterKey, s.after->image, float(kPicturePad), at, s.after->corner, in);
    if (opacity < 1)
        c.EndLayer();
}

void StageManager::PaintSlides(Canvas& c)
{
    bool ended = false;
    for (Slide& s : slides_) {
        if (!s.going)
            continue;
        const double step = s.last > 0 ? std::clamp(c.now - s.last, 0.0, kSlideStepMs) : 0.0;
        s.last = c.now;
        s.drawn = true;
        const double sized = s.under ? glide_.SizedFor(s.window) : -1; // -1: not under it yet
        if (RECT is{}; s.itself && !s.release && sized >= 0 && s.revealed < 0 && SeenFrame(s.window, is) && !StageNearRect(is, s.to, 2)) {
            s.from = SlideRect(s); // it went elsewhere: on to there
            s.to = is;
            s.ms = std::max(s.ms - s.elapsed, kNewWayPart * s.ms);
            s.elapsed = 0;
        }
        if (s.release || (s.waits && sized < 0))
            s.held += step;
        else if (s.moving || (s.under && glide_.Veiled(s.window)) || s.held >= kVeilWaitMs)
            s.moving = true, s.elapsed += step;
        else
            s.held += step;
        if (s.revealed < 0 && s.elapsed >= 0.6 * s.ms && (sized >= kDrawnMs || s.elapsed >= s.ms + kLateMs)) {
            s.revealed = s.elapsed;
            s.fadeAt = std::max(0.72 * s.ms, s.elapsed + StageGlide::kRevealMs);
            glide_.Reveal(s.window);
        }
        if (sized >= kLookMs && !s.release && !std::exchange(s.looked, true)) {
            const auto had = pictures_.find(s.window);
            s.lookGen = had != pictures_.end() ? had->second.gen : 0;
            RequestPicture(s.window, true, kUnseenLook);
        }
        if (s.looked && !s.after)
            if (const auto p = pictures_.find(s.window);
                p != pictures_.end() && p->second.gen != s.lookGen && p->second.large && Fits(*p->second.large, s.to, false)) {
                s.after = p->second.large;
                s.afterKey = L"stage|w|" + std::to_wstring(reinterpret_cast<uintptr_t>(s.window)) + L"|" + std::to_wstring(p->second.gen) + L"|L";
                s.afterAt = c.now;
            }
        const float opacity = s.fadeAt < 0 ? 1.f : 1 - float(std::clamp((s.elapsed - s.fadeAt) / kSlideFadeMs, 0.0, 1.0));
        const Pose pose = PlacePose(SlideRect(s));
        DrawPicture(c, *s.picture, s.key, pose, opacity, s.revealed < 0 ? 1.f : 0.f, false);
        PaintSlide(c, s, pose.rect, opacity);
        if (opacity <= 0 || !IsWindow(s.window) || IsIconic(s.window) || !IsWindowVisible(s.window)) {
            LetChange(s);
            glide_.Reveal(s.window);
            s.window = nullptr;
            ended = true;
        }
    }
    if (ended) {
        std::erase_if(slides_, [](const Slide& s) { return !s.window; });
        if (slides_.empty())
            PostMessageW(surface_.Hwnd(), kGlidedMessage, 0, 0);
    }
}

} // namespace wuyou
