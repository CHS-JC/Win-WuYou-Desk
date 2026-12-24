// Whether a window's picture has nothing in it below its title bar: an app built on Chromium can come back from being
// minimized as its bare background, its caption buttons still there (ui/stage_glide.h, Nudge).
#pragma once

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

} // namespace wuyou
