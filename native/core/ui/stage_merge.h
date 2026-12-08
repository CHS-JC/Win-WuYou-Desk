// Stage Manager's strip geometry, hit-testing, and group merge rules.
#pragma once

#include "stage_excluded.h"

#include <windows.h>
#include <d2d1.h>

#include <algorithm>
#include <ranges>
#include <span>
#include <string>
#include <vector>

namespace atrium {

constexpr float kStageEdge = 22, kStageBoxW = 172, kStageBoxH = 112, kStageSlotGap = 36, kStageStripW = kStageEdge + kStageBoxW + 44;

inline D2D1_RECT_F StageBoxRect(float stripWidth, float y, bool onRight)
{
    const float x = onRight ? stripWidth - kStageEdge - kStageBoxW : kStageEdge;
    return D2D1::RectF(x, y, x + kStageBoxW, y + kStageBoxH);
}

// Which card in the strip is under (x, y) in strip content DIP; -1 when outside every card.
inline int StageEntryAt(std::span<const D2D1_RECT_F> boxes, float x, float y)
{
    for (size_t i = 0; i < boxes.size(); ++i) {
        const D2D1_RECT_F& r = boxes[i];
        if (x >= r.left - 14 && x < r.right + 10 && y >= r.top - 10 && y < r.bottom + 24)
            return int(i);
    }
    return -1;
}

// Always shown, the strip stays out: a window over its place moves beside it (narrower if it must).
inline bool StageBesideRect(RECT& frame, const RECT& zone, const RECT& wa, bool onRight)
{
    if (frame.bottom <= zone.top || frame.top >= zone.bottom)
        return false;
    if (onRight) {
        if (frame.right <= zone.left)
            return false;
        OffsetRect(&frame, zone.left - frame.right, 0);
        frame.left = std::max(frame.left, wa.left);
    } else {
        if (frame.left >= zone.right)
            return false;
        OffsetRect(&frame, zone.right - frame.left, 0);
        frame.right = std::min(frame.right, wa.right);
    }
    return true;
}

// Merges `windowKey` into the strip group matching `target`: `windowKey` leaves its prior group
// (which disappears if left empty), any remaining active group moves to the front of `recent`, and
// the merged target group becomes `stage`. Excluded windows never merge.
inline bool StageMergeGroups(std::vector<std::wstring>& stage, std::vector<std::vector<std::wstring>>& recent, const std::vector<std::wstring>& excluded,
                             const std::wstring& windowKey, const std::vector<std::wstring>& target)
{
    if (windowKey.empty() || target.empty() || StageAppExcluded(excluded, windowKey))
        return false;
    auto has = [](const std::vector<std::wstring>& set, const std::wstring& key) { return std::ranges::find(set, key) != set.end(); };
    auto hit = std::ranges::find_if(recent, [&](const auto& set) { return std::ranges::any_of(set, [&](const std::wstring& k) { return has(target, k); }); });
    if (hit == recent.end())
        return false;
    std::vector<std::wstring> merged = *hit;
    std::erase(merged, windowKey);
    if (merged.empty())
        return false;
    merged.push_back(windowKey);
    std::erase(stage, windowKey);
    for (auto& set : recent)
        std::erase_if(set, [&](const std::wstring& k) { return k == windowKey || has(merged, k); });
    if (!stage.empty())
        recent.insert(recent.begin(), std::move(stage));
    std::erase_if(recent, [](const auto& set) { return set.empty(); });
    stage = std::move(merged);
    return true;
}

// The combinations (windows that are on the screen together) in their order, like desktops: the waiting
// ones in `recent`, the one on the stage between them at `slot` (empty: the desktop). `next` takes the
// stage: the waiting combination holding its windows keeps its place in the order and is on the stage now
// (any of its windows not in `next` wait right after it); `left` (the stage's windows, put away) waits as
// one card where the stage was. Windows in no waiting combination (a window on its own) go right after
// the stage's place, or right before it (`before`). Returns the stage's new place.
inline size_t StageSwapCombination(std::vector<std::vector<std::wstring>>& recent, std::vector<std::wstring>& stage, size_t slot,
                                   const std::vector<std::wstring>& next, const std::vector<std::wstring>& left, bool before = false)
{
    using Set = std::vector<std::wstring>;
    auto has = [](const Set& set, const std::wstring& key) { return std::ranges::find(set, key) != set.end(); };
    slot = std::min(slot, recent.size());
    std::vector<Set> full = recent; // the order with the stage's place in it, `left` there
    Set leftSet;
    for (const std::wstring& k : left)
        if (!k.empty() && !has(leftSet, k) && !has(next, k))
            leftSet.push_back(k);
    full.insert(full.begin() + ptrdiff_t(slot), leftSet);
    size_t target = full.size();
    for (size_t i = 0; i < full.size() && target == full.size(); ++i)
        if (i != slot && std::ranges::any_of(full[i], [&](const std::wstring& k) { return has(next, k); }))
            target = i;
    if (target == full.size()) {
        target = before ? slot : slot + 1;
        full.insert(full.begin() + ptrdiff_t(target), Set{});
        if (before)
            ++slot;
    }
    for (size_t i = 0; i < full.size(); ++i) {
        std::erase_if(full[i], [&](const std::wstring& k) { return has(next, k); });
        if (i != slot)
            std::erase_if(full[i], [&](const std::wstring& k) { return has(leftSet, k); });
    }
    Set nextStage;
    for (const std::wstring& k : next)
        if (!k.empty() && !has(nextStage, k))
            nextStage.push_back(k);
    std::vector<Set> out;
    size_t newSlot = 0;
    for (size_t i = 0; i < full.size(); ++i) {
        if (i == target)
            newSlot = out.size(); // what of the combination stays waiting follows it
        if (!full[i].empty())
            out.push_back(std::move(full[i]));
    }
    recent = std::move(out);
    stage = std::move(nextStage);
    return newSlot;
}

// Drops the waiting combinations left empty; returns where the stage's place is now.
inline size_t StageDropEmpty(std::vector<std::vector<std::wstring>>& recent, size_t slot)
{
    slot = std::min(slot, recent.size());
    size_t before = 0;
    for (size_t i = 0; i < slot; ++i)
        before += recent[i].empty() ? 0 : 1;
    std::erase_if(recent, [](const std::vector<std::wstring>& set) { return set.empty(); });
    return before;
}

// The waiting combination next to the stage at `slot` in the order: `dir` < 0 the one before it, else the
// one after it, skipping those `shows` says are not to be seen (on another virtual desktop); -1: none.
template<class Shows> int StageNeighbour(const std::vector<std::vector<std::wstring>>& recent, size_t slot, int dir, Shows&& shows)
{
    slot = std::min(slot, recent.size());
    if (dir < 0) {
        for (size_t i = slot; i-- > 0;)
            if (shows(recent[i]))
                return int(i);
        return -1;
    }
    for (size_t i = slot; i < recent.size(); ++i)
        if (shows(recent[i]))
            return int(i);
    return -1;
}

} // namespace atrium
