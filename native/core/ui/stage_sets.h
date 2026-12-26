// Work&Flow's sets of windows (System Settings > Desktop & Dock > Show windows from an application,
// on macOS): All at Once, a card is the set the user made, whatever its apps, and an app's windows may
// wait on several cards; One at a Time, the stage shows one window of each app and its other windows wait
// on the app's card. Keys are StageManager::WindowKey(app, window): the app's key, '|', the window.
#pragma once

#include <windows.h>

#include <algorithm>
#include <cstdint>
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

// Windows going to the strip that were not together on the stage: a card for each app, its windows in
// the order given (the most recent first), the cards in the order of their apps' first windows.
inline std::vector<StageKeys> StageCardsByApp(const StageKeys& keys)
{
    std::vector<StageKeys> cards;
    for (const std::wstring& k : keys) {
        if (k.empty())
            continue;
        const std::wstring app = StageAppOf(k);
        auto card = std::ranges::find_if(cards, [&](const StageKeys& c) { return StageAppOf(c.front()) == app; });
        if (card == cards.end())
            cards.push_back(StageKeys{k});
        else if (std::ranges::find(*card, k) == card->end())
            card->push_back(k);
    }
    return cards;
}

// An app waits on one card: cards (the most recent first) that share an app become one, where the most
// recent of them was, its windows first.
inline void StageJoinSameApps(std::vector<StageKeys>& cards)
{
    for (size_t i = 0; i < cards.size(); ++i) {
        for (size_t j = i + 1; j < cards.size();) {
            const bool shared = std::ranges::any_of(cards[j], [&](const std::wstring& k) { return StageHasApp(cards[i], StageAppOf(k)); });
            if (!shared) {
                ++j;
                continue;
            }
            for (std::wstring& k : cards[j])
                if (std::ranges::find(cards[i], k) == cards[i].end())
                    cards[i].push_back(std::move(k));
            cards.erase(cards.begin() + std::ptrdiff_t(j));
            j = i + 1; // apps joined it: the cards after it are looked at again
        }
    }
    std::erase_if(cards, [](const StageKeys& c) { return c.empty(); });
}

// One at a Time: of a card's windows (the most recent first), the one each app brings to the stage. Its
// most recent; or, with a window of it on the stage already, the one that has waited longest, so that
// picking its card again and again goes round all its windows.
inline StageKeys StageOnePerApp(const StageKeys& newestFirst, const StageKeys& stage)
{
    StageKeys out;
    for (const std::wstring& k : newestFirst) {
        const std::wstring app = StageAppOf(k);
        if (StageHasApp(out, app))
            continue;
        if (!StageHasApp(stage, app)) {
            out.push_back(k);
            continue;
        }
        auto oldest = std::ranges::find_if(newestFirst | std::views::reverse, [&](const std::wstring& x) { return StageAppOf(x) == app; });
        out.push_back(*oldest);
    }
    return out;
}

// One at a Time: `key` takes the place on the stage of its app's window(s) there (they go back to the
// app's card); the stage's other apps stay.
inline StageKeys StageInPlaceOf(const StageKeys& stage, const std::wstring& key)
{
    const std::wstring app = StageAppOf(key);
    StageKeys out;
    for (const std::wstring& k : stage)
        if (StageAppOf(k) != app)
            out.push_back(k);
    out.push_back(key);
    return out;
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
