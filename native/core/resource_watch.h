// WuYou looks at itself: what it takes of the PC goes to the log every ten minutes, and something that only ever grows is
// named there. A program that is always on must not lose a handle or a picture here and there: after a week it shows.
#pragma once

#include <windows.h>

#include <array>
#include <cstddef>
#include <optional>

namespace wuyou {

// One count, looked at every so often. Growing: more each time, kLooks times in a row, and by more than `most` in all.
struct GrowthWatch {
    static constexpr int kLooks = 6;
    size_t most = 0;
    size_t from = 0, last = 0;
    int rises = 0;

    std::optional<size_t> Look(size_t now) // by how much it has grown, once for each such stretch
    {
        if (last && now > last) {
            if (!rises++)
                from = last;
        } else
            rises = 0;
        last = now;
        if (rises < kLooks || now - from <= most)
            return std::nullopt;
        const size_t grown = now - from;
        rises = 0;
        return grown;
    }
};

class ResourceWatch {
public:
    void Look(ULONGLONG now, size_t cardMb); // from the host's status timer; looks for itself only every kEveryMs
    bool Due(ULONGLONG now) const { return !lookedAt_ || now - lookedAt_ >= kEveryMs; }

private:
    static constexpr ULONGLONG kEveryMs = 600'000;
    ULONGLONG lookedAt_ = 0;
    double cpuMs_ = 0;
    // Megabytes, handles, GDI and USER objects, threads.
    std::array<GrowthWatch, 5> grows_{GrowthWatch{60}, GrowthWatch{300}, GrowthWatch{150}, GrowthWatch{150}, GrowthWatch{12}};
};

} // namespace wuyou
