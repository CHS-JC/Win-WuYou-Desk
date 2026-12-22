// The genie's flights (genie_minimize.h): a window's picture over it, its way into the icon and back out, on the
// GPU through the bar's renderer (GenieHost), or painted on the effect's own surface where there is none.
#include "clock.h"
#include "log.h"
#include "ui/genie_minimize.h"
#include "ui/genie_windows.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace wuyou {

using namespace genie;

namespace {

// A covered window still up this long after its flight began did not go down. An app acting on its button a
// while after the click (one whose title bar is its own, as File Explorer's, busy) has time to.
constexpr double kGateGraceMs = 650;
// A window under its picture is off the screen this long before the picture bends away (a frame), at the latest
// kGoingMs after Windows said that it goes down.
constexpr double kGoneMs = 12, kGoingMs = 250;
constexpr double kRiseLingerMs = 450; // the bar stays up this long after a window has landed in it (or come out)
constexpr double kPourSettleMs = 100; // the icon stays raised this long past the flight (a covered window waits for its app first)
constexpr double kHoldMs = 90;
constexpr int kRows = 64, kBoundsPadPx = 8;
constexpr wchar_t kOverlayClass[] = L"WuYouGenieOverlay";
constexpr UINT_PTR kStateTimer = 0x4754, kHwIdleTimer = 0x4755;
constexpr UINT kStateMs = 16;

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
                                 kOverlayClass, L"WuYou Genie Overlay", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, instance_, nullptr);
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

bool GenieMinimize::InFlight(HWND window) const
{
    return std::ranges::any_of(flights_, [window](const Flight& f) { return f.window == window; }) ||
           std::ranges::any_of(hwFlights_, [window](const HardwareFlight& f) { return f.window == window; });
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

void GenieMinimize::Rise(HWND window) const
{
    if (rise_)
        rise_(window, flightMs_ + dissolveMs_ + kRiseLingerMs, flightMs_ + dissolveMs_ + kPourSettleMs);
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

// A restore's window told to come up, its picture still over it: the picture goes on to dissolve once it is seen drawn.
void GenieMinimize::LookAtRestored(const std::vector<GenieFlightFrame>& frames, double nowMs)
{
    for (const GenieFlightFrame& fr : frames) {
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
}

// A covered window gone down without its minimize event (or before it): its flight starts. One still up
// a while after: the app did not minimize it, and its picture is taken away.
void GenieMinimize::SettleCovered(double nowMs)
{
    for (HardwareFlight& hf : hwFlights_) {
        if (!hf.gated || hf.confirmed)
            continue;
        // It pours once the window has been off the screen for a frame, so what is behind it never shows the window's
        // last moments; one that said it goes down but takes its time pours all the same.
        if (hf.goneAtMs == 0.0 && OffScreen(hf.window))
            hf.goneAtMs = nowMs;
        const bool gone = hf.goneAtMs > 0.0 && nowMs - hf.goneAtMs >= kGoneMs;
        const bool slow = hf.goingAtMs > 0.0 && nowMs - hf.goingAtMs >= kGoingMs;
        if (gone || slow) {
            hf.confirmed = true;
            Log(L"genie: %p went down %.0f ms after its picture was put over it%s", hf.window, nowMs - hf.launchedMs, gone ? L"" : L" (still going)");
            stateMachine_.NotifyWindowDown(hf.window, nowMs);
        } else if (hf.goingAtMs == 0.0 && hf.goneAtMs == 0.0 && nowMs - hf.launchedMs >= kGateGraceMs) {
            hf.confirmed = true;
            Log(L"genie: %p stayed up under its picture %.0f ms; the picture is taken away", hf.window, nowMs - hf.launchedMs);
            stateMachine_.Cancel(hf.id);
        }
    }
}

// A flight goes on to `phase`; `landed`: those out of their icon, whose windows are told to come up.
void GenieMinimize::NewPhase(HardwareFlight& hf, GenieFlightPhase phase, double nowMs, std::vector<uint64_t>& landed)
{
    hf.phaseStartMs = nowMs;
    if (phase == GenieFlightPhase::RestoreHolding && hf.window && IsWindow(hf.window) && !hf.restoreTransitions) {
        AcquireTransitions(hf.window);
        hf.restoreTransitions = true;
    }
    // Out of its icon, about to come up maximized over a bar: the bar goes now, under the picture,
    // and the picture waits for it, so the window shows whole, never its bottom strip a moment later.
    if (phase == GenieFlightPhase::RestoreHolding && hf.window && IsWindow(hf.window)) {
        if (land_)
            hf.clearAtMs = nowMs + land_(hf.window);
        landed.push_back(hf.id);
    }
    if (phase == GenieFlightPhase::Dissolving && hf.isRestore && !hf.drawn && hf.window && IsWindow(hf.window))
        Log(L"genie: restore of %p not seen drawn %.0f ms after it was told to come up (%d look%s); its picture dissolves", hf.window, nowMs - hf.askedAtMs,
            hf.probes, hf.probes == 1 ? L"" : L"s");
}

// The restore steps just run can wait on the app (a busy browser takes its time to come up): each
// picture's hold counts from when its window was told, so a slow app does not lose its picture at once.
// (By id: a restore step waiting on its app can let other events in, and those can change the flights.)
void GenieMinimize::NoteAsked(const std::vector<uint64_t>& landed, double nowMs)
{
    for (const uint64_t id : landed) {
        const auto hf = std::ranges::find_if(hwFlights_, [id](const HardwareFlight& f) { return f.id == id; });
        if (hf == hwFlights_.end())
            continue;
        hf->askedAtMs = ClockMs();
        stateMachine_.RestoreAsked(hf->window, hf->askedAtMs);
        Log(L"genie: restore of %p out of its icon; told to come up in %.0f ms%s", hf->window, hf->askedAtMs - nowMs,
            hf->clearAtMs > nowMs ? L", the bar under it goes" : L"");
    }
}

// The flights no longer among `frames` go, and what they held of their windows. True: some did.
bool GenieMinimize::DropLanded(const std::vector<GenieFlightFrame>& frames)
{
    bool dropped = false;
    for (auto it = hwFlights_.begin(); it != hwFlights_.end();) {
        if (std::ranges::any_of(frames, [&](const GenieFlightFrame& fr) { return fr.id == it->id; })) {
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
        dropped = true;
    }
    return dropped;
}

void GenieMinimize::TickHardwareFlights(double nowMs)
{
    if (!hardwareHost_ || hwFlights_.empty()) {
        if (hwOverlay_)
            KillTimer(hwOverlay_, kStateTimer);
        return;
    }
    const std::vector<GenieFlightFrame> before = stateMachine_.ActiveFrames();
    LookAtRestored(before, nowMs);
    SettleCovered(nowMs);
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
            NewPhase(hf, nextIt->phase, nowMs, landed);
        }
    }
    if (DropLanded(after)) // before the callbacks: one may launch a flight, which `after` does not know
        needRepublish = true;
    for (const auto& cb : due)
        cb();
    NoteAsked(landed, nowMs);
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

} // namespace wuyou
