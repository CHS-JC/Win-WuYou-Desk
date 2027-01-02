// What of a window stays at its top and what goes with its bottom edge as it gets taller or less tall: seen by holding two
// pictures of it against each other, as it looked in the one height and in the other. An app decides that for each of its
// columns: a list at the side stays, the line to write in below the messages goes along. The taskbar goes and comes again and
// again, and a window has the same two heights each time; so its pictures give way (ui/stage_calm.h) where its app does.
#pragma once

#include "ui/stage_calm.h"

#include <windows.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <map>
#include <optional>
#include <vector>

namespace wuyou {

// A window as grey dots, every row of it and a column every kStep px: enough to tell what moved.
struct StageLook {
    static constexpr int kStep = 16, kUnlike = 10;
    int width = 0, height = 0, across = 0;
    std::vector<uint8_t> px;

    uint8_t At(int column, int row) const { return px[size_t(row) * size_t(across) + size_t(column)]; }
};

// bgra: `stride` bytes a row, the window from its first px on.
inline StageLook StageLookOf(const uint8_t* bgra, int width, int height, size_t stride)
{
    StageLook look;
    if (!bgra || width < 200 || height < 160)
        return look;
    look.width = width, look.height = height, look.across = width / StageLook::kStep;
    look.px.resize(size_t(look.across) * size_t(height));
    size_t at = 0;
    for (int y = 0; y < height; ++y)
        for (int i = 0; i < look.across; ++i) {
            const uint8_t* p = bgra + size_t(y) * stride + size_t(i * StageLook::kStep + StageLook::kStep / 2) * 4;
            look.px[at++] = uint8_t((p[0] + 2 * p[1] + p[2]) / 4);
        }
    return look;
}

// Where `low` opens up to look as `tall` does, the same window with another height. Nothing: they do not show the same.
inline std::optional<StageBands> StageLearn(const StageLook& low, const StageLook& tall)
{
    constexpr int kMost = 80, kOne = 24, kOff = 8; // columns to choose from; what one band more has to be worth; px off the next line
    const int by = tall.height - low.height, rows = low.height;
    if (by < 4 || by * 7 > rows || low.across != tall.across || std::abs(low.width - tall.width) > 2 || low.across <= 0)
        return std::nullopt;
    const int each = (low.across + kMost - 1) / kMost, n = (low.across + each - 1) / each;
    const size_t wide = size_t(rows) + 1;
    const auto unlike = [&](int c, int a, int b) { return std::abs(int(low.At(c, a)) - int(tall.At(c, b))) > StageLook::kUnlike; };
    // [column][row]: the dots that do not fit if all above the row stays and the rest goes along.
    std::vector<int> cost(size_t(n) * wide, 0);
    int shown = 0; // dots that something is to be seen at
    for (int c = 0; c < low.across; ++c) {
        int* of = &cost[size_t(c / each) * wide];
        int wrong = 0;
        for (int y = 0; y < rows; ++y)
            wrong += unlike(c, y, y + by), shown += y > 0 && std::abs(int(low.At(c, y)) - int(low.At(c, y - 1))) > StageLook::kUnlike;
        of[0] += wrong;
        for (int y = 0; y < rows; ++y) {
            wrong += int(unlike(c, y, y)) - int(unlike(c, y, y + by));
            of[y + 1] += wrong;
        }
    }
    // The fewest bands that fit: best[k][to], the columns before `to` in k + 1 bands, the last from `from` on.
    struct Step {
        int cost = std::numeric_limits<int>::max() / 2, from = 0;
    };
    std::vector<int> single(size_t(n) * size_t(n + 1), 0), sum(wide);
    for (int a = 0; a < n; ++a) {
        std::ranges::fill(sum, 0);
        for (int b = a; b < n; ++b) {
            const int* of = &cost[size_t(b) * wide];
            int least = std::numeric_limits<int>::max();
            for (size_t y = 0; y < wide; ++y)
                least = std::min(least, sum[y] += of[y]);
            single[size_t(a) * size_t(n + 1) + size_t(b + 1)] = least;
        }
    }
    std::array<std::vector<Step>, StageBands::kMost> best;
    for (size_t k = 0; k < best.size(); ++k) {
        best[k].resize(size_t(n) + 1);
        for (int to = 1; to <= n; ++to)
            for (int from = k ? 1 : 0; from < (k ? to : 1); ++from) {
                const int all = (k ? best[k - 1][size_t(from)].cost : 0) + single[size_t(from) * size_t(n + 1) + size_t(to)];
                if (all < best[k][size_t(to)].cost)
                    best[k][size_t(to)] = {all, from};
            }
    }
    size_t k = 0;
    for (size_t i = 1; i < best.size(); ++i)
        if (best[i][size_t(n)].cost + kOne * int(i - k) < best[k][size_t(n)].cost)
            k = i;
    if (best[k][size_t(n)].cost > kOne + shown / 3)
        return std::nullopt; // it was scrolled, or is laid out in another way
    StageBands out;
    out.by = by;
    out.count = k + 1;
    for (int to = n; out.count > 0; --k) {
        const int from = best[k][size_t(to)].from;
        std::ranges::fill(sum, 0);
        for (int c = from; c < to; ++c)
            for (size_t y = 0; y < wide; ++y)
                sum[y] += cost[size_t(c) * wide + y];
        // As far down as it can be: what comes into the blank above it later stays most often.
        const int least = *std::ranges::min_element(sum);
        int last = rows;
        while (sum[size_t(last)] != least)
            --last;
        int first = last;
        while (first > 0 && last - first < kOff && sum[size_t(first - 1)] == least)
            --first;
        out.all[k] = {from * each * StageLook::kStep, to == n ? low.width : to * each * StageLook::kStep, first};
        to = from;
        if (k == 0)
            break;
    }
    return out;
}

// ... as `look` has it, `by` px taller or less tall: with what it looks like where it is drawn out.
inline StageBands StageBandsIn(StageBands bands, const StageLook& look, bool grows)
{
    bands.by = grows ? bands.by : -bands.by;
    bands.smooth = true;
    for (size_t i = 0; i < bands.count; ++i) {
        StageBands::Band& b = bands.all[i];
        if (i + 1 == bands.count)
            b.right = look.width;
        const int row = std::min(b.at, look.height - 1);
        for (int c = b.left / StageLook::kStep; c < std::min(look.across, b.right / StageLook::kStep); ++c)
            for (int y = std::max(0, row - 2); y <= std::min(look.height - 1, row + 2); ++y)
                bands.smooth &= std::abs(int(look.At(c, y)) - int(look.At(c, row))) <= StageLook::kUnlike;
    }
    return bands;
}

// The last looks of some windows, and what was learnt of them. One thread's.
class StageLearner {
public:
    // A picture of it as it is now: where it gives way for the other height it had.
    StageBands Seen(HWND window, StageLook look)
    {
        if (look.px.empty())
            return {};
        One& w = windows_[window];
        w.used = ++used_;
        if (windows_.size() > kWindows)
            windows_.erase(std::ranges::min_element(windows_, {}, [](const auto& kv) { return kv.second.used; }));
        if (w.a.width != look.width) // another place: what was learnt there says nothing here
            w = {.used = used_};
        if (w.a.height != look.height)
            std::swap(w.a, w.b);
        w.a = std::move(look);
        if (w.b.height > 0 && w.b.width == w.a.width) {
            const bool grows = w.b.height > w.a.height;
            const int by = std::abs(w.b.height - w.a.height);
            if (const auto learnt = grows ? StageLearn(w.a, w.b) : StageLearn(w.b, w.a))
                w.known = *learnt, w.low = std::min(w.a.height, w.b.height);
            if (w.known.count && w.known.by == by && w.low == std::min(w.a.height, w.b.height))
                return StageBandsIn(w.known, w.a, grows);
        }
        return {};
    }

private:
    static constexpr size_t kWindows = 6;
    struct One {
        StageLook a, b; // as it is, and as it was in another height
        StageBands known;
        int low = 0; // the height that is of
        uint64_t used = 0;
    };
    std::map<HWND, One> windows_;
    uint64_t used_ = 0;
};

} // namespace wuyou
