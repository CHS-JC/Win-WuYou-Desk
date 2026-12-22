// Pure Genie continuous mesh geometry, tight flight bounds, and flight state machine.
#pragma once

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace wuyou {

inline constexpr int kGenieGridCols = 24;
inline constexpr int kGenieGridRows = 64;
// Of a flight's rows, this many shape the part of the picture inside the icon (its rounded end), when there is one.
inline constexpr int kGenieBowlRows = 16;
// The share of the icon's plate the picture narrows to, either side of its middle (the icon itself, inside its plate).
inline constexpr float kGenieIconShare = 0.40f;
inline constexpr float kGenieMinExtentPx = 2.0f;
inline constexpr int kGenieDefaultPicturePadPx = 2;

inline constexpr double kGenieFlightMs = 560.0;
inline constexpr double kGenieCoverTimeoutMs = 120.0;
// The bar's click sends a window down with nothing holding the system back (no button kept pressed, as at
// its own minimize button): it waits longer for the picture to be over the window, whose first frame can
// take this long on a large screen (a swap chain the size of the screen, its picture uploaded), rather than
// the window going and what is behind it showing for a moment before the picture.
inline constexpr double kGenieDockCoverTimeoutMs = 350.0;
// A covered window (BeginMinimize's awaitDown) is gone in this long at the latest once its minimize was let
// go: the flight starts as it goes (NotifyWindowDown), or then.
inline constexpr double kGenieDownTimeoutMs = 400.0;
// A restored window reports visible before its own frames are composed (often 60-100 ms later, longer on 4K),
// so the picture holds until the window is seen drawn (GenieMinimize looks), then a settle time, before it
// dissolves; never past the max hold, counted from when the window was told to come up (RestoreAsked): a
// browser comes up blank for 100-200 ms, and dissolving into that was a flash of an empty window.
inline constexpr double kGenieRestoreSettleMs = 110.0;
inline constexpr double kGenieRestoreMaxHoldMs = 600.0;
inline constexpr double kGenieDissolveMs = 160.0;

struct GenieTiming {
    double flightMs = kGenieFlightMs;
    double dissolveMs = kGenieDissolveMs;
};

inline GenieTiming GenieTimingForSpeed(std::wstring_view speed)
{
    if (speed == L"fastest")
        return {280.0, 95.0};
    if (speed == L"fast")
        return {400.0, 125.0};
    if (speed == L"slow")
        return {760.0, 200.0};
    return {560.0, 160.0};
}

// genieQuality: whether the genie keeps its pictures of windows sharp (whole, at the screen's resolution).
// "auto" is sharp on a PC with no battery (a desktop: memory to spare, a large screen) and efficient on one with.
inline bool GenieSharpFor(std::wstring_view quality, bool hasBattery)
{
    if (quality == L"sharp")
        return true;
    if (quality == L"efficient")
        return false;
    return !hasBattery;
}

// Vertex layout matching shaders/genie.hlsl VSIn (32 bytes, 16-byte aligned).
struct GenieVertex {
    float x = 0.0f;            // NDC (-1..1, screen-top = +1)
    float y = 0.0f;
    float u = 0.0f;            // Texture UV (0..1)
    float v = 0.0f;
    float edgeU = 0.0f;        // Content-local 0..1 coord for fwidth() edge AA
    float edgeV = 0.0f;
    float clipSignedPx = 0.0f; // SV_ClipDistance0: >= 0 short of the icon's line, < 0 where the picture has gone in
    float pad = 0.0f;
};
static_assert(sizeof(GenieVertex) == 32);

enum class GenieDirection { Down, Up, Right, Left };

struct GenieMeshInput {
    RECT fromRect{};
    RECT toRect{};
    RECT surfaceBounds{};
    int texWidth = 0;
    int texHeight = 0;
    int picWidth = 0;
    int picHeight = 0;
    int padPx = kGenieDefaultPicturePadPx;
    float t = 0.0f;
    int cols = kGenieGridCols;
    int rows = kGenieGridRows;
    GenieDirection direction = GenieDirection::Down;
    bool inferDirection = true;
};

struct GenieMeshOutput {
    std::vector<GenieVertex> vertices;
    std::vector<uint16_t> indices;
    float opacity = 0.0f;
    bool degenerate = false;
};

inline float GenieSmoothStep(float a, float b, float x)
{
    if (b <= a)
        return x >= b ? 1.0f : 0.0f;
    const float u = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return u * u * (3.0f - 2.0f * u);
}

inline float GenieLerp(float a, float b, float t) { return a + (b - a) * t; }

inline GenieDirection InferGenieDirection(const RECT& fromRect, const RECT& toRect)
{
    const float ww = std::max(1.0f, static_cast<float>(fromRect.right - fromRect.left));
    const float wh = std::max(1.0f, static_cast<float>(fromRect.bottom - fromRect.top));
    const float wcx = 0.5f * static_cast<float>(fromRect.left + fromRect.right);
    const float wcy = 0.5f * static_cast<float>(fromRect.top + fromRect.bottom);
    const float icx = 0.5f * static_cast<float>(toRect.left + toRect.right);
    const float icy = 0.5f * static_cast<float>(toRect.top + toRect.bottom);
    const bool vertical = std::abs(icy - wcy) * ww >= std::abs(icx - wcx) * wh;
    if (vertical)
        return icy >= wcy ? GenieDirection::Down : GenieDirection::Up;
    return icx >= wcx ? GenieDirection::Right : GenieDirection::Left;
}

// The way a window pours into its icon: toward the edge of the screen its Dock sits on (`dock`), as macOS
// pours every window down into a Dock at the bottom, whatever side of the icon the window is on; guessed
// from where the window lies only without a Dock edge, or for a window wholly past the icon's line (on a
// screen set lower than the Dock's), which cannot pour toward that edge.
inline GenieDirection GenieDirectionToward(const RECT& fromRect, const RECT& toRect, std::optional<GenieDirection> dock)
{
    if (dock) {
        const LONG icx = (toRect.left + toRect.right) / 2, icy = (toRect.top + toRect.bottom) / 2;
        const bool before = *dock == GenieDirection::Down  ? fromRect.top < icy :
                            *dock == GenieDirection::Up    ? fromRect.bottom > icy :
                            *dock == GenieDirection::Right ? fromRect.left < icx :
                                                             fromRect.right > icx;
        if (before)
            return *dock;
    }
    return InferGenieDirection(fromRect, toRect);
}

namespace detail {

struct GenieRowSlices {
    std::vector<float> a;
    std::vector<float> v; // each row's place in the picture, 0 (its near edge) to 1 (its far edge)
    std::vector<float> lo;
    std::vector<float> hi;
    bool vertical = true;
    float sign = 1.0f;
    float aEnd = 0.0f;
    float clip = 0.0f; // the line the picture is swallowed at (the icon's far edge): nothing past it is drawn
    bool valid = false;
};

inline GenieRowSlices ComputeGenieRows(const GenieMeshInput& in, float t, int rows)
{
    GenieRowSlices s;
    const GenieDirection dir = in.inferDirection ? InferGenieDirection(in.fromRect, in.toRect) : in.direction;
    s.vertical = (dir == GenieDirection::Down || dir == GenieDirection::Up);
    s.sign = (dir == GenieDirection::Down || dir == GenieDirection::Right) ? 1.0f : -1.0f;

    const float wLeft = static_cast<float>(in.fromRect.left);
    const float wTop = static_cast<float>(in.fromRect.top);
    const float wRight = static_cast<float>(in.fromRect.right);
    const float wBottom = static_cast<float>(in.fromRect.bottom);
    const float iLeft = static_cast<float>(in.toRect.left);
    const float iTop = static_cast<float>(in.toRect.top);
    const float iRight = static_cast<float>(in.toRect.right);
    const float iBottom = static_cast<float>(in.toRect.bottom);
    const float icx = 0.5f * (iLeft + iRight);
    const float icy = 0.5f * (iTop + iBottom);

    const float a0 = s.vertical ? (s.sign > 0.0f ? wTop : -wBottom) : (s.sign > 0.0f ? wLeft : -wRight);
    const float a1 = s.vertical ? (s.sign > 0.0f ? wBottom : -wTop) : (s.sign > 0.0f ? wRight : -wLeft);
    const float b0 = s.vertical ? wLeft : wTop;
    const float b1 = s.vertical ? wRight : wBottom;
    s.aEnd = s.vertical ? s.sign * icy : s.sign * icx; // the icon's middle line
    const float iconHalf = kGenieIconShare * std::max(0.0f, s.vertical ? (iRight - iLeft) : (iBottom - iTop));
    const float bowl = std::max(1.0f, kGenieIconShare * std::max(0.0f, s.vertical ? (iBottom - iTop) : (iRight - iLeft)));
    const float aTip = s.aEnd + bowl; // the icon's far edge: the last of the picture goes in here
    const float iconMid = s.vertical ? icx : icy;

    // As macOS pours a window into its Dock icon: the window's far edge is drawn into the icon while its sides
    // bend into the lamp's neck, as wide as the icon at its middle; past the middle the picture fills the icon,
    // rounding off to the icon's far edge, and the whole picture slides down the neck into it, swallowed there,
    // its near edge going in last. Never cut off flat across the icon, nor squeezed short of it. A window lying
    // past the icon (a maximized one's bottom, under the Dock) has that part drawn into it too.
    const float bend = GenieSmoothStep(0.0f, 0.40f, t);
    const float stretch = GenieSmoothStep(0.0f, 0.45f, t);
    const float slide = GenieSmoothStep(0.2f, 1.0f, t);
    const float neck = std::max(kGenieMinExtentPx, s.aEnd - a0); // the window's near edge to the icon's middle
    const float path = std::max(kGenieMinExtentPx, aTip - a0);   // ... and to its far edge
    const float farEdge = GenieLerp(a1, aTip, stretch);
    const float span = farEdge - a0; // the picture's length along the way
    const float shift = slide * path;
    s.clip = std::max(aTip, farEdge);
    // Only what is short of the icon's far edge has rows: those through the icon set closer together, so its
    // rounded end is round, and each row takes the part of the picture that lies there.
    const float vis0 = a0 + shift;
    const float vis1 = std::min(farEdge + shift, s.clip);
    if (span < kGenieMinExtentPx || vis1 - vis0 < kGenieMinExtentPx)
        return s; // nothing left short of the icon's far edge
    float split = std::clamp(s.aEnd, vis0, vis1);
    const int bowlRows = vis1 - split >= 1.0f ? (split - vis0 >= 1.0f ? std::min(rows / 3, kGenieBowlRows) : rows) : 0;
    const int bodyRows = rows - bowlRows;
    if (bodyRows == 0)
        split = vis0;
    const size_t n = static_cast<size_t>(rows) + 1;
    s.a.resize(n);
    s.v.resize(n);
    for (int r = 0; r <= rows; ++r) {
        float a = vis0;
        if (r <= bodyRows && bodyRows > 0)
            a = GenieLerp(vis0, split, static_cast<float>(r) / static_cast<float>(bodyRows));
        else if (r > bodyRows)
            a = GenieLerp(split, vis1, std::sin(1.57079633f * static_cast<float>(r - bodyRows) / static_cast<float>(bowlRows)));
        s.a[static_cast<size_t>(r)] = a;
        s.v[static_cast<size_t>(r)] = std::clamp((a - shift - a0) / span, 0.0f, 1.0f);
    }

    s.lo.resize(n);
    s.hi.resize(n);
    float maxCrossWidth = 0.0f;
    for (int r = 0; r <= rows; ++r) {
        // The neck stays where it is while the picture slides down it: a row's width is set by where it is.
        const float a = s.a[static_cast<size_t>(r)];
        float k = bend, half = iconHalf;
        if (a <= s.aEnd) {
            k = bend * GenieSmoothStep(0.0f, 1.0f, std::clamp((a - a0) / neck, 0.0f, 1.0f));
        } else {
            const float q = std::clamp((a - s.aEnd) / bowl, 0.0f, 1.0f);
            half = iconHalf * std::sqrt(std::max(0.0f, 1.0f - q * q)); // the icon's round far half
        }
        float lo = GenieLerp(b0, iconMid - half, k);
        float hi = GenieLerp(b1, iconMid + half, k);
        if (hi < lo) {
            const float mid = 0.5f * (lo + hi);
            lo = mid;
            hi = mid;
        }
        s.lo[static_cast<size_t>(r)] = lo;
        s.hi[static_cast<size_t>(r)] = hi;
        maxCrossWidth = std::max(maxCrossWidth, hi - lo);
    }
    s.valid = maxCrossWidth >= kGenieMinExtentPx;
    return s;
}

} // namespace detail

inline bool FillGenieVertices(const GenieMeshInput& in, std::vector<GenieVertex>& vertices)
{
    vertices.clear();
    const int64_t surfW = static_cast<int64_t>(in.surfaceBounds.right) - in.surfaceBounds.left;
    const int64_t surfH = static_cast<int64_t>(in.surfaceBounds.bottom) - in.surfaceBounds.top;
    if (!std::isfinite(in.t) || in.texWidth <= 0 || in.texHeight <= 0 || in.picWidth <= 0 || in.picHeight <= 0 || in.padPx < 0 || surfW <= 0 || surfH <= 0 ||
        in.fromRect.right <= in.fromRect.left || in.fromRect.bottom <= in.fromRect.top)
        return false;

    const float t = std::clamp(in.t, 0.0f, 1.0f);
    const int cols = std::clamp(in.cols, 1, 128);
    const int rows = std::clamp(in.rows, 1, 256);
    const detail::GenieRowSlices s = detail::ComputeGenieRows(in, t, rows);
    if (!s.valid)
        return false;

    const float uMin = std::clamp(static_cast<float>(in.padPx) / static_cast<float>(in.texWidth), 0.0f, 1.0f);
    const float uMax = std::clamp(static_cast<float>(in.padPx + in.picWidth) / static_cast<float>(in.texWidth), uMin, 1.0f);
    const float vMin = std::clamp(static_cast<float>(in.padPx) / static_cast<float>(in.texHeight), 0.0f, 1.0f);
    const float vMax = std::clamp(static_cast<float>(in.padPx + in.picHeight) / static_cast<float>(in.texHeight), vMin, 1.0f);
    const float surfLeft = static_cast<float>(in.surfaceBounds.left);
    const float surfTop = static_cast<float>(in.surfaceBounds.top);
    const float invSurfW = 1.0f / static_cast<float>(surfW);
    const float invSurfH = 1.0f / static_cast<float>(surfH);

    // Only what has gone into the icon is cut away (ComputeGenieRows' clip), never the picture at rest: cut
    // at the icon's line from the start, a maximized window went down with its bottom strip already gone
    // and came up without it, the strip showing only as the window itself did, a moment after the rest.
    const float clipLine = s.clip;
    const size_t stride = static_cast<size_t>(cols) + 1;
    vertices.reserve((static_cast<size_t>(rows) + 1) * stride);
    for (int r = 0; r <= rows; ++r) {
        const float v = s.v[static_cast<size_t>(r)];
        const float a = s.a[static_cast<size_t>(r)];
        const float lo = s.lo[static_cast<size_t>(r)];
        const float hi = s.hi[static_cast<size_t>(r)];
        const float clipSignedPx = clipLine - a;
        for (int c = 0; c <= cols; ++c) {
            const float w = static_cast<float>(c) / static_cast<float>(cols);
            const float b = GenieLerp(lo, hi, w);
            const float sx = s.vertical ? b : s.sign * a;
            const float sy = s.vertical ? s.sign * a : b;
            const float edgeU = s.vertical ? w : (s.sign > 0.0f ? v : 1.0f - v);
            const float edgeV = s.vertical ? (s.sign > 0.0f ? v : 1.0f - v) : w;
            GenieVertex vtx;
            vtx.x = 2.0f * (sx - surfLeft) * invSurfW - 1.0f;
            vtx.y = 1.0f - 2.0f * (sy - surfTop) * invSurfH;
            vtx.u = GenieLerp(uMin, uMax, edgeU);
            vtx.v = GenieLerp(vMin, vMax, edgeV);
            vtx.edgeU = edgeU;
            vtx.edgeV = edgeV;
            vtx.clipSignedPx = clipSignedPx;
            vertices.push_back(vtx);
        }
    }
    return true;
}

inline GenieMeshOutput BuildGenieMesh(const GenieMeshInput& in)
{
    GenieMeshOutput out;
    if (!FillGenieVertices(in, out.vertices)) {
        out.degenerate = true;
        return out;
    }
    const float t = std::clamp(in.t, 0.0f, 1.0f);
    const int cols = std::clamp(in.cols, 1, 128);
    const int rows = std::clamp(in.rows, 1, 256);
    out.opacity = 1.0f - GenieSmoothStep(0.86f, 1.0f, t);

    const size_t stride = static_cast<size_t>(cols) + 1;
    out.indices.reserve(static_cast<size_t>(rows) * static_cast<size_t>(cols) * 6);
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            const auto i00 = static_cast<uint16_t>(static_cast<size_t>(r) * stride + static_cast<size_t>(c));
            const auto i10 = static_cast<uint16_t>(i00 + 1);
            const auto i01 = static_cast<uint16_t>(i00 + stride);
            const auto i11 = static_cast<uint16_t>(i01 + 1);
            out.indices.push_back(i00);
            out.indices.push_back(i10);
            out.indices.push_back(i11);
            out.indices.push_back(i00);
            out.indices.push_back(i11);
            out.indices.push_back(i01);
        }
    }
    return out;
}

// The part of an icon's bitmap that shows (alpha at least `minAlpha`, premultiplied BGRA, top-down), as
// fractions of its width and height. A window pours into what the eye takes for its icon, not into the
// transparent margin many icons have round them, so each flight fits its own icon. The whole bitmap when
// nothing in it shows.
struct GenieIconBox {
    float left = 0.0f, top = 0.0f, right = 1.0f, bottom = 1.0f;
    bool operator==(const GenieIconBox&) const = default;
};

inline GenieIconBox GenieOpaqueBox(const uint8_t* bgra, int width, int height, uint8_t minAlpha = 48)
{
    if (!bgra || width <= 0 || height <= 0)
        return {};
    int x0 = width, y0 = height, x1 = -1, y1 = -1;
    for (int y = 0; y < height; ++y) {
        const uint8_t* row = bgra + static_cast<size_t>(y) * static_cast<size_t>(width) * 4;
        for (int x = 0; x < width; ++x)
            if (row[static_cast<size_t>(x) * 4 + 3] >= minAlpha) {
                x0 = std::min(x0, x);
                x1 = std::max(x1, x);
                y0 = std::min(y0, y);
                y1 = std::max(y1, y);
            }
    }
    if (x1 < x0 || y1 < y0)
        return {};
    const float w = static_cast<float>(width), h = static_cast<float>(height);
    return {static_cast<float>(x0) / w, static_cast<float>(y0) / h, static_cast<float>(x1 + 1) / w, static_cast<float>(y1 + 1) / h};
}

// `box` (GenieOpaqueBox) of an icon drawn at left..right x top..bottom, screen px, to the nearest px.
inline RECT GenieIconBoxRect(float left, float top, float right, float bottom, const GenieIconBox& box)
{
    const float w = right - left, h = bottom - top;
    RECT r{static_cast<LONG>(std::lround(left + box.left * w)), static_cast<LONG>(std::lround(top + box.top * h)),
           static_cast<LONG>(std::lround(left + box.right * w)), static_cast<LONG>(std::lround(top + box.bottom * h))};
    r.right = std::max(r.right, r.left + 1);
    r.bottom = std::max(r.bottom, r.top + 1);
    return r;
}

inline RECT ComputeTightFlightBounds(std::span<const RECT> rects, const RECT& clampBounds, int padPx = 8)
{
    if (rects.empty() || clampBounds.right <= clampBounds.left || clampBounds.bottom <= clampBounds.top)
        return {};
    bool hasAny = false;
    int64_t left = 0;
    int64_t top = 0;
    int64_t right = 0;
    int64_t bottom = 0;
    for (const RECT& r : rects) {
        if (r.right < r.left || r.bottom < r.top || (r.right == r.left && r.bottom == r.top))
            continue;
        if (!hasAny) {
            left = r.left;
            top = r.top;
            right = r.right;
            bottom = r.bottom;
            hasAny = true;
        } else {
            left = std::min<int64_t>(left, r.left);
            top = std::min<int64_t>(top, r.top);
            right = std::max<int64_t>(right, r.right);
            bottom = std::max<int64_t>(bottom, r.bottom);
        }
    }
    if (!hasAny)
        return {};
    const int64_t pad = std::max(0, padPx);
    left = std::max<int64_t>(left - pad, clampBounds.left);
    top = std::max<int64_t>(top - pad, clampBounds.top);
    right = std::min<int64_t>(right + pad, clampBounds.right);
    bottom = std::min<int64_t>(bottom + pad, clampBounds.bottom);
    if (left >= right || top >= bottom)
        return {};
    return RECT{static_cast<LONG>(left), static_cast<LONG>(top), static_cast<LONG>(right), static_cast<LONG>(bottom)};
}

enum class GenieFlightPhase { CoverWait, Flying, PouringOut, RestoreHolding, Dissolving, Completed };

struct GenieFlightConfig {
    double flightMs = kGenieFlightMs;
    double coverTimeoutMs = kGenieCoverTimeoutMs;
    double downTimeoutMs = kGenieDownTimeoutMs;
    double restoreSettleMs = kGenieRestoreSettleMs;
    double restoreMaxHoldMs = kGenieRestoreMaxHoldMs;
    double dissolveMs = kGenieDissolveMs;
};

struct GenieFlightFrame {
    uint64_t id = 0;
    HWND window = nullptr;
    GenieFlightPhase phase = GenieFlightPhase::Completed;
    bool isRestore = false;
    float meshT = 0.0f;
    float opacity = 0.0f;
    bool restoreObserved = false;
    double restoreObservedAtMs = 0.0;
};

class GenieFlightStateMachine {
public:
    explicit GenieFlightStateMachine(GenieFlightConfig config = {}) : config_(config) {}

    void SetConfig(GenieFlightConfig config) { config_ = config; }
    const GenieFlightConfig& Config() const { return config_; }

    // waitForCover: `onMinimize` runs once the picture covers the window (NotifyCoverPresented), or after
    // `coverTimeoutMs` (below 0: the config's). awaitDown (with it): the picture stays over the window,
    // unbent, until the window has gone (NotifyWindowDown): an app takes a moment to minimize, and the
    // window showed behind the picture bending away.
    uint64_t BeginMinimize(HWND window, double nowMs, std::function<void()> onMinimize, bool waitForCover = true, bool awaitDown = false,
                           double coverTimeoutMs = -1.0)
    {
        FlightEntry e;
        e.id = ++nextId_;
        e.window = window;
        e.isRestore = false;
        e.awaitDown = awaitDown && waitForCover;
        e.coverTimeoutMs = coverTimeoutMs >= 0.0 ? coverTimeoutMs : config_.coverTimeoutMs;
        e.flightMs = std::max(1.0, config_.flightMs);
        e.dissolveMs = std::max(1.0, config_.dissolveMs);
        e.minimizeCb = std::move(onMinimize);
        if (waitForCover && e.minimizeCb) {
            e.phase = GenieFlightPhase::CoverWait;
            e.coverStartMs = nowMs;
            e.meshT = 0.0f;
            e.opacity = 1.0f;
        } else {
            e.phase = GenieFlightPhase::Flying;
            e.flightStartMs = nowMs;
            e.meshT = 0.0f;
            e.opacity = 1.0f;
            if (e.minimizeCb)
                std::exchange(e.minimizeCb, nullptr)();
        }
        entries_.push_back(std::move(e));
        return entries_.back().id;
    }

    // A restore asked for a window with a flight of its own under way starts none of its own (#300): one
    // already pouring out carries on (its callback brings the window up), a minimize still flying turns
    // back from where it is, the window coming up as it lands. TurnsBack tells whether a call would.
    bool TurnsBack(HWND window) const
    {
        return std::ranges::any_of(entries_, [&](const FlightEntry& e) { return e.window == window && !e.isRestore && e.phase == GenieFlightPhase::Flying; });
    }

    uint64_t BeginRestore(HWND window, double nowMs, std::function<void()> onRestore)
    {
        for (FlightEntry& e : entries_) {
            if (e.window != window)
                continue;
            if (e.isRestore && e.phase == GenieFlightPhase::PouringOut)
                return e.id;
            if (!e.isRestore && e.phase == GenieFlightPhase::Flying) {
                e.isRestore = true;
                e.phase = GenieFlightPhase::PouringOut;
                e.flightStartMs = nowMs - double(1.0f - e.meshT) * std::max(1.0, e.flightMs);
                e.restoreCb = std::move(onRestore);
                return e.id;
            }
        }
        FlightEntry e;
        e.id = ++nextId_;
        e.window = window;
        e.isRestore = true;
        e.flightMs = std::max(1.0, config_.flightMs);
        e.dissolveMs = std::max(1.0, config_.dissolveMs);
        e.phase = GenieFlightPhase::PouringOut;
        e.flightStartMs = nowMs;
        e.meshT = 1.0f;
        e.opacity = 0.0f;
        e.restoreCb = std::move(onRestore);
        entries_.push_back(std::move(e));
        return entries_.back().id;
    }

    // A flight whose window stayed up (its minimize did not come): gone at the next tick, as it is.
    void Cancel(uint64_t id)
    {
        for (FlightEntry& e : entries_)
            if (e.id == id) {
                e.phase = GenieFlightPhase::Completed;
                e.minimizeCb = nullptr;
                e.restoreCb = nullptr;
            }
    }

    void NotifyCoverPresented(uint64_t id, double nowMs)
    {
        for (FlightEntry& e : entries_)
            if (e.id == id && e.phase == GenieFlightPhase::CoverWait) {
                e.coverPresented = true;
                e.coverPresentedAtMs = nowMs;
            }
    }

    // The window a covered minimize waits for has gone down (or is gone): its flight starts.
    void NotifyWindowDown(HWND window, double nowMs)
    {
        for (FlightEntry& e : entries_)
            if (e.window == window && !e.isRestore && e.phase == GenieFlightPhase::CoverWait && e.awaitDown && !e.down) {
                e.down = true;
                e.downAtMs = nowMs;
            }
    }

    void NotifyAllCoversPresented(double nowMs)
    {
        for (FlightEntry& e : entries_)
            if (e.phase == GenieFlightPhase::CoverWait) {
                e.coverPresented = true;
                e.coverPresentedAtMs = nowMs;
            }
    }

    void NotifyRestoreContentObserved(uint64_t id, double nowMs)
    {
        for (FlightEntry& e : entries_)
            if (e.id == id && e.phase == GenieFlightPhase::RestoreHolding && !e.restoreObserved) {
                e.restoreObserved = true;
                e.restoreObservedAtMs = nowMs;
            }
    }

    void NotifyRestoreContentObservedForWindow(HWND window, double nowMs)
    {
        for (FlightEntry& e : entries_)
            if (e.window == window && e.phase == GenieFlightPhase::RestoreHolding && !e.restoreObserved) {
                e.restoreObserved = true;
                e.restoreObservedAtMs = nowMs;
            }
    }

    // `window` was told to come up at `nowMs` (its restore step ran, which can wait on a busy app): its
    // picture's hold is counted from then, not from when it poured out.
    void RestoreAsked(HWND window, double nowMs)
    {
        for (FlightEntry& e : entries_)
            if (e.window == window && e.phase == GenieFlightPhase::RestoreHolding)
                e.restoreHoldStartMs = std::max(e.restoreHoldStartMs, nowMs);
    }

    std::vector<std::function<void()>> Tick(double nowMs)
    {
        std::vector<std::function<void()>> due;
        for (FlightEntry& e : entries_)
            AdvanceFlightEntry(e, nowMs, due);
        std::erase_if(entries_, [](const FlightEntry& e) { return e.phase == GenieFlightPhase::Completed; });
        return due;
    }

    template<class IsValidFn> std::vector<std::function<void()>> CancelOnDeviceLost(IsValidFn&& isValid)
    {
        return DrainInternal(std::forward<IsValidFn>(isValid));
    }

    std::vector<std::function<void()>> CancelOnDeviceLost()
    {
        return DrainInternal([](HWND) { return true; });
    }

    template<class IsValidFn> std::vector<std::function<void()>> DrainOnShutdown(IsValidFn&& isValid)
    {
        return DrainInternal(std::forward<IsValidFn>(isValid));
    }

    std::vector<GenieFlightFrame> ActiveFrames() const
    {
        std::vector<GenieFlightFrame> frames;
        frames.reserve(entries_.size());
        for (const FlightEntry& e : entries_) {
            frames.push_back(GenieFlightFrame{
                .id = e.id,
                .window = e.window,
                .phase = e.phase,
                .isRestore = e.isRestore,
                .meshT = e.meshT,
                .opacity = e.opacity,
                .restoreObserved = e.restoreObserved,
                .restoreObservedAtMs = e.restoreObservedAtMs,
            });
        }
        return frames;
    }

    bool Empty() const { return entries_.empty(); }
    size_t Count() const { return entries_.size(); }
    double FlightStartMs(uint64_t id) const
    {
        for (const FlightEntry& e : entries_)
            if (e.id == id)
                return e.flightStartMs;
        return 0.0;
    }

private:
    struct FlightEntry {
        uint64_t id = 0;
        HWND window = nullptr;
        GenieFlightPhase phase = GenieFlightPhase::Completed;
        bool isRestore = false;
        double coverStartMs = 0.0;
        double coverTimeoutMs = kGenieCoverTimeoutMs;
        bool coverPresented = false;
        double coverPresentedAtMs = 0.0;
        bool awaitDown = false; // the flight waits under the cover for the window to go down
        bool released = false;  // the cover is up (or timed out): onMinimize has run
        double releasedAtMs = 0.0;
        bool down = false;
        double downAtMs = 0.0;
        double flightStartMs = 0.0;
        double restoreHoldStartMs = 0.0;
        bool restoreObserved = false;
        double restoreObservedAtMs = 0.0;
        double dissolveStartMs = 0.0;
        double flightMs = kGenieFlightMs;
        double dissolveMs = kGenieDissolveMs;
        float meshT = 0.0f;
        float opacity = 0.0f;
        std::function<void()> minimizeCb;
        std::function<void()> restoreCb;
    };

    void AdvanceMinimizeEntry(FlightEntry& e, double nowMs, std::vector<std::function<void()>>& due) const
    {
        const double coverTimeoutMs = std::max(0.0, e.coverTimeoutMs);
        const double downTimeoutMs = std::max(0.0, config_.downTimeoutMs);
        if (e.phase == GenieFlightPhase::CoverWait) {
            if (!e.released) {
                if (!e.coverPresented && (nowMs - e.coverStartMs) < coverTimeoutMs) {
                    e.meshT = 0.0f;
                    e.opacity = 1.0f;
                    return;
                }
                e.released = true;
                e.releasedAtMs = e.coverPresented ? e.coverPresentedAtMs : (e.coverStartMs + coverTimeoutMs);
                if (e.minimizeCb)
                    due.push_back(std::exchange(e.minimizeCb, nullptr));
            }
            if (e.awaitDown && !e.down && (nowMs - e.releasedAtMs) < downTimeoutMs) {
                e.meshT = 0.0f;
                e.opacity = 1.0f;
                return;
            }
            e.flightStartMs = !e.awaitDown ? e.releasedAtMs : e.down ? std::max(e.downAtMs, e.releasedAtMs) : (e.releasedAtMs + downTimeoutMs);
            e.phase = GenieFlightPhase::Flying;
        }
        if (e.phase == GenieFlightPhase::Flying) {
            const double flightMs = std::max(1.0, e.flightMs);
            const double elapsed = std::max(0.0, nowMs - e.flightStartMs);
            const float t = static_cast<float>(std::clamp(elapsed / flightMs, 0.0, 1.0));
            e.meshT = t;
            e.opacity = 1.0f - GenieSmoothStep(0.86f, 1.0f, t);
            if (elapsed >= flightMs)
                e.phase = GenieFlightPhase::Completed;
        }
    }

    void AdvanceRestoreEntry(FlightEntry& e, double nowMs, std::vector<std::function<void()>>& due) const
    {
        const double flightMs = std::max(1.0, e.flightMs);
        if (e.phase == GenieFlightPhase::PouringOut) {
            const double elapsed = std::max(0.0, nowMs - e.flightStartMs);
            const float t = 1.0f - static_cast<float>(std::clamp(elapsed / flightMs, 0.0, 1.0));
            e.meshT = t;
            e.opacity = 1.0f - GenieSmoothStep(0.86f, 1.0f, t);
            if (elapsed < flightMs)
                return;
            e.phase = GenieFlightPhase::RestoreHolding;
            e.restoreHoldStartMs = e.flightStartMs + flightMs;
            if (e.restoreCb)
                due.push_back(std::exchange(e.restoreCb, nullptr));
        }
        if (e.phase == GenieFlightPhase::RestoreHolding) {
            const double maxHoldEnd = e.restoreHoldStartMs + std::max(0.0, config_.restoreMaxHoldMs);
            const double settledAt =
                e.restoreObserved ? std::max(e.restoreHoldStartMs, e.restoreObservedAtMs + std::max(0.0, config_.restoreSettleMs)) : maxHoldEnd;
            e.meshT = 0.0f;
            e.opacity = 1.0f;
            const double dissolveAt = std::min(settledAt, maxHoldEnd);
            if (nowMs < dissolveAt)
                return;
            // From now, not from when it was due: a tick that came late (the UI thread waiting on the app it
            // restored) still dissolves the picture in full, never drops it at once.
            e.dissolveStartMs = std::max(dissolveAt, nowMs);
            e.phase = GenieFlightPhase::Dissolving;
        }
        if (e.phase == GenieFlightPhase::Dissolving) {
            const double dissolveMs = std::max(1.0, e.dissolveMs);
            const double elapsed = std::max(0.0, nowMs - e.dissolveStartMs);
            e.meshT = 0.0f;
            e.opacity = 1.0f - GenieSmoothStep(0.0f, static_cast<float>(dissolveMs), static_cast<float>(elapsed));
            if (elapsed >= dissolveMs)
                e.phase = GenieFlightPhase::Completed;
        }
    }

    void AdvanceFlightEntry(FlightEntry& e, double nowMs, std::vector<std::function<void()>>& due) const
    {
        if (e.isRestore)
            AdvanceRestoreEntry(e, nowMs, due);
        else
            AdvanceMinimizeEntry(e, nowMs, due);
    }

    template<class IsValidFn> std::vector<std::function<void()>> DrainInternal(IsValidFn&& isValid)
    {
        std::vector<std::function<void()>> pending;
        for (FlightEntry& e : entries_) {
            const bool valid = e.window && isValid(e.window);
            if (std::function<void()> minCb = std::exchange(e.minimizeCb, nullptr); minCb && valid)
                pending.push_back(std::move(minCb));
            if (std::function<void()> resCb = std::exchange(e.restoreCb, nullptr); resCb && valid)
                pending.push_back(std::move(resCb));
        }
        entries_.clear();
        return pending;
    }

    GenieFlightConfig config_;
    std::vector<FlightEntry> entries_;
    uint64_t nextId_ = 0;
};

} // namespace wuyou
