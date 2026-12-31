// Whether a window's picture has nothing in it below its title bar: an app built on Chromium can come back from being
// minimized as its bare background, its caption buttons still there (ui/stage_glide.h, Nudge).
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>

namespace wuyou {

inline constexpr int kStageEmptyTop = 9; // the title bar and what an app draws beside it: at most one part in so many

// bgra: `stride` bytes a row. One plain colour but for a stray pixel here and there (a rounded corner, a border).
inline bool StageEmptyPicture(const uint8_t* bgra, int width, int height, size_t stride)
{
    if (!bgra || width < 64 || height < 64)
        return false;
    constexpr int kStep = 8, kEdge = 8;
    const uint8_t* mid = bgra + size_t(height / 2) * stride + size_t(width / 2) * 4;
    int seen = 0, other = 0;
    for (int y = height / kStageEmptyTop; y < height - kEdge; y += kStep)
        for (int x = kEdge; x < width - kEdge; x += kStep) {
            const uint8_t* p = bgra + size_t(y) * stride + size_t(x) * 4;
            ++seen;
            other += std::abs(p[0] - mid[0]) > 6 || std::abs(p[1] - mid[1]) > 6 || std::abs(p[2] - mid[2]) > 6;
        }
    return seen > 0 && other * 2000 < seen;
}

// The same asked of what a window shows on its way to another size, every other frame: a few lines across it say enough, and
// that little can be read back from the graphics card. An app does not always draw where no screen shows it, and one that did
// a moment ago may have nothing there after the next size.
struct StageLines {
    // Evenly down it, and closer and closer together at the bottom: what an app has not drawn yet as it became a little taller
    // is a strip there, no higher than the taskbar.
    static constexpr int kEven = 24, kFoot = 5, kLines = kEven - 1 + kFoot;
    int seen = 0;   // px looked at
    int clear = 0;  // with nothing there
    int black = 0;  // black, or nothing there
    int white = 0;
    int loose = 0;  // with a colour, but not opaque enough for it: drawn without opacity, as GDI does; solid on the screen
    int body = 0;   // below the title bar
    int edges = 0;  // of those, unlike the one before: letters, pictures, lines
    int lines = 0;  // looked at
    int tail = 0;   // black px at their right ends, of all but
    int foot = 0;   // the last ones, that are black from end to end

    static int At(int line, int height)
    {
        if (line < kEven - 1)
            return int(int64_t(height) * (2 * line + 1) / (2 * kEven));
        constexpr float kUp[kFoot] = {0.6f, 0.36f, 0.2f, 0.1f, 0.03f}; // of what is left below those
        return std::max(0, height - 1 - std::max(2, int(float(height) / 16 * kUp[line - (kEven - 1)])));
    }

    void Add(const uint8_t* bgra, int width, bool below)
    {
        constexpr int kEdge = 8;
        int last = kEdge; // after the last one that is not black
        for (int x = kEdge; x < width - kEdge; ++x) {
            const uint8_t* p = bgra + size_t(x) * 4;
            const int most = std::max({p[0], p[1], p[2]}), least = std::min({p[0], p[1], p[2]});
            if (most >= 4)
                last = x + 1;
            ++seen;
            clear += p[3] < 8;
            black += most < 4;
            white += least > 250;
            loose += most > p[3] + 6;
            if (!below)
                continue;
            ++body;
            const uint8_t* q = p - 4;
            edges += std::abs(p[0] - q[0]) + std::abs(p[1] - q[1]) + std::abs(p[2] - q[2]) > 24;
        }
        ++lines;
        if (last == kEdge) {
            ++foot;
        } else {
            foot = 0;
            tail += std::max(0, width - kEdge - last);
        }
    }
    // bgra: `stride` bytes a row, the window from its first px on.
    static StageLines Of(const uint8_t* bgra, int width, int height, size_t stride)
    {
        StageLines l;
        if (bgra && width > 32 && height > kLines)
            for (int i = 0; i < kLines; ++i)
                l.Add(bgra + size_t(At(i, height)) * stride, width, At(i, height) >= height / kStageEmptyTop);
        return l;
    }
    bool Loose() const { return loose * 200 > seen; }
};

// Nothing in it, going by what the window looked like before. dark: its background is nearly black.
inline bool StageBlank(const StageLines& now, const StageLines& before, bool dark)
{
    if (now.seen == 0)
        return false; // not known
    if (now.black == now.seen && !dark)
        return true;
    if (dark && now.white * 20LL > now.seen * 19LL && before.white * 2 < before.seen)
        return true; // white all over: the page of a dark app before it has anything in it
    if (now.clear * 2 > now.seen && now.loose * 4 < now.clear)
        return true;
    // Laid out for another size, a window has more in it, or less, but never next to nothing.
    constexpr int kLeast = 60, kPart = 10;
    return before.edges >= kLeast && int64_t(now.edges) * before.body * kPart < int64_t(before.edges) * now.body;
}

// A part of it not drawn yet: parts of an app that draw themselves (a page in it) come later than the rest of it to its new
// size, and until then the right of it, or the bottom, is black. before: what it looked like; that may have been so as well.
inline bool StageGap(const StageLines& now, const StageLines& before, int width)
{
    if (now.lines == 0 || before.lines == 0)
        return false;
    constexpr int kLeastPx = 12, kPart = 100, kLeastLines = 2;
    return now.tail / now.lines > before.tail / before.lines + std::max(kLeastPx, width / kPart) || now.foot >= before.foot + kLeastLines;
}

} // namespace wuyou
