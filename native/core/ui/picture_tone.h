// A window that grows shows what it will show there only once its app has drawn it. Until then the new part of it is plain,
// in the colour most of the window has: its background, as an app shows it where there is nothing yet. (The px along its
// edge drawn out, as before, were stripes across it; its picture blurred there, a ghost of what stands elsewhere.)
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace wuyou {

// bgra: `stride` bytes a row, opaque. Blue, green, red.
inline std::array<uint8_t, 3> ToneOf(const uint8_t* bgra, int width, int height, size_t stride)
{
    if (!bgra || width <= 0 || height <= 0)
        return {32, 32, 32};
    struct Kind {
        uint32_t count = 0;
        std::array<uint32_t, 3> sum{};
    };
    std::vector<Kind> kinds(16 * 16 * 16);
    const int step = std::max(1, std::min(width, height) / 160);
    for (int y = 0; y < height; y += step)
        for (int x = 0; x < width; x += step) {
            const uint8_t* p = bgra + size_t(y) * stride + size_t(x) * 4;
            Kind& k = kinds[size_t(p[0] >> 4) << 8 | size_t(p[1] >> 4) << 4 | size_t(p[2] >> 4)];
            ++k.count;
            for (size_t c = 0; c < 3; ++c)
                k.sum[c] += p[c];
        }
    const Kind& most = *std::ranges::max_element(kinds, {}, &Kind::count);
    return {uint8_t(most.sum[0] / most.count), uint8_t(most.sum[1] / most.count), uint8_t(most.sum[2] / most.count)};
}

} // namespace wuyou
