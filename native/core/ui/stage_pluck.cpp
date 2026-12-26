// One window taken out of a card in the strip by its icon: it comes out under the pointer and is carried as a whole card
// is (stage_manager.cpp, CarryInput). Let go over another card it joins that set, over the stage the windows there; off the
// cards on the strip it gets a card of its own, and over its own card it goes back.
#include "ui/stage_manager.h"

#include "log.h"

#include <algorithm>
#include <cmath>

namespace wuyou {

namespace {

constexpr float kIconReach = 20; // DIP from an icon's middle: on it

} // namespace

// An icon for each window: three windows of a set, three icons, though two are of one app. One at a time, where an app's
// windows always wait together, an icon for each app.
std::vector<StageManager::Set> StageManager::IconSets(const Entry& e) const
{
    std::vector<Set> sets;
    if (oneAtATime_) {
        for (const std::wstring& key : e.keys) {
            const auto set = std::ranges::find_if(sets, [&](const Set& s) { return AppKeyOf(s.front()) == AppKeyOf(key); });
            if (set != sets.end())
                set->push_back(key);
            else if (sets.size() < kStack)
                sets.push_back(Set{key});
        }
        return sets;
    }
    for (HWND h : e.windows)
        if (const auto parked = parked_.find(h); parked != parked_.end())
            sets.push_back(Set{parked->second.key});
    return sets;
}

// More than one window to go to, wherever they are: on the stage, in the strip, docked.
bool StageManager::SeveralWindows(const std::wstring& app) const
{
    size_t windows = 0;
    for (const TaskItem& t : items_)
        if (AppKeyOf(t.key) == app)
            windows += size_t(std::ranges::count_if(t.windows, [](HWND h) { return IsWindowVisible(h) && !Transient(h); }));
    return windows > 1;
}

StageManager::Set StageManager::IconAt(POINT pt) const
{
    const float s = surface_.Scale(), x = float(pt.x) / s, y = float(pt.y) / s;
    Set at;
    float nearest = kIconReach;
    for (const Entry& e : entries_)
        for (const auto& [set, spot] : e.spots)
            if (const float d = std::hypot(x - spot.x, y - spot.y); d < nearest)
                nearest = d, at = set;
    return at;
}

void StageManager::HoverIcon(POINT pt)
{
    Set at = shown_ && !carrying_ ? IconAt(pt) : Set{};
    if (at == iconHot_)
        return;
    iconHot_ = std::move(at);
    surface_.Invalidate();
}

std::vector<HWND> StageManager::Pluck()
{
    std::vector<HWND> windows;
    std::vector<std::pair<uint64_t, HWND>> mine;
    for (const auto& [h, p] : parked_)
        if (HasKey(iconPressed_, p.key))
            mine.emplace_back(p.seq, h);
    std::ranges::sort(mine, std::greater<>{});
    for (const auto& [seq, h] : mine)
        if (windows.size() < kStack)
            windows.push_back(h);
    if (windows.empty())
        return carryWindows_;
    // Held by the first of them that is seen on the card: the pointer keeps its place on it.
    if (const auto on = std::ranges::find(carryWindows_, windows.front()); on != carryWindows_.end())
        carryDepth_ = float(on - carryWindows_.begin());
    carryKeys_ = iconPressed_;
    return windows;
}

// Its icon stays at the pointer, so that it is seen what is held; over the stage the window itself says that.
void StageManager::PaintPlucked(Canvas& c)
{
    const float shown = 1 - CarryLift();
    if (carryKeys_.empty() || carryKeys_ == carryFrom_ || shown < 0.01f)
        return;
    const std::wstring app = AppKeyOf(carryKeys_.front());
    const int px = IconPx(c.scale);
    const IconImage icon = tasks_.Icon(app, px);
    if (icon.Empty())
        return;
    const MONITORINFO mi = MonitorInfo();
    const float x = float(carryAt_.x - mi.rcMonitor.left) / c.scale, y = float(carryAt_.y - mi.rcMonitor.top) / c.scale, half = kIcon * 0.57f;
    c.AppIcon(L"plucked|" + app + L"|" + std::to_wstring(px), icon, D2D1::RectF(x - half, y - half, x + half, y + half), shown);
}

void StageManager::DropPlucked(const Set& keys, int onto, bool alone)
{
    const Set into = onto >= 0 && size_t(onto) < entries_.size() ? entries_[size_t(onto)].keys : Set{};
    if ((into.empty() && !alone) || !StageMoveKeys(recent_, keys, into))
        return;
    Log(L"stage: %s taken out of its set %s", keys.front().c_str(), into.empty() ? L"onto a card of its own" : L"into another");
    if (!into.empty()) // on top there: a card shows only its first windows
        for (auto& [h, p] : parked_)
            if (HasKey(keys, p.key))
                p.seq = ++seq_;
    NotifyStateChanged();
    Rebuild();
}

} // namespace wuyou
