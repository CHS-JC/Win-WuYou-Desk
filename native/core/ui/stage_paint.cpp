// Work&Flow's strip and flight rendering (perspective cards, icons, fade-out blur, and window flights).
#include "ui/stage_manager.h"

#include "clock.h"
#include "performance.h"
#include "shell/patient_call.h"
#include "ui/genie_windows.h"
#include "ui/stage_fade.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace wuyou {

namespace {

constexpr float kHoverGrow = 0.08f, kIntoGrow = 0.07f, kPressShrink = 0.04f;
constexpr float kDimFade = 0.22f, kDimDark = 0.34f; // the cards the pointer is not on, while it is on one
constexpr float kHoverTilt = 0.7f, kDepth = 340, kComeTilt = 34, kKeystone = 0.45f;
constexpr float kStackDx = 9, kStackDy = 8, kStackZ = 26;
constexpr float kShadowDrop = 6, kShadowAlpha = 0.5f;
constexpr double kFlightHoldMs = 150, kFlightFadeMs = 110, kEdgeTurnMs = 140;
constexpr float kRestoreAt = kStageLanded; // of its time: it is there (its window is seen under it: not before, or that is seen round it)
constexpr double kDrawnMs = 150, kSeenLateMs = 200;
constexpr double kSoftMs = 48;       // an older picture comes over its window
constexpr double kAskDownMs = 60;    // let minimize itself, and still up
constexpr double kClearMostMs = 500; // the longest a picture waits, landed, for its window to be wholly back
constexpr double kPlacedMs = 220; // on its way it turns to another place
constexpr double kLookAgainMs = 60;
constexpr int kLooksMost = 4;
constexpr double kOldGoesMs = 16; // one laid out for another size than the window under it has goes at once
constexpr double kNewLookMs = 70, kNewLookInMs = 50; // up so long it is pictured in its new size; that comes over the old one
constexpr float kFanOut = 0.6f;     // the windows behind on a card step out by this under the pointer
constexpr UINT kFlightIdleMs = 60000, kFlightLeanMs = 10000, kFlightOffMs = 500;
// Into the strip: a window is minimized at the latest kDownWaitMs after its picture was first drawn,
// and the picture waits for it at most kHoldMaxMs. Back: the picture fades kUpSettleMs after the
// window is seen up under it, or kUpWaitMs after landing if it is not.
constexpr double kDownWaitMs = 320, kHoldMaxMs = 220, kUpSettleMs = 120, kUpWaitMs = 600;
// The user's minimize covered (CoverMinimize): the picture waits on the window's place for the window to go
// down into the strip at most kCoverMaxMs (an app may ask first, or minimize slowly).
constexpr double kCoverMaxMs = 1000;
constexpr float kCloseR = 11; // DIP

D2D1::Matrix4x4F Tilt(float cx, float cy, float ox, float oy, float angle, float depth, float z)
{
    using M = D2D1::Matrix4x4F;
    return M::Translation(-cx, -cy, 0) * M::RotationY(angle) * M::Translation(cx - ox, cy - oy, z) * M::PerspectiveProjection(depth) *
           M::Translation(ox, oy, 0);
}

float Lerp(float a, float b, float t) { return a + (b - a) * t; }

D2D1_POINT_2F Project(const D2D1_MATRIX_4X4_F& m, float x, float y)
{
    const float px = x * m._11 + y * m._21 + m._41, py = x * m._12 + y * m._22 + m._42, pw = x * m._14 + y * m._24 + m._44;
    return D2D1::Point2F(px / pw, py / pw);
}

float SmoothStep(float a, float b, float x)
{
    const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
    return t * t * (3 - 2 * t);
}

} // namespace

StageManager::Pose StageManager::PoseOf(const Entry& e, size_t j, const WindowPicture& p, float angle) const
{
    const float dir = onRight_ ? -1.f : 1.f;
    const D2D1_RECT_F box = Box(e);
    Pose pose;
    pose.cx = pose.ox = (box.left + box.right) / 2;
    pose.cy = (box.top + box.bottom) / 2;
    pose.oy = pose.cy + kKeystone * (size_.height / 2 - pose.cy);
    pose.angle = angle;
    pose.z = -kStackZ * float(j);
    const float f = std::min(kBoxW / float(p.width), kBoxH / float(p.height)) * std::pow(0.93f, float(j)); // DIP per picture px
    const float w = float(p.width) * f, h = float(p.height) * f;
    const float out = 1 + kFanOut * e.hover.value;
    const float x = pose.cx - w / 2 + dir * kStackDx * out * float(j), y = pose.cy - h / 2 - kStackDy * out * float(j);
    pose.rect = D2D1::RectF(x, y, x + w, y + h);
    return pose;
}

D2D1_POINT_2F StageManager::StripOffset() const
{
    const MONITORINFO mi = MonitorInfo();
    const float s = PopupScale(mi.rcWork);
    return D2D1::Point2F(float(rect_.left - mi.rcMonitor.left) / s, float(rect_.top - mi.rcMonitor.top) / s);
}

StageManager::Pose StageManager::EdgePose() const
{
    const MONITORINFO mi = MonitorInfo();
    const float s = PopupScale(mi.rcWork);
    const float width = float(mi.rcMonitor.right - mi.rcMonitor.left) / s;
    const float x = onRight_ ? width + kBoxW / 2 : -kBoxW / 2, y = StripOffset().y + size_.height / 2;
    Pose b;
    b.rect = D2D1::RectF(x - kBoxW / 2, y - kBoxH / 2, x + kBoxW / 2, y + kBoxH / 2);
    b.cx = b.ox = x;
    b.cy = b.oy = y;
    b.angle = (onRight_ ? -1.f : 1.f) * kTilt;
    return b;
}

bool StageManager::StripPose(HWND window, Pose& pose, bool now)
{
    if (!shown_)
        return false;
    for (const Entry& e : entries_) {
        auto parked = parked_.find(window);
        // More windows than a card shows: the rest lie behind its last picture, and come out from there.
        const size_t at = size_t(std::ranges::find(e.windows, window) - e.windows.begin());
        if (e.windows.empty() || (at == e.windows.size() && (parked == parked_.end() || !HasKey(e.keys, parked->second.key))))
            continue;
        std::wstring key;
        auto p = PictureOf(window, parked != parked_.end() ? parked->second.key : e.keys.front(), key);
        if (!p || !p->ok)
            return false;
        Entry rest = e;
        if (!now)
            rest.y = rest.targetY; // the card under the pointer is a little larger: it lands so
        const float hv = rest.hover.value, k = (1 + kHoverGrow * hv) * (1 - kPressShrink * rest.press.value);
        pose = PoseOf(rest, std::min(at, e.windows.size() - 1), *p, (onRight_ ? -1.f : 1.f) * kTilt * (1 - kHoverTilt * hv));
        pose.rect = D2D1::RectF(pose.cx + (pose.rect.left - pose.cx) * k, pose.cy + (pose.rect.top - pose.cy) * k, pose.cx + (pose.rect.right - pose.cx) * k,
                                pose.cy + (pose.rect.bottom - pose.cy) * k);
        const D2D1_POINT_2F o = StripOffset();
        pose.rect = D2D1::RectF(pose.rect.left + o.x, pose.rect.top + o.y, pose.rect.right + o.x, pose.rect.bottom + o.y);
        pose.cx += o.x, pose.ox += o.x, pose.cy += o.y, pose.oy += o.y;
        return true;
    }
    return false;
}

StageManager::Pose StageManager::PlacePose(const RECT& frame) const
{
    const MONITORINFO mi = MonitorInfo();
    const float s = PopupScale(mi.rcWork);
    Pose pose;
    pose.rect = D2D1::RectF(float(frame.left - mi.rcMonitor.left) / s, float(frame.top - mi.rcMonitor.top) / s, float(frame.right - mi.rcMonitor.left) / s,
                            float(frame.bottom - mi.rcMonitor.top) / s);
    pose.cx = pose.ox = (pose.rect.left + pose.rect.right) / 2;
    pose.cy = pose.oy = (pose.rect.top + pose.rect.bottom) / 2;
    return pose;
}

void StageManager::DrawPicture(Canvas& c, const WindowPicture& p, const std::wstring& key, const Pose& pose, float opacity, float shadow, bool image, int fade)
{
    if (!p.ok || p.width <= 0 || p.height <= 0 || opacity < 0.004f)
        return;
    const float s = c.scale;
    const D2D1::Matrix4x4F m = Tilt(pose.cx * s, pose.cy * s, pose.ox * s, pose.oy * s, pose.angle, kDepth * s, pose.z * s);
    if (fade != 0) {
        DrawFaded(c, p, key, pose, m, opacity, shadow, fade);
        return;
    }
    const D2D1_RECT_F& r = pose.rect;
    const float f = (r.right - r.left) / float(p.width), sp = float(kShadowPad) * f, pp = float(kPicturePad) * f;
    if (shadow > 0.004f && !p.shadow.Empty())
        c.ImagePerspective(key + L"|s", p.shadow, D2D1::RectF(r.left - sp, r.top - sp, r.right + sp, r.bottom + sp),
                           m * D2D1::Matrix4x4F::Translation(0, kShadowDrop * s, 0), kShadowAlpha * opacity * shadow);
    if (image)
        c.ImagePerspective(key, p.image, D2D1::RectF(r.left - pp, r.top - pp, r.right + pp, r.bottom + pp), m, opacity);
}

// An end card's picture and shadow faded away (stage_fade.h): made once a picture, in its own px,
// so they turn with the card. `fade` 1: away down (the last card), -1: away up (the first).
void StageManager::DrawFaded(Canvas& c, const WindowPicture& p, const std::wstring& key, const Pose& pose, const D2D1::Matrix4x4F& m, float opacity,
                             float shadow, int fade)
{
    const D2D1_RECT_F& r = pose.rect;
    const float f = (r.right - r.left) / float(p.width), sp = float(kShadowPad) * f;
    const bool up = fade < 0;
    const std::wstring faded = key + (up ? L"|fu" : L"|fd");
    if (shadow > 0.004f && !p.shadow.Empty()) {
        const float k = float(p.shadow.height) / float(p.height + 2 * kShadowPad); // shadow px a picture px
        const StageFade plain{p.shadow.width, 0, 0};
        const IconImage made = c.Cached(faded + L"|s") ? IconImage{} : FadeAway(p.shadow, float(kShadowPad) * k, float(kShadowPad + p.height) * k, plain, up);
        c.ImagePerspective(faded + L"|s", made, D2D1::RectF(r.left - sp, r.top - sp, r.right + sp, r.bottom + sp),
                           m * D2D1::Matrix4x4F::Translation(0, kShadowDrop * c.scale, 0), kShadowAlpha * opacity * shadow);
    }
    const StageFade sf = StageFadeFor(p.image.width, kBoxW * c.scale);
    const IconImage made = c.Cached(faded) ? IconImage{} : FadeAway(p.image, float(kPicturePad), float(kPicturePad + p.height), sf, up);
    const float pp = (float(kPicturePad) + sf.margin) * f;
    c.ImagePerspective(faded, made, D2D1::RectF(r.left - pp, r.top - pp, r.right + pp, r.bottom + pp), m, opacity);
}

void StageManager::PaintClose(Canvas& c, Entry& e, int index, D2D1_POINT_2F corner, D2D1_POINT_2F at, float shown)
{
    e.closeAt = at;
    if (!closeButton_ || shown < 0.01f)
        return;
    const bool hot = index == closeHot_, down = index == closePressed_;
    const float a = std::clamp(shown, 0.f, 1.f);
    // White, as macOS's close buttons over pictures: a soft shadow under it, the cross dark; greyer pressed.
    const float face = down ? 0.84f : hot ? 0.93f : 1.f;
    c.Circle(corner.x, corner.y + 1, kCloseR + 1.5f, D2D1::ColorF(0, 0, 0, 0.16f * a));
    c.Circle(corner.x, corner.y, kCloseR, D2D1::ColorF(face, face, face, 0.97f * a));
    const bool halo = c.halo;
    c.halo = false;
    c.Glyph(L"\uE711", D2D1::RectF(corner.x - kCloseR, corner.y - kCloseR, corner.x + kCloseR, corner.y + kCloseR), 9,
            D2D1::ColorF(0.11f, 0.11f, 0.13f, 0.9f * a));
    c.halo = halo;
}

void StageManager::PaintEntryIcons(Canvas& c, Entry& e, const Pose& front, D2D1_RECT_F box, float slide, float k, float hv, int index, bool live, bool icons)
{
    const float s = c.scale, dir = onRight_ ? -1.f : 1.f;
    const float cx = (box.left + box.right) / 2, cy = (box.top + box.bottom) / 2;
    const D2D1::Matrix4x4F m = Tilt(front.cx * s, front.cy * s, front.ox * s, front.oy * s, front.angle, kDepth * s, front.z * s);
    const float outer = onRight_ ? front.rect.right : front.rect.left;
    const float bottom = Project(m, outer * s, front.rect.bottom * s).y / s;
    // Up a little out of nothing once the pictures are there, the front app's first.
    const float up = e.icons.Step(true, c.now);
    if (e.icons.moving)
        c.Continue();
    const int iconPx = IconPx(s);
    const std::vector<Set> sets = icons ? IconSets(e) : std::vector<Set>{};
    e.spots.clear();
    // The pointer on them: further apart, so that each can be taken hold of.
    const float apart = 24 + 12 * e.pluck.Step(live && std::ranges::any_of(sets, [&](const Set& set) { return !iconHot_.empty() && set == iconHot_; }), c.now);
    if (e.pluck.moving)
        c.Continue();
    for (size_t j = sets.size(); j-- > 0;) {
        const std::wstring app = AppKeyOf(sets[j].front());
        IconImage icon = tasks_.Icon(app, iconPx);
        if (icon.Empty())
            continue;
        const float come = up >= 1 ? 1.f : SmoothStep(0.18f * float(j), 0.64f + 0.18f * float(j), up);
        if (come < 0.01f)
            continue;
        const float size = IconSize(s) * (0.55f + 0.45f * motion::EaseOutBack(come, 1.4f)) * (sets[j] == iconHot_ ? 1.14f : 1.f);
        const float ix = (onRight_ ? box.right : box.left) + dir * (10 + apart * float(j)), iy = bottom - 6 + 8 * (1 - come);
        if (live && (sets.size() > 1 || SeveralWindows(app)))
            e.spots.emplace_back(sets[j], D2D1::Point2F(cx + (ix - cx) * k + slide, cy + (iy - cy) * k));
        const D2D1_RECT_F ir = D2D1::RectF(ix - size / 2, iy - size / 2, ix + size / 2, iy + size / 2);
        c.AppIcon(L"stage|" + app + L"|" + std::to_wstring(iconPx), icon, ir, come);
        // Two dots, as below its icon in the taskbar: this app has more windows than the one here.
        if (SeveralWindows(app))
            for (const float side : {-1.f, 1.f}) {
                const float x = ix + side * 3.4f, y = ir.bottom + 5;
                c.Circle(x, y + 0.6f, 2.9f, D2D1::ColorF(0, 0, 0, 0.20f * come));
                c.Circle(x, y, 2, D2D1::ColorF(1, 1, 1, 0.92f * come));
            }
    }
    const D2D1_POINT_2F corner = Project(m, front.rect.right * s, front.rect.top * s);
    const D2D1_POINT_2F at{corner.x / s, corner.y / s};
    PaintClose(c, e, index, at, D2D1::Point2F(cx + (at.x - cx) * k + slide, cy + (at.y - cy) * k), live ? hv : 0.f);
}

// A picture darkened where it lies: its outline as the perspective shows it.
void StageManager::PaintShade(Canvas& c, const Pose& pose, float dark)
{
    if (dark < 0.004f)
        return;
    const float s = c.scale, r = 3;
    const D2D1::Matrix4x4F m = Tilt(pose.cx * s, pose.cy * s, pose.ox * s, pose.oy * s, pose.angle, kDepth * s, pose.z * s);
    const D2D1_RECT_F& b = pose.rect;
    const D2D1_POINT_2F centres[4] = {{b.left + r, b.top + r}, {b.right - r, b.top + r}, {b.right - r, b.bottom - r}, {b.left + r, b.bottom - r}};
    std::array<D2D1_POINT_2F, 16> points{};
    for (size_t i = 0; i < points.size(); ++i) {
        const float turn = 3.14159265f * (1 + (float(i / 4) + float(i % 4) / 3) / 2); // from the left, clockwise
        const D2D1_POINT_2F p = Project(m, (centres[i / 4].x + r * std::cos(turn)) * s, (centres[i / 4].y + r * std::sin(turn)) * s);
        points[i] = D2D1::Point2F(p.x / s, p.y / s);
    }
    c.Polygon(points, D2D1::ColorF(0.02f, 0.02f, 0.04f, dark));
}

void StageManager::PaintEntry(Canvas& c, Entry& e, int index, bool live, int fade)
{
    const float dir = onRight_ ? -1.f : 1.f;
    const float hv = e.hover.Step(live && (index == hover_ || index == dragHover_), c.now);
    const float into = e.drop.Step(live && index == dragHover_, c.now);
    const float down = e.press.Step(live && index == pressed_, c.now);
    // The light is on the card the pointer is on, and on the one it carries: the others step back.
    const int lit = dragHover_ >= 0 ? dragHover_ : hover_;
    const float dim = e.dim.Step(live && index != lit && (lit >= 0 || carrying_), c.now);
    if (e.hover.moving || e.dim.moving || e.drop.moving || e.press.moving)
        c.Continue();
    const float rv = Reveal(std::max(index, 0), c.now);
    const float opacity = e.appear * std::clamp(rv * 1.6f, 0.f, 1.f) * (1 - kDimFade * dim);
    // A card whose pictures are all on their way in (or out, or carried) shows once they are there.
    const auto away = [&](HWND h) { return Flying(h) || Carried(h); };
    if (std::ranges::all_of(e.windows, away)) {
        e.icons = motion::Follow{}; // they come up again as the pictures land
        return;
    }
    if (opacity < 0.004f)
        return;
    const D2D1_RECT_F box = Box(e);
    const float cx = (box.left + box.right) / 2, cy = (box.top + box.bottom) / 2;
    const float k = (0.9f + 0.1f * e.appear) * (1 + kHoverGrow * hv + kIntoGrow * into) * (1 - kPressShrink * down);
    // Out of the screen's edge, turning to the eye as it comes.
    const float slide = onRight_ ? (size_.width - box.left + 24) * (1 - rv) : -(box.right + 24) * (1 - rv);
    const float angle = dir * (kTilt * (1 - kHoverTilt * hv) + kComeTilt * (1 - rv));
    // Several pictures fainter as one: each on its own, those behind would show through the front one.
    const bool layered = dim > 0.004f && e.windows.size() > 1;
    if (layered)
        c.BeginLayer(opacity);
    c.BeginGroup(layered ? 1.f : opacity, k, cx, cy, slide, 0);
    // Back to front: the windows behind the most recent one a step inwards, up and away.
    Pose front{};
    bool hasFront = false;
    for (size_t j = e.windows.size(); j-- > 0;) {
        HWND h = e.windows[j];
        if (Flying(h) || Carried(h))
            continue;
        auto parked = parked_.find(h);
        std::wstring key;
        auto p = PictureOf(h, parked != parked_.end() ? parked->second.key : e.keys.front(), key);
        if (!p || !p->ok || p->width <= 0 || p->height <= 0)
            continue;
        const Pose pose = PoseOf(e, j, *p, angle);
        DrawPicture(c, *p, key, pose, 1, 1 + 0.5f * hv, true, fade);
        if (fade == 0) // an end card fades away: a shade would show where it is gone
            PaintShade(c, pose, kDimDark * dim);
        if (!hasFront || j == 0)
            front = pose, hasFront = true;
    }
    if (hasFront)
        PaintEntryIcons(c, e, front, box, slide, k, hv, index, live, fade <= 0); // the last card's would sit in its fade
    c.EndGroup();
    if (layered)
        c.EndLayer();
}

// A flight's time on, one frame. Frame by frame, at most StageStepCap a frame: while windows go down
// or come up the screen may not be composed for a moment; the picture waits rather than jumps. False:
// it ends now, undrawn.
bool StageManager::AdvanceFlight(double now, Flight& f)
{
    const double step = f.last > 0 ? std::clamp(now - f.last, 0.0, StageStepCap()) : 0.0;
    f.last = now;
    if (f.hold) {
        // On the window's place until the window is down under it (FlightShown minimizes it, or lets the
        // user's minimize go: a cover waits for AdoptMinimized to fly it on).
        f.held += step;
        if (f.down && f.held >= kDownWaitMs) {
            if (revealOnPresent_)
                Reveal();
            GoDown(f); // no frame reported shown: down anyway
        }
        // An app from the Store takes a third of a second from the click on its button until it goes: told so itself, it goes now.
        if (f.cover && f.letAt >= 0 && ClockMs() - f.letAt >= kAskDownMs) {
            f.letAt = -1;
            if (IsWindow(f.window) && !IsIconic(f.window) && IsWindowVisible(f.window) && (genie::StoreFrame(f.window) || StageGlide::Chromium(f.window)))
                ShowWindowAsync(f.window, SW_MINIMIZE);
        }
        if (f.cover && f.held >= kCoverMaxMs) {
            if (!IsWindow(f.window) || !IsIconic(f.window))
                return false; // the app kept it up (it asked first): the window is still under its picture
            f.cover = false;  // down, not taken into the strip: off to the screen's edge
        }
        if (!f.down && !f.cover && (!IsWindow(f.window) || IsIconic(f.window) || f.held >= kHoldMaxMs))
            f.hold = false;
    } else {
        f.elapsed += SeenStep(f.drawn, f.shown, f.unseenMs, step);
    }
    if (!std::exchange(f.drawn, true) || (f.soft && f.down && f.held < kSoftMs)) // (not all there yet: its window stays)
        f.shown = flight_.Presents() + 1; // this frame
    if (f.toStrip)
        return true;
    if (f.unseen && f.up < 0 && IsWindow(f.window) && !IsIconic(f.window) && IsWindowVisible(f.window) && !glide_.ComingUp(f.window))
        f.up = std::max(0.0, f.elapsed);
    LookAhead(now, f);
    if (f.unseen && !f.restored && glide_.Veiled(f.window)) {
        // Up under its picture and drawn: the picture fades as it lands, nothing to wait for.
        if (f.elapsed >= kRestoreAt * inMs_ && f.up >= 0 &&
            ((f.elapsed - f.up >= kDrawnMs && glide_.SizedFor(f.window) >= 0) || f.elapsed >= inMs_ + kSeenLateMs)) {
            f.restored = true;
            f.up = f.elapsed;
            YieldStrip(f.window);
            glide_.Reveal(f.window);
            if (f.activate)
                EnqueueAction({Action::Kind::Activate, f.window});
        }
        f.fadeAt = f.elapsed + kClearMostMs;
        return true;
    }
    if (f.unseen && f.restored) {
        // As its window is given back it can be gone for a frame: seen through a picture half faded, that was a flicker.
        if (f.clearAt < 0 && (glide_.ClearFor(f.window) >= StageGlide::kClearMs || f.elapsed - f.up >= kClearMostMs))
            f.clearAt = f.elapsed;
        f.fadeAt = f.clearAt >= 0 ? f.clearAt : f.elapsed + kClearMostMs;
        return true;
    }
    if (f.elapsed >= kRestoreAt * inMs_ && !f.restored) {
        f.unseen = false; // it could not be brought up unseen: as it lands
        f.up = -1;
        YieldStrip(f.window);
        glide_.Reveal(f.window);
        f.restored = true;
        restoring_[f.window] = GetTickCount64();
        EnqueueAction({f.activate ? Action::Kind::Activate : Action::Kind::ShowQuietly, f.window});
    }
    // The picture fades once the window is up under it: an app slow to come back is not left a hole.
    f.fadeAt = inMs_ + kFlightHoldMs;
    if (f.restored && IsWindow(f.window)) {
        if (f.up < 0 && f.elapsed < inMs_ + kUpWaitMs && !IsIconic(f.window) && IsWindowVisible(f.window))
            f.up = f.elapsed;
        f.fadeAt = f.up >= 0 ? std::max(f.fadeAt, f.up + kUpSettleMs) : inMs_ + kUpWaitMs;
    }
    return true;
}

// One that lands in another size than it was pictured in: the window is there already, unseen, and laid out for it. That comes
// over the old picture on the way, where all of it moves, not as it lands, where everything else stands still.
void StageManager::LookAhead(double now, Flight& f)
{
    if (!f.unseen || !(f.other || f.look) || f.after || f.up < 0)
        return;
    const auto p = pictures_.find(f.window);
    if (!f.looked) {
        if (f.elapsed - f.up < kNewLookMs || !glide_.Veiled(f.window))
            return;
        f.looked = true;
        f.lookAt = f.elapsed;
        f.lookGen = p != pictures_.end() ? p->second.gen : 0;
        RequestPicture(f.window, true, kUnseenLook);
        return;
    }
    // (One that comes back maximized may be a border larger or smaller than its place.)
    const int w = f.to.right - f.to.left, h = f.to.bottom - f.to.top, about = f.look ? std::max(8, std::max(w, h) / 32) : 2;
    if (p != pictures_.end() && p->second.gen != f.lookGen && p->second.large && p->second.large->ok && std::abs(p->second.large->width - w) <= about &&
        std::abs(p->second.large->height - h) <= about) {
        f.after = p->second.large;
        f.afterKey = L"stage|w|" + std::to_wstring(reinterpret_cast<uintptr_t>(f.window)) + L"|" + std::to_wstring(p->second.gen) + L"|L";
        f.afterAt = now;
    } else if (f.look && f.elapsed - f.lookAt > kLookAgainMs && ++f.looks < kLooksMost) {
        f.looked = false; // nothing in it yet
    }
}

StageManager::Pose StageManager::PlaceAt(const Flight& f, double now)
{
    return f.placedAt < 0 ? f.place : Between(f.placed, f.place, SmoothStep(0.f, 1.f, float((now - f.placedAt) / kPlacedMs)));
}

// The area has become another one while it is on its way out of the strip: on to its new place from where it is.
bool StageManager::Redirect(HWND h, const RECT& to)
{
    const auto f = std::ranges::find_if(flights_, [h](const Flight& x) { return x.window == h && !x.toStrip; });
    if (f == flights_.end())
        return false;
    if (EqualRect(&f->to, &to))
        return true;
    const double now = ClockMs();
    f->placed = PlaceAt(*f, now);
    f->placedAt = now;
    f->place = PlacePose(to);
    const bool sized = to.right - to.left != f->to.right - f->to.left || to.bottom - to.top != f->to.bottom - f->to.top;
    f->to = to;
    if (sized) { // its picture is made for another size
        f->large = f->other = f->after = nullptr;
        f->looked = false;
        f->afterAt = -1;
        f->madeOf = 0;
        SetLarge(*f, to);
    }
    if (!f->restored)
        glide_.Expect(h, to);
    else if (!IsIconic(h)) // seen already, but under its picture
        glide_.To(h, to, 0, {});
    return true;
}

// Where it is by now, and how large what is in it.
void StageManager::MoveFlight(double now, Flight& f)
{
    const float t = float(std::clamp(f.elapsed / FlightMs(f), 0.0, 1.0));
    const StageStep step = StageFlightStep(t, f.toStrip);
    Pose a = f.toStrip ? f.place : f.from, b = f.toStrip ? Pose{} : PlaceAt(f, now);
    f.fades = 1;
    if (f.toStrip) {
        // The strip is not out: into the screen's edge. It may come out, or go, on the way: from one to the other softly.
        const bool card = StripPose(f.window, b);
        const float to = card ? 0.f : 1.f;
        const float by = float(std::clamp(now - f.edgeAt, 0.0, 40.0) / kEdgeTurnMs);
        f.edge = f.edge < 0 ? to : std::clamp(to, f.edge - by, f.edge + by);
        f.edgeAt = now;
        if (f.edge > 0) {
            b = card ? Between(b, EdgePose(), f.edge) : EdgePose();
            f.fades = 1 - f.edge * step.x * step.x;
        }
    }
    f.at = Flown(a, b, step);
    const float had = float(f.had.cx) / PopupScale(MonitorInfo().rcWork);
    const auto card = [had](const Pose& p) { return had > 0 ? (p.rect.right - p.rect.left) / had : 0.f; };
    const float from = f.begun > 0 ? f.begun : f.toStrip ? 1.f : card(a);
    f.scale = had > 0 ? StageLength(from, f.toStrip ? card(b) : 1.f, step.size) : 0.f;
}

// A picture as it lies in a frame of another size, `scale` large: cut where that ends sooner.
void StageManager::DrawWithin(Canvas& c, const WindowPicture& p, const std::wstring& key, const Pose& pose, SIZE had, float scale, float opacity)
{
    if (!p.ok || p.width <= 0 || p.height <= 0 || opacity < 0.004f)
        return;
    const float s = c.scale, x = scale * float(had.cx) / s / float(p.width), y = scale * float(had.cy) / s / float(p.height); // DIP a px of it
    const float pad = float(kPicturePad);
    D2D1_RECT_F from = D2D1::RectF(0, 0, float(p.width) + 2 * pad, float(p.height) + 2 * pad);
    if (const float wide = (pose.rect.right - pose.rect.left) / x; wide < float(p.width))
        from.right = pad + wide;
    if (const float tall = (pose.rect.bottom - pose.rect.top) / y; tall < float(p.height))
        from.bottom = pad + tall;
    const float left = pose.rect.left - pad * x, top = pose.rect.top - pad * y;
    c.ImagePerspective(key, p.image, D2D1::RectF(left, top, left + from.right * x, top + from.bottom * y),
                       Tilt(pose.cx * s, pose.cy * s, pose.ox * s, pose.oy * s, pose.angle, kDepth * s, pose.z * s), opacity, &from);
}

// The icon in the middle of a stand (MakeStand): on its card at first, then as large as in a window that is just starting.
void StageManager::DrawStandIcon(Canvas& c, const Flight& f, float grown, float opacity)
{
    if (f.icon.Empty() || !f.picture || f.picture->width <= 0)
        return;
    const float s = c.scale, onCard = 52 * (f.from.rect.right - f.from.rect.left) * s / float(f.picture->width);
    const D2D1_RECT_F& r = f.at.rect;
    const float size = std::min(Lerp(onCard, 96, grown), 0.6f * std::min(r.right - r.left, r.bottom - r.top)), x = (r.left + r.right) / 2,
                y = (r.top + r.bottom) / 2;
    c.ImagePerspective(f.iconKey, f.icon, D2D1::RectF(x - size / 2, y - size / 2, x + size / 2, y + size / 2),
                       Tilt(f.at.cx * s, f.at.cy * s, f.at.ox * s, f.at.oy * s, f.at.angle, kDepth * s, f.at.z * s), opacity);
}

void StageManager::StepShade(Flight& f, float size, double now)
{
    f.shade = StageShadeStep(f.shade, StageFlightShade(size, f.toStrip, f.bare, f.toStrip ? f.hold : f.restored), now - f.shadeAt);
    f.shadeAt = now;
}

// The flight drawn where it is now (MoveFlight), its picture faded from `fadeAt` (back) unless `layered` (the layer
// it is drawn in fades). True: it has landed (and faded).
bool StageManager::DrawFlight(Canvas& c, Flight& f, double fadeAt, bool layered)
{
    const float t = float(std::clamp(f.elapsed / FlightMs(f), 0.0, 1.0));
    const StageStep step = StageFlightStep(t, f.toStrip);
    float opacity = f.fades;
    const double over = f.elapsed - fadeAt;
    if (f.soft)
        opacity *= float(std::clamp(f.held / kSoftMs, 0.0, 1.0));
    if (!f.toStrip && over > 0 && !layered)
        opacity = 1 - float(std::clamp(over / kFlightFadeMs, 0.0, 1.0));
    if (!f.toStrip && over > 0 && f.other && !f.after && f.restored)
        opacity = over < kOldGoesMs ? 1.f : 0.f;
    const Pose& p = f.at;
    const float toPlace = f.toStrip ? 1 - step.size : step.size;
    const bool there = f.large && (!(f.other || f.seen) || c.Cached(f.largeKey));
    const float large = !there                      ? 0.f :
                        f.seen && !f.seen->smallToo ? 1.f :
                        f.stand                     ? SmoothStep(0.15f, 0.8f, toPlace) :
                                                      StageSharp((p.rect.right - p.rect.left) * c.scale, float(f.picture->width));
    StepShade(f, step.size, c.now);
    const float shade = f.shade * (1 + 0.5f * step.lean); // lifted on its way
    // Laid out for another size, the one is not seen through the other.
    const float after = !f.after ? 0.f : f.other ? 1.f : SmoothStep(0.f, 1.f, float((c.now - f.afterAt) / kNewLookInMs));
    const bool evenly = f.other && there && f.scale > 0 && c.Hardware();
    DrawPicture(c, *f.picture, f.stand ? f.standKey : f.key, p, opacity, shade, !evenly && large < 0.999f && after < 0.999f);
    if (evenly && after < 0.999f) { // the same thing twice, in the same place: the one that is sharp while it is small goes
        DrawPicture(c, *f.large, f.largeKey, p, opacity, 0.f);
        DrawWithin(c, *f.picture, f.key, p, f.had, f.scale, opacity * (1 - large));
    } else if (large > 0 && after < 0.999f) {
        DrawPicture(c, *f.large, f.largeKey, p, opacity * large, 0.f);
    }
    if (f.stand && after < 0.999f)
        DrawStandIcon(c, f, toPlace, opacity);
    if (after > 0)
        DrawPicture(c, *f.after, f.afterKey, p, opacity * after, 0.f);
    return f.toStrip ? t >= 1 : over >= kFlightFadeMs;
}

float StageManager::CarryLift() const
{
    const RECT zone = Zone();
    const float s = PopupScale(WorkArea());
    const float off = float(onRight_ ? zone.left - carryAt_.x : carryAt_.x - zone.right) / s;
    return SmoothStep(-40.f, 160.f, off);
}

// A card carried out of the strip: where window j's picture is, under the pointer (flight DIP). It
// turns to the eye and grows a little as it leaves the strip.
StageManager::Pose StageManager::Between(const Pose& a, const Pose& b, float e)
{
    Pose p;
    p.rect = D2D1::RectF(Lerp(a.rect.left, b.rect.left, e), Lerp(a.rect.top, b.rect.top, e), Lerp(a.rect.right, b.rect.right, e),
                         Lerp(a.rect.bottom, b.rect.bottom, e));
    p.cx = Lerp(a.cx, b.cx, e), p.cy = Lerp(a.cy, b.cy, e), p.ox = Lerp(a.ox, b.ox, e), p.oy = Lerp(a.oy, b.oy, e);
    p.angle = Lerp(a.angle, b.angle, e), p.z = Lerp(a.z, b.z, e);
    return p;
}

// On its way: across, up and down, size and turn each at their own pace (ui/stage_motion.h).
StageManager::Pose StageManager::Flown(const Pose& a, const Pose& b, const StageStep& s)
{
    const float w = StageLength(a.rect.right - a.rect.left, b.rect.right - b.rect.left, s.size);
    const float h = StageLength(a.rect.bottom - a.rect.top, b.rect.bottom - b.rect.top, s.size);
    const float x = Lerp((a.rect.left + a.rect.right) / 2, (b.rect.left + b.rect.right) / 2, s.x);
    const float y = Lerp((a.rect.top + a.rect.bottom) / 2, (b.rect.top + b.rect.bottom) / 2, s.y);
    Pose p;
    p.rect = D2D1::RectF(x - w / 2, y - h / 2, x + w / 2, y + h / 2);
    p.cx = Lerp(a.cx, b.cx, s.x), p.cy = Lerp(a.cy, b.cy, s.y), p.ox = Lerp(a.ox, b.ox, s.x), p.oy = Lerp(a.oy, b.oy, s.y);
    p.angle = Lerp(a.angle, b.angle, s.turn), p.z = Lerp(a.z, b.z, s.turn);
    return p;
}

// A card carried: off the strip, each picture grows into the window as it would join the stage if let go
// there (CarryTargets), under the pointer where it holds it, as macOS lifts a window out of its strip.
StageManager::Pose StageManager::CarryPose(size_t j, const WindowPicture& p) const
{
    const Pose card = CardCarryPose(j, p);
    const std::vector<RECT> targets = CarryTargets();
    const Pose held = j >= targets.size() || IsRectEmpty(&targets[j]) ? card : Between(card, PlacePose(targets[j]), SmoothStep(0.f, 1.f, CarryLift()));
    if (!carrySeen_ || plucked_.value >= 1)
        return held;
    // Out of the fan: from where it lay there, on under the pointer.
    const MONITORINFO mi = MonitorInfo();
    const float s = PopupScale(mi.rcWork), x = float(carryAt_.x - mi.rcMonitor.left) / s, y = float(carryAt_.y - mi.rcMonitor.top) / s;
    Pose seen;
    seen.rect = D2D1::RectF(x + carrySeen_->left, y + carrySeen_->top, x + carrySeen_->right, y + carrySeen_->bottom);
    seen.cx = seen.ox = (seen.rect.left + seen.rect.right) / 2;
    seen.cy = seen.oy = (seen.rect.top + seen.rect.bottom) / 2;
    return Between(seen, held, plucked_.value);
}

StageManager::Pose StageManager::CardCarryPose(size_t j, const WindowPicture& p) const
{
    const MONITORINFO mi = MonitorInfo();
    const float s = PopupScale(mi.rcWork), dir = onRight_ ? -1.f : 1.f, lift = CarryLift(), k = 1 + 0.14f * lift;
    Pose pose;
    pose.cx = pose.ox = float(carryAt_.x - mi.rcMonitor.left) / s - carryGrab_.x;
    pose.cy = pose.oy = float(carryAt_.y - mi.rcMonitor.top) / s - carryGrab_.y;
    const float back = float(j) + carryDepth_ * (1 - plucked_.value); // taken out from behind others: it comes forward
    pose.angle = dir * kTilt * (1 - lift);
    pose.z = -kStackZ * back;
    const float f = std::min(kBoxW / float(p.width), kBoxH / float(p.height)) * std::pow(0.93f, back) * k;
    const float w = float(p.width) * f, h = float(p.height) * f;
    const float x = pose.cx - w / 2 + dir * kStackDx * k * back, y = pose.cy - h / 2 - kStackDy * k * back;
    pose.rect = D2D1::RectF(x, y, x + w, y + h);
    return pose;
}

void StageManager::PaintCarry(Canvas& c)
{
    if (!carrying_)
        return;
    plucked_.Step(true, c.now);
    if (plucked_.moving)
        c.Continue();
    for (size_t j = carryWindows_.size(); j-- > 0;) {
        const HWND h = carryWindows_[j];
        auto parked = parked_.find(h);
        std::wstring key;
        auto p = parked != parked_.end() ? PictureOf(h, parked->second.key, key) : nullptr;
        if (!p || !p->ok || p->width <= 0 || p->height <= 0)
            continue;
        // Grown past the card, its picture near the window's size takes over (as in a flight).
        const Pose pose = CarryPose(j, *p);
        const auto pic = pictures_.find(h);
        const bool hasLarge = key.starts_with(L"stage|w|") && pic != pictures_.end() && pic->second.large && pic->second.large->ok;
        const float large = hasLarge ? StageSharp((pose.rect.right - pose.rect.left) * c.scale, float(p->width)) : 0.f;
        DrawPicture(c, *p, key, pose, 1, 1 + 0.6f * CarryLift(), large < 0.999f); // lifted: a deeper shadow
        if (large > 0)
            DrawPicture(c, *pic->second.large, key + L"|L", pose, large, 0.f);
    }
    PaintPlucked(c);
}

// One a frame, on the layer while it is there and nothing on it shows.
void StageManager::PaintWarm(Canvas& c)
{
    if (warm_.empty() || !flightUnseen_ || !flights_.empty() || !slides_.empty() || carrying_) {
        warm_.clear();
        return;
    }
    const HWND h = warm_.back();
    warm_.pop_back();
    const auto parked = parked_.find(h);
    if (!warm_.empty())
        c.Continue();
    if (parked == parked_.end())
        return;
    Flight f;
    f.window = h;
    f.picture = PictureOf(h, parked->second.key, f.key);
    if (!f.picture || !f.picture->ok || !f.key.starts_with(L"stage|w|"))
        return;
    SetLarge(f, parked->second.frame);
    c.Ready(f.key, f.picture->image);
    c.Ready(f.key + L"|s", f.picture->shadow);
    if (f.large && !f.other)
        c.Ready(f.largeKey, f.large->image);
    MakeLarge(c, f);
}

// The pictures in flight, over everything: into the strip (the card shows them once they land) or
// back to their windows' places (the windows come up under them, then they fade); and a card carried.
void StageManager::PaintFlights(Canvas& c)
{
    const bool drew = !flights_.empty() || !slides_.empty(), unseen = flightUnseen_;
    bool ended = false;
    flightsPainted_ = drew || carrying_; // FlightShown: a frame of the layer's own to show
    PaintPreview(c);
    PaintSlides(c);
    // The windows of one pick come up together, and their pictures fade as one, once the last is up: in one
    // layer, so where one lies over another only the one in front shows, as on the screen under them (faded
    // one by one, a picture behind showed through the window in front as a ghost).
    // Each sets off a little after the one before it: the last to be up counts.
    std::unordered_map<unsigned, double> overOf;
    std::unordered_map<unsigned, int> count;
    for (Flight& f : flights_) {
        f.cut = !AdvanceFlight(c.now, f);
        if (!f.toStrip && f.batch != 0 && !f.cut) {
            auto [at, fresh] = overOf.try_emplace(f.batch, f.elapsed - f.fadeAt);
            at->second = std::min(at->second, f.elapsed - f.fadeAt);
            ++count[f.batch];
        }
        if (!f.cut) {
            MoveFlight(c.now, f);
            MakeLarge(c, f);
            if (f.seen)
                StepSeen(c, f);
        }
    }
    unsigned layer = 0; // the batch whose layer is pushed
    auto endLayer = [&] {
        if (layer != 0)
            c.EndLayer();
        layer = 0;
    };
    // Those going into the strip first, those coming out of it over them: the set picked comes to the front,
    // its pictures growing out of their card in front of the set it takes the place of (drawn under that one,
    // a maximized window grew unseen behind it and was there all at once).
    for (const bool back : {false, true})
        for (Flight& f : flights_) {
            if (f.cut || f.toStrip == back)
                continue;
            const auto at = !f.toStrip && f.batch != 0 ? overOf.find(f.batch) : overOf.end();
            const double over = at != overOf.end() ? at->second : f.elapsed - f.fadeAt;
            const bool layered = at != overOf.end() && count[f.batch] > 1 && over > 0;
            if (layer != (layered ? f.batch : 0)) {
                endLayer();
                if (layered) {
                    c.BeginLayer(1 - float(std::clamp(over / kFlightFadeMs, 0.0, 1.0)));
                    layer = f.batch;
                }
            }
            f.cut = DrawFlight(c, f, f.elapsed - over, layered);
        }
    endLayer();
    for (auto it = flights_.begin(); it != flights_.end();) {
        if (!it->cut) {
            ++it;
            continue;
        }
        // Up again: its own animations back (maximize, restore, close stay Windows' own); minimized on the
        // stage, its picture covers it first and turns them off just then (CoverMinimize). Minimizing it there
        // sends it into the strip: it is looked at as the stage's from now.
        if (!it->toStrip && minimizeToStrip_ && enabled_ && !IsIconic(it->window)) {
            RECT r{};
            up_[it->window] = UpFrame(it->window, r) ? r : PlaceOf(it->window);
        }
        if (!it->toStrip && IsWindow(it->window) && !IsIconic(it->window)) {
            SetTransitions(it->window, true);
            if (StageGlide::Chromium(it->window))
                looks_[it->window] = GetTickCount64() + kLookMs; // is there anything in it?
        }
        it = flights_.erase(it);
        ended = true;
        surface_.Invalidate(); // the card shows its picture now
    }
    if (ended && flights_.empty() && shrinkAfterFlight_)
        ScheduleOldLargeShrinks();
    // The cover of the window whose minimize button is under the pointer (PrimeCover), drawn ahead on the
    // layer while it is unseen (in an empty region since a frame before this one): a minimize then only
    // shows the layer, its picture on the screen from DWM's next frame, with no frame of its own to wait
    // for (that wait let the window go a frame or two before its picture showed).
    primedShown_ = nullptr;
    if (!drew && !carrying_ && unseen && primedSeen_ && SeenGoesOn(*primedSeen_, c.now))
        c.Continue();
    const bool asSeen = !drew && !carrying_ && unseen && primedSeen_ && TakeSeen(c, *primedSeen_) && primedSeen_->hwnd == primed_;
    if (!drew && !carrying_ && unseen && primed_ && primedPicture_) {
        Flight f;
        f.window = primed_;
        f.picture = primedPicture_;
        f.key = primedKey_;
        f.place = PlacePose(primedFrame_);
        f.toStrip = f.hold = true; // (its window is beneath: no shadow)
        if (asSeen) {
            f.place = PlacePose(primedSeen_->at);
            f.large = SeenPicture(*primedSeen_);
            f.largeKey = primedSeen_->key;
            f.seen = *primedSeen_;
        } else {
            SetLarge(f, primedFrame_);
        }
        MoveFlight(c.now, f);
        MakeLarge(c, f);
        DrawFlight(c, f, 0, false);
        primedShown_ = primed_;
    }
    PaintCarry(c);
    PaintWarm(c);
    if (!flights_.empty() || !slides_.empty() || drew) {
        c.Continue();
    } else if (!carrying_ && preview_.empty()) {
        // Clicks go through until the next flight; the layer goes if none comes for a while, its pictures at once.
        if (!unseen)
            flight_.ForgetImages();
        HRGN none = CreateRectRgn(0, 0, 0, 0);
        if (!SetWindowRgn(flight_.Hwnd(), none, FALSE))
            DeleteObject(none);
        flightUnseen_ = true;
        revealOnPresent_ = false;
        Pace(false);
        PatientFrames(nullptr, 0);
        SetTimer(flight_.Hwnd(), kFlightTimer, !enabled_ ? kFlightOffMs : Lean() ? kFlightLeanMs : kFlightIdleMs, nullptr);
        if (primed_ && !unseen)
            c.Continue(); // drawn the next frame, once the empty region has hidden the layer
    }
}

void StageManager::Paint(Canvas& c)
{
    const bool moving = Animate(c.now);
    // A window of the stage held over the strip, off its cards: the strip lights up, where it will wait.
    const float out = outCue_.Step(dragOut_ && shown_, c.now);
    if (outCue_.moving)
        c.Continue();
    if (out > 0.004f && !entries_.empty()) {
        const D2D1_RECT_F first = Box(entries_.front()), last = Box(entries_.back());
        const D2D1_RECT_F column = D2D1::RectF(first.left - 14, std::min(first.top, last.top) - 14, first.right + 14, std::max(first.bottom, last.bottom) + 28);
        const D2D1_COLOR_F edge = D2D1::ColorF(1, 1, 1, 0.22f * out), in = D2D1::ColorF(1, 1, 1, 0.06f * out); // light from the screen's edge
        c.Gradient(column, 18, onRight_ ? in : edge, onRight_ ? edge : in, false);
    }
    for (Entry& e : leaving_)
        PaintEntry(c, e, -1, false);
    // More sets than the strip holds (the wheel pages through them): the last card blurs more and
    // more down to nothing, the first the same way up, so the strip reads as one that goes on (#112).
    // Not round, an end it is at has nothing past it, so its card stays clear.
    const bool more = scrollCount_ > entries_.size() && entries_.size() > 1;
    const bool wrap = scroll_.Wrap(), above = more && (wrap || scroll_.Offset() > 0),
               below = more && (wrap || scroll_.Offset() + entries_.size() < scrollCount_);
    for (size_t i = 0; i < entries_.size(); ++i)
        PaintEntry(c, entries_[i], int(i), true, below && i + 1 == entries_.size() ? 1 : above && i == 0 ? -1 : 0);
    UpdateRegion(moving);
    if (moving)
        c.Continue();
    else if (!shown_ || (entries_.empty() && leaving_.empty()))
        SetTimer(surface_.Hwnd(), kHideTimer, 1, nullptr); // back in the edge, or the last card gone: not from inside a paint
}

} // namespace wuyou
