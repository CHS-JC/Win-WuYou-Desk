// Work&Flow turned off, and on again.
//
// Both begin with a clean screen (StageManager::SetEnabled). Turned on, every window waits on a card, and the first time it
// is fetched it flies out of that as at any other time. For this the pictures of the cards outlive the time it is off, and
// the genie's are taken for what was minimized meanwhile. A window of which there is none at all grows out of its card as a
// plain panel with its app's icon, and how it looks comes over that on the way (LookAhead).
//
// Windows that were together have neither the size nor the place of their set then: they come in the size they have of their
// own, in the middle.
#include "ui/stage_manager.h"

#include "log.h"
#include "shell/restores_as.h"
#include "ui/genie_windows.h"

#include <algorithm>
#include <cmath>

namespace wuyou {

namespace {

constexpr float kPanelPx = 720; // a stand's panel is made at most so large: one colour, its corners apart
constexpr LONG kSamePx = 8;

bool FillsAgain(HWND h)
{
    WINDOWPLACEMENT wp{sizeof(wp)};
    return IsZoomed(h) || !GetWindowPlacement(h, &wp) || restores::Maximized(h, wp);
}

} // namespace

RECT StageManager::InMiddle(HWND h, const RECT& own) const
{
    return StageMiddle(SIZE{own.right - own.left, own.bottom - own.top}, ArrangeArea(), LeastOf(h), glide_.Most(h), Sizable(h));
}

void StageManager::ToMiddle(std::unordered_map<HWND, Own>& homes)
{
    middle_.clear();
    std::vector<HWND> together;
    const auto add = [&](const Set& set) {
        const std::vector<HWND> all = WindowsOf(set);
        if (all.size() > 1)
            together.insert(together.end(), all.begin(), all.end());
    };
    add(stage_);
    for (const Set& set : recent_)
        add(set);
    for (HWND h : together) {
        const RECT was = PlaceOf(h);
        const auto home = homes.find(h);
        if (home == homes.end()) { // where the user has put it
            if (FillsAgain(h) || IsRectEmpty(&was))
                continue;
            const Own* known = OwnOf(h, was);
            homes[h] = known ? *known : Own{was, {}, OrdinaryBorderOf(h), false};
        }
        Own& own = homes[h];
        if (own.maximized)
            continue; // that is its size, and its place
        own.frame = InMiddle(h, own.frame);
        middle_[h] = Middle{own.frame, was};
    }
    for (const auto& [h, place] : home_) // dragged to the strip: where it was taken from
        if (const auto p = parked_.find(h); p != parked_.end() && !homes.contains(h) && IsWindow(h) && !IsRectEmpty(&place) && !FillsAgain(h))
            homes[h] = Own{place, {}, OrdinaryBorderOf(h), false};
    home_.clear();
}

// On again: those still as they were sent (by their size: with the strip gone or back, Windows counts their place from another
// corner). One the user has sized meanwhile stays where it is.
void StageManager::TendMiddle()
{
    std::erase_if(middle_, [&](const auto& kv) {
        const auto& [h, middle] = kv;
        const auto p = parked_.find(h);
        if (p == parked_.end() || !IsWindow(h))
            return true;
        const RECT place = p->second.frame;
        const auto off = [](LONG a, LONG b) { return std::abs(a) > std::abs(b) + kSamePx || std::abs(b) > std::abs(a) + kSamePx; };
        if (!off(place.right - place.left, middle.to.right - middle.to.left) && !off(place.bottom - place.top, middle.to.bottom - middle.to.top))
            return false;
        if (!StageNearRect(place, middle.was, kSamePx))
            return true;
        // On again before it had heard of it.
        if (IsIconic(h))
            PlaceParked(h, middle.to, nullptr);
        else
            p->second.frame = middle.to;
        return false;
    });
}

// The middle as it is now: the bars and the strip may leave another area than when it was turned off.
void StageManager::ComeToMiddle(HWND h)
{
    const auto middle = middle_.find(h);
    if (middle == middle_.end())
        return;
    middle_.erase(middle);
    const auto p = parked_.find(h);
    if (p == parked_.end())
        return;
    if (const RECT to = InMiddle(h, p->second.frame); !EqualRect(&to, &p->second.frame))
        PlaceParked(h, to, nullptr);
}

void StageManager::KeepPictures()
{
    for (auto& [h, p] : pictures_) {
        if (p.gen)
            ForgetImages(L"stage|w|" + std::to_wstring(reinterpret_cast<uintptr_t>(h)) + L"|" + std::to_wstring(p.gen), true);
        p.old = true;
    }
    std::erase_if(pictures_, [&](const auto& kv) { return !IsWindow(kv.first) || !HasPicture(kv.first); });
    for (const auto& [app, ph] : placeholders_)
        ForgetImages(L"stage|p|" + app, false);
    placeholders_.clear();
    kept_.clear();
    SetTimer(surface_.Hwnd(), kKeptTimer, kKeptMs, nullptr);
}

void StageManager::ThinPictures()
{
    KillTimer(surface_.Hwnd(), kKeptTimer);
    if (Active())
        return;
    std::erase_if(pictures_, [](const auto& kv) { return !IsWindow(kv.first); });
    for (auto& [h, p] : pictures_)
        p.large = nullptr;
}

void StageManager::AskKept(HWND h)
{
    if (!keptElsewhere)
        return;
    const auto p = pictures_.find(h);
    Kept k;
    k.large = keptElsewhere(h, HasPicture(h) ? p->second.seen : 0, k.full);
    if (!k.large || !k.large->ok || k.full.cx <= 0 || k.full.cy <= 0)
        return;
    k.gen = ++pictureGen_;
    const float s = PopupScale(WorkArea());
    SnapshotsOf(h).RequestCard(h, k.gen, k.large, int(kBoxW * kPictureScale * s), int(kBoxH * kPictureScale * s), kPictureRadius * kPictureScale * s);
    kept_[h] = std::move(k);
}

// The card's picture made of one of those. True: it was one.
bool StageManager::TakeKept(WindowSnapshots::Result& r)
{
    const auto k = kept_.find(r.window);
    if (k == kept_.end() || k->second.gen != r.shrinkGen)
        return false;
    const Kept from = std::move(k->second);
    kept_.erase(k);
    // Not under a picture on its way, nor in place of a newer one.
    const auto had = pictures_.find(r.window);
    if (!r.picture.ok || !Active() || !IsWindow(r.window) || Flying(r.window) || (had != pictures_.end() && had->second.gen > from.gen))
        return true;
    Picture& p = pictures_[r.window];
    if (p.gen)
        ForgetImages(L"stage|w|" + std::to_wstring(reinterpret_cast<uintptr_t>(r.window)) + L"|" + std::to_wstring(p.gen), true);
    p = Picture{};
    p.picture = std::make_shared<const WindowPicture>(std::move(r.picture));
    p.large = from.large;
    p.full = from.full;
    p.gen = from.gen;
    p.taken = p.seen = GetTickCount64();
    ScheduleOldLargeShrinks();
    surface_.Invalidate();
    return true;
}

void StageManager::MakeStand(Flight& f)
{
    const RECT to = IsRectEmpty(&f.to) ? PlaceOf(f.window) : f.to;
    const LONG w = to.right - to.left, h = to.bottom - to.top;
    f.stand = true;
    const std::wstring app = AppKeyOf(KeyOf(f.window));
    const auto card = placeholders_.find(app);
    const bool dark = card != placeholders_.end() && card->second.dark;
    f.standKey = L"stage|stand|" + std::to_wstring(f.picture->width) + L"x" + std::to_wstring(f.picture->height) + (dark ? L"|d" : L"|l");
    f.picture = std::make_shared<const WindowPicture>(PlaceholderPicture({}, f.picture->width, f.picture->height, dark));
    if (w <= 0 || h <= 0)
        return;
    const float s = PopupScale(WorkArea()), g = std::min(1.f, kPanelPx / float(std::max(w, h)));
    f.large = genie::StandInPicture(to, {}, IsZoomed(f.window) ? 0.f : 8.f * s * g, g);
    if (f.large)
        f.largeKey = f.standKey + L"|" + std::to_wstring(f.large->width) + L"x" + std::to_wstring(f.large->height);
    for (const int px : {std::clamp(int(std::lround(96.f * s)), 32, 256), 128, 96, 64, 48, 32}) {
        f.icon = tasks_.Icon(app, px);
        if (f.icon.Empty())
            continue;
        f.iconKey = L"stage|stand|" + app + L"|" + std::to_wstring(px);
        break;
    }
    Log(L"stage: %p has no picture, its card grows", f.window);
}

} // namespace wuyou
