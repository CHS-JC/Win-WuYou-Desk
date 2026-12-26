// Work&Flow's sets of windows: a card is a window, or the set the user made of several, whatever their apps. An app's
// windows wait on cards of their own. Keys are StageManager::WindowKey(app, window): the app's key, '|', the window.
#pragma once

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <ranges>
#include <string>
#include <vector>

namespace wuyou {

using StageKeys = std::vector<std::wstring>;

inline std::wstring StageAppOf(const std::wstring& key)
{
    const size_t bar = key.rfind(L'|');
    return bar == std::wstring::npos ? key : key.substr(0, bar);
}

inline bool StageHasApp(const StageKeys& keys, const std::wstring& app)
{
    return std::ranges::any_of(keys, [&](const std::wstring& k) { return StageAppOf(k) == app; });
}

// Is a window that an app opens beside its first one as large as those people work in? A chat, a call, a sign-in are smaller.
inline bool StageOwnWindow(const RECT& frame, const RECT& work)
{
    const auto room = [](const RECT& r) { return int64_t(std::max<LONG>(0, r.right - r.left)) * int64_t(std::max<LONG>(0, r.bottom - r.top)); };
    return room(frame) * 10 >= room(work) * 3;
}

// Or nearly as large as the one it came beside (`first`): two small editors are two windows to go to, as two large ones.
inline bool StageLikeWindow(const RECT& frame, const RECT& first)
{
    const LONG w = first.right - first.left, h = first.bottom - first.top;
    return w > 0 && h > 0 && (frame.right - frame.left) * 10 >= w * 7 && (frame.bottom - frame.top) * 10 >= h * 7;
}

// Cards kept by a version that put an app's windows on one card: each window but the first of its app gets its own, right
// after the one it was on.
inline void StageSplitSameApps(std::vector<StageKeys>& cards)
{
    std::vector<StageKeys> out;
    for (StageKeys& card : cards) {
        StageKeys kept;
        std::vector<StageKeys> own;
        for (std::wstring& k : card) {
            if (StageHasApp(kept, StageAppOf(k)))
                own.push_back(StageKeys{std::move(k)});
            else
                kept.push_back(std::move(k));
        }
        if (!kept.empty())
            out.push_back(std::move(kept));
        std::ranges::move(own, std::back_inserter(out));
    }
    cards = std::move(out);
}

// Windows taken out of their card by their icons: into the card that holds one of `into`, or (none) onto a card of their
// own right after the one they were on. False: nothing changed.
inline bool StageMoveKeys(std::vector<StageKeys>& cards, const StageKeys& keys, const StageKeys& into)
{
    const auto holds = [](const StageKeys& card, const StageKeys& any) {
        return std::ranges::any_of(any, [&](const std::wstring& k) { return std::ranges::find(card, k) != card.end(); });
    };
    const auto from = std::ranges::find_if(cards, [&](const StageKeys& c) { return holds(c, keys); });
    if (keys.empty() || from == cards.end())
        return false;
    auto to = cards.end();
    if (!into.empty()) {
        to = std::ranges::find_if(cards, [&](const StageKeys& c) { return holds(c, into); });
        if (to == cards.end() || to == from)
            return false;
    } else if (std::ranges::all_of(*from, [&](const std::wstring& k) { return std::ranges::find(keys, k) != keys.end(); })) {
        return false; // it is a card of its own already
    }
    std::erase_if(*from, [&](const std::wstring& k) { return std::ranges::find(keys, k) != keys.end(); });
    if (to != cards.end())
        to->insert(to->end(), keys.begin(), keys.end());
    else
        cards.insert(from + 1, keys);
    std::erase_if(cards, [](const StageKeys& c) { return c.empty(); });
    return true;
}

// Which of the cards there were (`old`) is the one that holds `now` still, though a window has joined or left it: the one
// that shares the most with it and has the fewest others. -1: none.
inline int StageSameCard(const std::vector<StageKeys>& old, const StageKeys& now)
{
    int best = -1;
    ptrdiff_t most = 0;
    for (size_t i = 0; i < old.size(); ++i) {
        const ptrdiff_t shared = std::ranges::count_if(old[i], [&](const std::wstring& k) { return std::ranges::find(now, k) != now.end(); });
        const ptrdiff_t score = 4 * shared - (ptrdiff_t(old[i].size()) - shared);
        if (shared > 0 && (best < 0 || score > most))
            best = int(i), most = score;
    }
    return best;
}

} // namespace wuyou
