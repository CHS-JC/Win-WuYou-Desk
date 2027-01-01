// Where a window's picture can be drawn out, or in, and nobody sees it: rows all alike, columns all alike. Between what it
// shows at the top and what at the bottom there is nearly always such a place, blank or between two lines of text, and what
// crosses it, a border, a side bar, a scroll bar, goes on through it. An app needs a moment to lay itself out for another
// size, and its window does not wait for that (ui/stage_slide.cpp): until then its picture gives way there, so that what
// stands at its bottom, or at its right, stays at the edge that moves, as the app itself will have it.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace wuyou {

struct StageRun {
    int at = 0, length = 0; // px; 0: none
    explicit operator bool() const { return length > 0; }
};
// Learnt from how the window looked in another height (ui/stage_learn.h): side by side, each with its own place where what is
// above stays and what is below goes with the edge.
struct StageBands {
    static constexpr size_t kMost = 4;
    struct Band {
        int left = 0, right = 0, at = 0; // px of the picture
    };
    std::array<Band, kMost> all{};
    size_t count = 0;
    int by = 0;          // the other height less this one
    bool smooth = false; // nobody sees it drawn out there
};
struct StageCalm {
    StageRun rows, columns;
    StageBands bands; // where known, instead of `rows`

    bool Gives() const { return rows || bands.count > 0; } // from top to bottom
};

namespace detail {

// `lines` lines of `each` samples, one line after the other: the longest run of them alike, not before `first`.
inline StageRun LongestCalm(const uint32_t* samples, int lines, int each, int first, int last, int least)
{
    const auto unlike = [](uint32_t a, uint32_t b) {
        int by = 0;
        for (int shift = 0; shift < 24; shift += 8)
            by += std::abs(int(a >> shift & 255) - int(b >> shift & 255));
        return by > 24;
    };
    const auto longest = [&](int most) {
        StageRun best;
        for (int from = first; from < last;) {
            const uint32_t* one = samples + size_t(from) * size_t(each); // all are held against the first: a slope ends the run
            int to = from + 1;
            for (; to < last; ++to) {
                const uint32_t* other = samples + size_t(to) * size_t(each);
                int not_ = 0;
                for (int i = 0; i < each && not_ <= most; ++i)
                    not_ += unlike(one[i], other[i]);
                if (not_ > most)
                    break;
            }
            if (to - from >= std::max(least, best.length))
                best = {from, to - from};
            from = to;
        }
        return best;
    };
    if (last <= first || last > lines || each <= 0)
        return {};
    // Best where all is alike; else a little may not be, as the small letters of an overview at the side.
    const StageRun strict = longest(each / 250);
    return strict ? strict : longest(each * 3 / 100);
}

} // namespace detail

// bgra: `stride` bytes a row, the window from its first px on. In its lower part, and its right part: what is at the top, and
// at the left, stays there.
inline StageCalm StageCalmOf(const uint8_t* bgra, int width, int height, size_t stride)
{
    constexpr int kStep = 8, kLeast = 6, kEdge = 10;
    StageCalm calm;
    if (!bgra || width < 200 || height < 160)
        return calm;
    const auto px = [&](int x, int y) {
        const uint8_t* p = bgra + size_t(y) * stride + size_t(x) * 4;
        return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16;
    };
    const auto of = [&](int lines, int across, bool rows) {
        const int each = across / kStep, first = lines / 3, last = lines - kEdge;
        std::vector<uint32_t> samples(size_t(lines) * size_t(each));
        if (rows) {
            for (int y = first; y < last; ++y)
                for (int i = 0; i < each; ++i)
                    samples[size_t(y) * size_t(each) + size_t(i)] = px(i * kStep + kStep / 2, y);
        } else {
            for (int i = 0; i < each; ++i)
                for (int x = first; x < last; ++x)
                    samples[size_t(x) * size_t(each) + size_t(i)] = px(x, i * kStep + kStep / 2);
        }
        return detail::LongestCalm(samples.data(), lines, each, first, last, kLeast);
    };
    calm.rows = of(height, width, true);
    calm.columns = of(width, height, false);
    return calm;
}

// One direction of a picture `size` px long, drawn `want` px long: which part of it goes where. A part that is drawn out is
// one line of the run, over and over.
struct StageParts {
    struct Part {
        float from = 0, to = 0; // of the picture
        float at = 0, end = 0;  // where, from the near edge on
    };
    std::array<Part, StageBands::kMost> parts{}; // three, or a band each
    size_t count = 0;

    void Add(float from, float to, float at, float end)
    {
        if (end > at && to > from)
            parts[count++] = {from, to, at, end};
    }
};
inline StageParts StagePartsOf(const StageRun& run, float size, float want)
{
    StageParts p;
    const float more = want - size, mid = float(run.at + run.length / 2);
    if (!run || (more > -0.5f && more < 0.5f)) {
        p.Add(0, size, 0, std::min(size, want));
    } else if (more > 0) {
        p.Add(0, mid, 0, mid);
        p.Add(mid, mid + 1, mid, mid + more);
        p.Add(mid, size, mid + more, want);
    } else {
        const float less = std::min(-more, float(run.length - 1)), at = float(run.at); // what the run does not have is cut off at the end
        p.Add(0, at, 0, std::min(at, want));
        p.Add(at + less, size, at, std::min(want, size - less));
    }
    return p;
}

// What was learnt is of two heights, one width: for any other the rows that are all alike are what there is.
inline StageCalm StageCalmFor(StageCalm calm, int width, int height, int toWidth, int toHeight)
{
    if (std::abs(toWidth - width) > 2 || std::abs(toHeight - height - calm.bands.by) > 2 || calm.bands.by == 0)
        calm.bands = {};
    return calm;
}

// One band of a picture `size` px tall, as a run: the one line that is drawn out, or what may be left out.
inline StageRun StageBandRun(const StageBands& bands, size_t i, int size)
{
    const int at = std::clamp(bands.all[i].at, 0, size - 1);
    return StageRun{at, bands.by > 0 ? 1 : size - at};
}

// Is a picture that gives way as good as what its app will show in the other size? A little larger or smaller, only that place
// changes; a window as wide again is laid out anew, and what is in it stands elsewhere.
inline bool StageBends(const StageRun& run, int size, int want)
{
    const int by = want - size;
    return std::abs(by) <= 2 || (std::abs(by) * 7 <= size && (by > 0 ? run.length > 0 : run.length > -by));
}

// The look a window has in the size it grows to, seen while there is not room for all of it yet: what is new in it comes out
// just where the old picture is drawn out. So nothing jumps as the one takes the other's place, and no blank is seen meanwhile.
inline StageRun StageOpensAt(const StageRun& run, int size, int want)
{
    const int by = want - size;
    return run && by > 2 ? StageRun{run.at + run.length / 2, by + 2} : StageRun{};
}

// ... for a whole picture that only gets taller.
inline StageCalm StageOpensUp(const StageCalm& calm, int size, int want)
{
    StageCalm open;
    if (!calm.bands.count) {
        open.rows = StageBends(calm.rows, size, want) ? StageOpensAt(calm.rows, size, want) : StageRun{};
    } else if (want - size > 2) {
        open.bands = calm.bands;
        open.bands.by = size - want;
    }
    return open;
}

} // namespace wuyou
