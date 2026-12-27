// What a window shows right now, as the picture over it (ui/live_window.h): for the moment it is minimized, maximized or
// restored. The pictures taken of it before are a second old, or older; what had changed since, the bar of a document viewer
// that had come out, the button under the pointer lit, went or came in one frame as such a picture was laid over the window,
// and again as it came back: a flash.
//
// The capture is opened while the pointer is near the window's caption buttons. Its newest frame is made a picture on the
// graphics card, on the layer that is there but unseen, so on the click it only has to be shown. The last one flies into the
// strip, and becomes the window's picture for its card and for its way back.
#include "ui/stage_manager.h"

#include "render/capture_origin.h"
#include "ui/popup_theme.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace wuyou {

namespace {

constexpr UINT kSeenMs = 1500;         // the capture stays open so long after the pointer was last near the buttons
constexpr double kSeenAgainMs = 120;   // a new frame came: others may follow it
constexpr int kStandInPx = 320;

SIZE SizeOf(const RECT& r) { return {r.right - r.left, r.bottom - r.top}; }

} // namespace

// The pointer is near the caption buttons of `window` (null: of none any more).
void StageManager::SeenSoon(HWND window)
{
    if (!window) {
        if (primedSeen_)
            DropSeen(*primedSeen_);
        primedSeen_.reset();
        soon_.clear();
        return;
    }
    LiveSoon(std::span(&window, 1), kSeenMs);
    const auto soon = soon_.find(window);
    if (soon == soon_.end() || soon->second->Now() == LiveWindow::State::Failed) {
        if (primedSeen_)
            DropSeen(*primedSeen_);
        primedSeen_.reset();
        return;
    }
    RECT at{}, whole{};
    if (!SeenFrame(window, at, &whole))
        return;
    if (primedSeen_ && primedSeen_->hwnd == window && primedSeen_->window == soon->second && EqualRect(&primedSeen_->whole, &whole))
        return;
    if (primedSeen_)
        DropSeen(*primedSeen_);
    primedSeen_ = AsSeen{};
    AsSeen& a = *primedSeen_;
    a.hwnd = window;
    a.window = soon->second;
    a.at = at;
    a.whole = whole;
    a.corner = WindowCornerPx(window);
    a.key = L"stage|w|" + std::to_wstring(reinterpret_cast<uintptr_t>(window)) + L"|c" + std::to_wstring(++seenNth_);
}

void StageManager::DropSeen(const AsSeen& a)
{
    const auto uses = [&a](const auto& x) { return x.largeKey == a.key; };
    if (a.made && std::ranges::none_of(flights_, uses) && std::ranges::none_of(slides_, uses))
        flight_.ForgetImage(a.key);
}

// The newest frame, made a picture. False: there is none yet.
bool StageManager::TakeSeen(Canvas& c, AsSeen& a)
{
    if (!a.window || !c.Hardware())
        return false;
    if (a.window->Now() == LiveWindow::State::Runs && a.window->Origin() != int(CaptureOf::Other)) {
        const SIZE size = SizeOf(a.at);
        a.window->Room(size);
        const SIZE all = SizeOf(a.whole);
        POINT from{a.at.left - a.whole.left, a.at.top - a.whole.top};
        const bool framed = a.window->Origin() == int(CaptureOf::Frame);
        if (a.window->Origin() == int(CaptureOf::Window)) {
            const RECT border = BorderOf(a.hwnd);
            from = {from.x - border.left, from.y - border.top};
        }
        bool anew = false;
        if (LiveWindow::Frame frame; a.window->Next(c.D2D(), 0, -1, frame)) {
            a.fits = from.x >= 0 && from.y >= 0 && from.x + size.cx <= frame.size.cx + 1 && from.y + size.cy <= frame.size.cy + 1 &&
                     (!framed || (std::abs(all.cx - frame.size.cx) <= 2 && std::abs(all.cy - frame.size.cy) <= 2));
            a.frame = std::move(frame);
            a.from = from;
            a.size = {std::min(size.cx, a.frame.size.cx - from.x), std::min(size.cy, a.frame.size.cy - from.y)};
            a.newAt = c.now;
            anew = true;
        }
        if (const auto seen = a.window->Look(true)) { // known a frame later
            const bool loose = seen->lines.Loose(), empty = StageBlank(seen->lines, {}, true);
            anew |= loose != a.loose || empty == a.proved;
            a.loose = loose;
            a.proved = !empty;
        }
        if (a.frame.bitmap && a.fits && a.proved && (anew || !a.made || !c.Cached(a.key)))
            a.made = c.MakeSeen(a.key, a.frame.bitmap.get(), D2D1::Point2F(float(a.from.x), float(a.from.y)), D2D1::SizeU(UINT32(a.size.cx), UINT32(a.size.cy)),
                                float(kPicturePad), a.corner, a.loose);
    }
    return a.made && a.fits && a.proved && c.Cached(a.key);
}

// Its size and corners; its px are on the graphics card alone.
std::shared_ptr<const WindowPicture> StageManager::SeenPicture(const AsSeen& a)
{
    WindowPicture p;
    p.image.width = a.size.cx + 2 * kPicturePad, p.image.height = a.size.cy + 2 * kPicturePad;
    p.width = a.size.cx, p.height = a.size.cy, p.corner = a.corner, p.ok = true;
    return std::make_shared<const WindowPicture>(std::move(p));
}

// There is no card's picture of it in this size: one with nothing in it stands for its shape until there is.
std::shared_ptr<const WindowPicture> StageManager::SeenStandIn(const AsSeen& a)
{
    WindowPicture p;
    const float by = std::min(1.f, float(kStandInPx) / float(std::max({a.size.cx, a.size.cy, 1L})));
    p.width = std::max(1, int(std::lround(float(a.size.cx) * by)));
    p.height = std::max(1, int(std::lround(float(a.size.cy) * by)));
    p.image.width = p.width + 2 * kPicturePad, p.image.height = p.height + 2 * kPicturePad;
    p.ok = true;
    return std::make_shared<const WindowPicture>(std::move(p));
}

// What is seen of `window`, its frame `whole`, ready to be shown: taken over by who shows it.
std::optional<StageManager::AsSeen> StageManager::Seen(HWND window, const RECT& whole)
{
    if (!primedSeen_ || primedSeen_->hwnd != window || !primedSeen_->made || !primedSeen_->fits || !primedSeen_->proved ||
        !EqualRect(&primedSeen_->whole, &whole))
        return std::nullopt;
    return std::exchange(primedSeen_, std::nullopt);
}

// A flight whose picture is that: anew until its window goes; then the last frame is read back, a step in each of its frames.
void StageManager::StepSeen(Canvas& c, Flight& f)
{
    AsSeen& a = *f.seen;
    if (f.hold && f.down) {
        TakeSeen(c, a);
    } else if (a.window && !a.asked) {
        a.asked = true;
        if (!a.made || !a.fits || !a.proved || !a.window->Keep(a.from, a.size)) { // the picture there was stays the one of its card
            a.frame = {};
            a.window = nullptr;
        }
    } else if (a.window) {
        if (auto copy = a.window->Kept()) {
            const float s = PopupScale(WorkArea());
            const auto hold = std::make_shared<LiveWindow::Copy>(std::move(*copy));
            SnapshotsOf(f.window).RequestOf(f.window, hold, hold->bgra, hold->size, hold->stride, a.corner, int(kBoxW * kPictureScale * s),
                                            int(kBoxH * kPictureScale * s), kPictureRadius * kPictureScale * s, kLargeMax, kSeenLook);
            a.frame = {};
            a.window = nullptr; // the capture ends
        }
    }
}

// The pictures made of it are there: the small one shows what the large one does, and takes its place as it gets small.
void StageManager::SeenKept(HWND window, const std::shared_ptr<const WindowPicture>& picture, unsigned gen)
{
    for (Flight& f : flights_)
        if (f.window == window && f.toStrip && f.seen) {
            f.picture = picture;
            f.key = L"stage|w|" + std::to_wstring(reinterpret_cast<uintptr_t>(window)) + L"|" + std::to_wstring(gen);
            f.seen->smallToo = true;
        }
}

// Does more of it come? Else the layer, unseen, is not drawn again and again.
bool StageManager::SeenGoesOn(const AsSeen& a, double now)
{
    return a.window && (a.window->Now() == LiveWindow::State::Starting || !a.proved || now - a.newAt < kSeenAgainMs);
}

} // namespace wuyou
