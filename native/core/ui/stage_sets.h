// Work&Flow's sets of windows: each window by itself, or the set the user made of several, whatever their apps. The strip
// shows each app once: its windows that are in no set with another app's share a card (StageFoldApps). Keys are StageManager::WindowKey(app, window): the app's
// key, '|', the window.
#pragma once

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <ranges>
#include <string>
#include <utility>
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

// What the strip shows of the sets (`cards`, the most recent first): those of one app's windows alone are one card, where the
// most recent of them is; a set of several apps is a card of its own.
inline std::vector<StageKeys> StageFoldApps(const std::vector<StageKeys>& cards)
{
    std::vector<StageKeys> out;
    std::vector<std::pair<std::wstring, size_t>> apps; // and the card of each
    for (const StageKeys& card : cards) {
        if (card.empty())
            continue;
        const std::wstring app = StageAppOf(card.front());
        if (std::ranges::any_of(card, [&](const std::wstring& k) { return StageAppOf(k) != app; })) {
            out.push_back(card);
            continue;
        }
        const auto there = std::ranges::find_if(apps, [&](const auto& a) { return a.first == app; });
        if (there == apps.end()) {
            apps.emplace_back(app, out.size());
            out.push_back(card);
        } else {
            StageKeys& onto = out[there->second];
            onto.insert(onto.end(), card.begin(), card.end());
        }
    }
    return out;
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
    // Those there are, each once: one that was closed meanwhile does not come back, one on yet another card leaves that.
    StageKeys goes;
    for (const std::wstring& k : keys)
        if (std::ranges::find(goes, k) == goes.end() && std::ranges::any_of(cards, [&](const StageKeys& c) { return holds(c, {k}); }))
            goes.push_back(k);
    for (StageKeys& card : cards)
        std::erase_if(card, [&](const std::wstring& k) { return std::ranges::find(goes, k) != goes.end(); });
    if (to != cards.end())
        to->insert(to->end(), goes.begin(), goes.end());
    else
        cards.insert(from + 1, goes);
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
