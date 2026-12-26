// One window taken out of a card in the strip, by its icon or out of its app's windows spread beside it (ui/stage_fan.h): it
// comes out under the pointer and is carried as a whole card is (stage_manager.cpp, CarryInput). Let go over another card it
// joins that set, over the stage the windows there; off the cards on the strip it leaves its set, and over its own card it
// goes back.
#include "ui/stage_manager.h"

#include "log.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <tuple>

namespace wuyou {

namespace {

constexpr float kIconReach = 20; // DIP from an icon's middle: on it

} // namespace

// An icon for each app: what it stands for is the app's front window on the card.
std::vector<StageManager::Set> StageManager::IconSets(const Entry& e) const
{
    std::vector<Set> sets;
    for (HWND h : e.windows) {
        const auto parked = Carried(h) ? parked_.end() : parked_.find(h);
        if (parked == parked_.end())
            continue;
        const std::wstring app = AppKeyOf(parked->second.key);
        if (std::ranges::none_of(sets, [&](const Set& set) { return AppKeyOf(set.front()) == app; }))
            sets.push_back(Set{parked->second.key});
    }
    return sets;
}

StageManager::Set StageManager::LeadSet(const Entry& e) const
{
    if (e.keys.empty())
        return e.keys;
    Set lead = SetOf(e.keys.front());
    return lead.size() == e.keys.size() ? e.keys : lead;
}

HWND StageManager::WindowOfKey(const std::wstring& key) const
{
    const auto p = std::ranges::find_if(parked_, [&](const auto& kv) { return kv.second.key == key; });
    return p != parked_.end() ? p->first : nullptr;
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

std::vector<std::pair<HWND, std::wstring>> StageManager::FanWindows(const Set& icon) const
{
    std::vector<std::pair<HWND, std::wstring>> windows;
    if (icon.empty())
        return windows;
    // The card's first, the most recent before the others; then those waiting elsewhere, on the stage, on another screen.
    const auto entry = std::ranges::find_if(entries_, [&](const Entry& e) { return HasKey(e.keys, icon.front()); });
    const std::wstring app = AppKeyOf(icon.front());
    std::vector<std::tuple<bool, uint64_t, HWND, std::wstring>> waiting;
    for (const auto& [h, p] : parked_)
        if (AppKeyOf(p.key) == app && IsWindow(h))
            waiting.emplace_back(entry != entries_.end() && HasKey(entry->keys, p.key), p.seq, h, p.key);
    std::ranges::sort(waiting, std::greater<>{});
    for (auto& [here, seq, h, key] : waiting)
        windows.emplace_back(h, std::move(key));
    for (const TaskItem& t : items_)
        if (AppKeyOf(t.key) == app)
            for (HWND h : t.windows)
                if (!parked_.contains(h) && IsWindowVisible(h) && !Transient(h))
                    windows.emplace_back(h, t.key);
    return windows;
}

bool StageManager::OpenFan(const Set& icon, POINT pt)
{
    const auto windows = FanWindows(icon);
    if (windows.size() < 2)
        return false;
    const int px = IconPx(surface_.Scale());
    std::vector<StageFan::Item> items;
    for (const auto& [h, key] : windows) {
        StageFan::Item item;
        item.window = h;
        wchar_t title[256] = {}; // never GetWindowText: it waits for the window's thread, which may be hung
        item.title.assign(title, size_t(std::max(InternalGetWindowText(h, title, int(std::size(title))), 0)));
        item.picture = PictureOf(h, key, item.key);
        const std::wstring app = AppKeyOf(key);
        item.icon = tasks_.Icon(app, px);
        item.iconKey = L"stage|" + app + L"|" + std::to_wstring(px);
        items.push_back(std::move(item));
    }
    RECT area = WorkArea();
    const RECT band = Band();
    if (onRight_)
        area.right = std::max(area.left + 1, std::min(area.right, band.left));
    else
        area.left = std::min(area.right - 1, std::max(area.left, band.right));
    Log(L"stage: %zu windows spread beside %s", items.size(), icon.front().c_str());
    fanIcon_ = icon;
    fan_.Open(std::move(items), surface_.ContentToScreen(pt), area, onRight_);
    return true;
}

// Its picture sets off from where it was chosen, the rest of its set out of the card.
void StageManager::PickFromFan(HWND window, const RECT& picture, bool add)
{
    const BusyScope busy;
    const auto parked = parked_.find(window);
    if (parked == parked_.end()) { // on the stage, docked, on another screen
        TaskModel::ActivateWindow(window);
        return;
    }
    const Set keys = SetOf(parked->second.key);
    Log(L"stage: %s picked of the windows spread%s", parked->second.key.c_str(), add ? L" (added)" : L"");
    const std::unordered_map<HWND, Pose> from{{window, PlacePose(picture)}};
    Pick(keys, add, window, &from);
    if (POINT screen{}; GetCursorPos(&screen))
        SpendStagePeek(peek_, screen);
    SyncWatchTimer(GetTickCount64());
}

bool StageManager::CarryFromFan(HWND window, const RECT& picture)
{
    const BusyScope busy;
    const auto parked = parked_.find(window);
    if (!Active() || carrying_ || dragWindow_ || parked == parked_.end())
        return false; // on the stage already, or on another screen: it is there to be clicked
    std::wstring picked;
    const auto p = PictureOf(window, parked->second.key, picked);
    if (!p || !p->ok || p->width <= 0 || p->height <= 0)
        return false;
    carrying_ = true;
    buttonAt_ = GetTickCount64();
    carryKeys_ = Set{parked->second.key};
    const auto entry = std::ranges::find_if(entries_, [&](const Entry& e) { return HasKey(e.keys, carryKeys_.front()); });
    carryFrom_ = entry != entries_.end() ? entry->keys : Set{};
    carryWindows_ = {window};
    carryDepth_ = 0;
    plucked_ = {};
    iconHot_.clear();
    GetCursorPos(&carryAt_);
    // The pointer keeps its place on the picture, there, on the card and on the stage.
    const float s = PopupScale(MonitorInfo().rcWork), k = std::min(kBoxW / float(p->width), kBoxH / float(p->height));
    carrySeen_ = D2D1::RectF(float(picture.left - carryAt_.x) / s, float(picture.top - carryAt_.y) / s, float(picture.right - carryAt_.x) / s,
                             float(picture.bottom - carryAt_.y) / s);
    const float w = std::max(1.f, carrySeen_->right - carrySeen_->left), h = std::max(1.f, carrySeen_->bottom - carrySeen_->top);
    carryGrabFrac_ = D2D1::Point2F(std::clamp(-(carrySeen_->left + carrySeen_->right) / 2 / w, -0.5f, 0.5f),
                                   std::clamp(-(carrySeen_->top + carrySeen_->bottom) / 2 / h, -0.5f, 0.5f));
    carryGrab_ = D2D1::Point2F(carryGrabFrac_.x * float(p->width) * k, carryGrabFrac_.y * float(p->height) * k);
    HoldCarry();
    PlanCarry();
    SyncWatchTimer(GetTickCount64());
    return true;
}

bool StageManager::CarryByFan(UINT m, WPARAM w)
{
    const BusyScope busy;
    if (m == WM_MOUSEMOVE || m == WM_LBUTTONUP) {
        CarryInput(m, w, POINT{});
    } else { // the mouse taken away, another window in front, Esc: back into the strip
        POINT screen{};
        GetCursorPos(&screen);
        DropCarry(screen, true);
    }
    SyncWatchTimer(GetTickCount64());
    return carrying_;
}

std::vector<HWND> StageManager::Pluck(const Set& keys)
{
    std::vector<HWND> windows;
    std::vector<std::pair<uint64_t, HWND>> mine;
    for (const auto& [h, p] : parked_)
        if (HasKey(keys, p.key))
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
    carryKeys_ = keys;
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
    const Set into = onto >= 0 && size_t(onto) < entries_.size() ? LeadSet(entries_[size_t(onto)]) : Set{};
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
