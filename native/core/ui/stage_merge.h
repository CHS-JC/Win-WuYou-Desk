// Work&Flow's strip geometry, hit-testing, and group merge rules.
#pragma once

#include "stage_excluded.h"
#include "stage_sets.h"

#include <windows.h>
#include <d2d1.h>

#include <algorithm>
#include <ranges>
#include <span>
#include <string>
#include <vector>

namespace wuyou {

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

// A window let go on the stage beside the windows there (as macOS has it): where it is let go, centered on
// `center`, at its own size, within `area` (the stage beside the strip), px. A maximized one comes back as an
// ordinary window, so the others stay in view: at the size it comes back to, kept under about two thirds of
// the stage (64% x 74% when it has none smaller than the stage), and of its picture's shape (`aspect`, w / h;
// 0: none) so its picture lands on it unstretched.
inline RECT StageDropRect(SIZE size, bool maximized, float aspect, POINT center, const RECT& area)
{
    const LONG aw = std::max<LONG>(1, area.right - area.left), ah = std::max<LONG>(1, area.bottom - area.top);
    LONG w = size.cx, h = size.cy;
    if (maximized) {
        if (w <= 0 || h <= 0 || w * 10 >= aw * 9 || h * 10 >= ah * 9)
            w = aw * 64 / 100, h = ah * 74 / 100;
        w = std::min(w, aw * 72 / 100), h = std::min(h, ah * 82 / 100);
        if (aspect > 0.1f) {
            if (float(w) / float(h) > aspect)
                w = std::max<LONG>(1, LONG(float(h) * aspect + 0.5f));
            else
                h = std::max<LONG>(1, LONG(float(w) / aspect + 0.5f));
        }
    }
    w = std::clamp<LONG>(w, 1, aw), h = std::clamp<LONG>(h, 1, ah);
    const LONG left = std::clamp<LONG>(center.x - w / 2, area.left, area.right - w), top = std::clamp<LONG>(center.y - h / 2, area.top, area.bottom - h);
    return RECT{left, top, left + w, top + h};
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

// The work area `work` with the place the strip keeps of it (`kept`, an app bar at that edge) given back to it.
// Before Windows has made the work area smaller, or after another bar moved it, it is at least what is kept.
inline RECT StageAreaWithStrip(RECT work, const RECT& kept, bool onRight)
{
    if (kept.right <= kept.left)
        return work;
    if (onRight)
        work.right = std::max(work.right, kept.right);
    else
        work.left = std::min(work.left, kept.left);
    return work;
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

// Replaces `stage` with `nextStage` after `parkedLeft` (parked keys that belonged to `stage`,
// ordered frontmost-first) and `parkedOthers` (parked keys from outside `stage`, ordered
// frontmost-first) have been parked. All keys in `parkedLeft` stay together in a single strip
// group at the front of `recent`, followed by a card for each window of `parkedOthers`: two windows of
// one app are two things to go to, and only the user puts them together. With `joinApps` (One at a
// Time) an app has one card (StageCardsByApp, StageJoinSameApps): windows going to the strip join it.
inline std::vector<std::vector<std::wstring>> StageApplyReplacedGroups(std::vector<std::vector<std::wstring>>& recent, std::vector<std::wstring>& stage,
                                                                       const std::vector<std::wstring>& nextStage, const std::vector<std::wstring>& parkedLeft,
                                                                       const std::vector<std::wstring>& parkedOthers, bool joinApps = true)
{
    auto has = [](const std::vector<std::wstring>& set, const std::wstring& key) { return std::ranges::find(set, key) != set.end(); };
    auto appendUnique = [&](std::vector<std::wstring>& dst, const std::wstring& key) {
        if (!key.empty() && !has(dst, key))
            dst.push_back(key);
    };

    std::vector<std::vector<std::wstring>> added;
    std::vector<std::wstring> leftGroup;
    for (const std::wstring& k : parkedLeft)
        appendUnique(leftGroup, k);
    if (!leftGroup.empty())
        added.push_back(std::move(leftGroup));

    std::vector<std::wstring> others;
    for (const std::wstring& k : parkedOthers)
        if (!k.empty() && std::ranges::none_of(added, [&](const auto& group) { return has(group, k); }))
            others.push_back(k);
    if (joinApps) {
        for (std::vector<std::wstring>& card : StageCardsByApp(others))
            added.push_back(std::move(card));
    } else {
        for (const std::wstring& k : others)
            if (std::ranges::none_of(added, [&](const auto& group) { return has(group, k); }))
                added.push_back({k});
    }

    std::vector<std::wstring> next;
    for (const std::wstring& k : nextStage)
        appendUnique(next, k);

    auto placed = [&](const std::wstring& k) { return has(next, k) || std::ranges::any_of(added, [&](const auto& group) { return has(group, k); }); };
    for (auto& set : recent)
        std::erase_if(set, placed);
    std::erase_if(recent, [](const auto& set) { return set.empty(); });
    recent.insert(recent.begin(), added.begin(), added.end());
    if (joinApps)
        StageJoinSameApps(recent);
    stage = std::move(next);
    return added;
}

} // namespace wuyou
