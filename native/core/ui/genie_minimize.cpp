#include "ui/genie_minimize.h"

#include "clock.h"
#include "log.h"
#include "screen_state.h"
#include "shell/patient_call.h"
#include "shell/process_integrity.h"
#include "shell/keyboard_hook.h"
#include "shell/task_model.h"
#include "ui/genie_windows.h"

#include <windowsx.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace wuyou {

using namespace genie;

namespace {

bool Docked(HWND window) { return GetPropW(window, detail::kDockedMark) != nullptr; } // at the edge of the screen (ui/edge_dock.h)

constexpr UINT WM_GENIE_PICTURE = WM_APP + 0x5E;
constexpr UINT WM_GENIE_PRESS = WM_APP + 0x62, WM_GENIE_RELEASE = WM_APP + 0x63; // from the left-button gate (hook thread)
// ... a release in the zone whose press came before the gate moved there (the press brought the window to the front)
constexpr UINT WM_GENIE_LATE_RELEASE = WM_APP + 0x64;
constexpr UINT WM_GENIE_TITLE = WM_APP + 0x66; // a double click on the title bar (hook thread)
constexpr UINT WM_GENIE_KEY = WM_APP + 0x65; // wParam: the window Win+Down (lParam 0) or Win+M (1) was pressed on (hook thread)
constexpr ULONGLONG kFrontFreshMs = 5000; // the picture of the window in front is taken again this much later, if it was used since
constexpr ULONGLONG kJustFrontMs = 600; // a window that goes down is told of a little late: another may be in front by then
constexpr UINT_PTR kWatchTimer = 0x4751, kFreshTimer = 0x4753, kDeferTimer = 0x4756, kForwardTimer = 0x4757, kAllDownTimer = 0x4758;
constexpr UINT kAllDownMs = 1200; // Win+M: Windows' own animation of the window in front stays off this long
constexpr UINT kWatchMs = 300, kNearWatchMs = 50, kFreshMs = 180;
// drawn: a window just in front may still be repainting; near: a picture's age at the buttons, band: around them
constexpr ULONGLONG kDrawnMs = 350, kNearMs = 1000, kBandMs = 4000, kReprobeMs = 2000;
constexpr unsigned kMaxBackoff = 5; // a picture that will not come is asked for again after 350 ms, 700 ms ... 11 s
constexpr DWORD kGateWaitMs = 150; // the longest a release waits for the cover (Windows' limit for the hook is 300 ms or more)
constexpr double kDeferredCoverMs = 45; // a release waits this long for the picture asked for at its press, then the one at hand covers
constexpr double kDeferredLateMs = 75;  // later than this, the cover would not show before the gate lets the release go
constexpr float kStandInPx = 960, kSharpStandInPx = 2560; // a stand-in picture is drawn at most this many px across
// Pictures of windows not in front stay, for their caption-button minimize (and their way back out of the icon).
constexpr size_t kPictureBudget = 128ULL * 1024 * 1024, kSharpPictureBudget = 384ULL * 1024 * 1024;
// A picture stays of every open window, not only of the one in front: any of them can go down or come back
// without being in front (its minimize button clicked from behind, Win+M, the keyboard, the app itself).
// Those not in front are kept at most this many px either way (the one in front, at the screen's); sharp, whole.
constexpr int kBackPictureMax = 2560;
constexpr ULONGLONG kBackScanMs = 2000; // open windows with no picture of them are looked for this often, one picture each time

GenieMinimize* g_genie = nullptr; // the one effect, for its hook

void CALLBACK OnMinimizeStart(HWINEVENTHOOK hook, DWORD event, HWND h, LONG object, LONG child, DWORD thread, DWORD time)
{
    if (HoldWinEvent(OnMinimizeStart, hook, event, h, object, child, thread, time))
        return;
    if (object != OBJID_WINDOW || !g_genie)
        return;
    if (event == EVENT_SYSTEM_MINIMIZESTART)
        g_genie->Minimizing(h);
    else if (event == EVENT_SYSTEM_MINIMIZEEND)
        g_genie->CameUp(h);
}

void CALLBACK OnForeground(HWINEVENTHOOK hook, DWORD event, HWND window, LONG object, LONG child, DWORD thread, DWORD time)
{
    if (HoldWinEvent(OnForeground, hook, event, window, object, child, thread, time))
        return;
    if (object == OBJID_WINDOW && g_genie)
        g_genie->Foreground();
}

} // namespace

GenieMinimize::GenieMinimize(HINSTANCE instance, std::function<std::optional<RECT>(HWND)> target, std::function<bool(HWND)> skip)
    : instance_(instance),
      surface_(instance, L"WuYou Genie", false, 0, false, true),
      snapshots_(surface_.Hwnd(), WM_GENIE_PICTURE),
      target_(std::move(target)),
      skip_(std::move(skip))
{
    pictureCache_.SetMaxBytes(kPictureBudget);
    surface_.SetGlassless(true);
    surface_.SetRegionNone(); // over everything and out of the way until something pours
    surface_.paint = [this](Canvas& c) { Paint(c); };
    surface_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT&) { return OnMessage(m, w, l); };
}

GenieMinimize::~GenieMinimize()
{
    SetHardwareHost(nullptr);
    SetEnabled(false);
    Shutdown();
    DestroyOverlayWindow();
}

bool GenieMinimize::OnMessage(UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_TIMER: return OnTimer(w);
    case WM_GENIE_PRESS: OnPress(POINT{GET_X_LPARAM(l), GET_Y_LPARAM(l)}); return true;
    case WM_GENIE_RELEASE:
    case WM_GENIE_LATE_RELEASE: OnRelease(uint32_t(w), POINT{GET_X_LPARAM(l), GET_Y_LPARAM(l)}, m == WM_GENIE_LATE_RELEASE); return true;
    case WM_GENIE_TITLE: OnTitleClick(uint32_t(w), POINT{GET_X_LPARAM(l), GET_Y_LPARAM(l)}); return true;
    case WM_GENIE_KEY: DownByKey(reinterpret_cast<HWND>(w), l == 1); return true;
    case WM_GENIE_RESTORE: RunRestores(); return true;
    case WM_GENIE_PICTURE:
        for (WindowSnapshots::Result& r : snapshots_.Take())
            if (r.shrinkGen != 0)
                TakeSmaller(r);
            else
                TakePicture(r);
        return true;
    default: return false;
    }
}

bool GenieMinimize::OnTimer(UINT_PTR id)
{
    switch (id) {
    case kWatchTimer: Watch(); return true;
    case kAllDownTimer: EndAllDown(); return true;
    case kIdleTimer:
        KillTimer(surface_.Hwnd(), kIdleTimer);
        if (flights_.empty())
            surface_.Hide(false);
        return true;
    case kFreshTimer: RunPending(); return true;
    case kForwardTimer:
        RunForward(); // its fresh picture did not come in time: the one at hand, if any
        return true;
    case kDeferTimer:
        RunDeferredCover(); // the picture asked for at the press did not come in time: the one at hand
        return true;
    default: return false;
    }
}

// Win+M (`all`) or Win+Down pressed on `window` (OnKey).
void GenieMinimize::DownByKey(HWND window, bool all)
{
    if (all) {
        EndAllDown();
        Quiet(allDown_ = window, true); // it pours from its picture: nothing of Windows' beneath
        SetTimer(surface_.Hwnd(), kAllDownTimer, kAllDownMs, nullptr);
        return;
    }
    const auto minimize = [window] { PostMessageW(window, WM_SYSCOMMAND, SC_MINIMIZE, 0); };
    if (!Minimize(window, minimize))
        minimize();
}

// A picture of a window not in front, made smaller (KeepSmaller).
void GenieMinimize::TakeSmaller(WindowSnapshots::Result& r)
{
    const auto meta = pictureMeta_.find(r.window);
    if (sharp_ || meta == pictureMeta_.end() || meta->second.shrinkGen != r.shrinkGen || meta->second.shrunkFrom != meta->second.pictureId || !r.large.ok)
        return; // sharp since it was asked for: kept whole
    if (r.window == front_ || InFlight(r.window)) { // in front again, or on its way: whole; looked at again later
        meta->second.shrunkFrom = 0;
        return;
    }
    const WindowPictureCache::Entry* e = pictureCache_.Find(r.window, meta->second.key.pid);
    if (!e)
        return;
    const WindowSnapshotKey key = e->key;
    const RECT frame = e->frame;
    if (pictureCache_.Put(key, frame, std::make_shared<const WindowPicture>(std::move(r.large))))
        meta->second.shrunkFrom = meta->second.pictureId = ++nextPictureId_;
}

void GenieMinimize::TakePicture(WindowSnapshots::Result& r)
{
    for (HardwareFlight& hf : hwFlights_)
        if (hf.probing && hf.window == r.window) { // a restored window looked at: drawn yet, or blank
            hf.probing = false;
            hf.drawn = r.picture.ok;
            hf.probeAtMs = ClockMs() + kDrawnProbeMs;
        }
    WindowSnapshotKey key{};
    if (!r.large.ok || !pictureMeta_.contains(r.window) || r.key.pid == 0 || !QueryWindowSnapshotKey(r.window, ++nextPictureGen_, key) ||
        !SnapshotMatchesLiveIdentity(r.key, key)) {
        if (ShouldRunPendingOnSnapshotFailure(r.window, pending_, r.requestId, pendingRequestId_, false))
            RunPending(); // the bar's minimize goes on at once, not after kFreshMs
        return;
    }
    PictureMeta& meta = EnsureProcessMeta(r.window, key);
    const RECT frame = IsIconic(r.window) ? meta.frame : Frame(r.window);
    if (pictureCache_.Put(key, frame, std::make_shared<const WindowPicture>(std::move(r.large)))) {
        meta.frame = frame;
        meta.pictureId = ++nextPictureId_;
        meta.tries = 0;
    }
    if (r.window == deferred_.window)
        RunDeferredCover();
    else if (r.window == pending_)
        RunPending();
    else if (r.window == forward_)
        RunForward();
    else if (r.window == front_)
        Watch(); // ready now (primed, held), not on the next watch: a minimize in between would go without it
}

GenieMinimize::PictureMeta& GenieMinimize::EnsureProcessMeta(HWND window, const WindowSnapshotKey& key)
{
    PictureMeta& meta = pictureMeta_[window];
    if (meta.key.pid != 0 && key.pid != 0 && meta.key.pid != key.pid) {
        pictureCache_.Erase(window);
        meta = PictureMeta{};
    }
    if (key.pid != 0)
        meta.key = key;
    return meta;
}

void GenieMinimize::Shutdown()
{
    if (g_genie == this)
        g_genie = nullptr;
    if (hook_)
        UnhookWinEvent(hook_);
    if (fgHook_)
        UnhookWinEvent(fgHook_);
    hook_ = fgHook_ = nullptr;
    keyWindow_ = nullptr;
    if (keyToken_)
        KeyboardHook::Instance().Remove(std::exchange(keyToken_, 0));
    primed_ = nullptr;
    primedPicture_ = 0;
    SetGate(nullptr, RECT{});
    KillTimer(surface_.Hwnd(), kWatchTimer);
    watchMs_ = 0;
    KillTimer(surface_.Hwnd(), kIdleTimer);
    RunPending();
    Release(held_, !held_ || !(skip_ && skip_(held_)));

    std::vector<std::function<void()>> hwCallbacks = DrainHardwareFlights();
    std::vector<std::function<void()>> pendingRestores = DrainGenieShutdownRestores(
        flights_, [](HWND h) { return IsWindow(h) != FALSE; }, [this](const std::wstring& key) { surface_.ForgetImage(key); },
        [this](HWND h) { ReleaseTransitions(h, !(skip_ && skip_(h))); });
    transitionLeases_.Clear([this](HWND h) { return skip_ && skip_(h); }, [](HWND h) { return IsWindow(h) != FALSE; }, SetTransitionsDisabled);
    pictureCache_.Clear();
    pictureMeta_.clear();
    front_ = nullptr;
    surface_.SetRegionNone();
    surface_.Hide(false);
    for (const auto& cb : hwCallbacks)
        cb();
    for (const auto& restore : pendingRestores)
        restore();
}

void GenieMinimize::SetEnabled(bool on)
{
    if (on == enabled_)
        return;
    enabled_ = on;
    if (on) {
        g_genie = this;
        hook_ = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr, OnMinimizeStart, 0, 0,
                                WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (!keyToken_)
            keyToken_ = KeyboardHook::Instance().Add(&GenieMinimize::OnKey, this);
        fgHook_ =
            SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, OnForeground, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        Pace(false);
    } else {
        Shutdown();
    }
    ANIMATIONINFO ai{sizeof(ai)};
    const bool windowsAnimates = !SystemParametersInfoW(SPI_GETANIMATION, sizeof(ai), &ai, 0) || ai.iMinAnimate != 0;
    BOOL effects = TRUE;
    const bool effectsOn = !SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &effects, 0) || effects;
    // Off, a window that goes down without the genie (not held yet) simply vanishes, and windows open, close,
    // maximize and restore in one frame (Windows' own animations, which WuYou leaves to Windows): worth
    // knowing in a report.
    Log(L"genie: %s (Windows' own window animations %s, animation effects %s)", on ? L"on" : L"off", windowsAnimates ? L"on" : L"off",
        effectsOn ? L"on" : L"off");
}

void GenieMinimize::SetTiming(double flightMs, double dissolveMs)
{
    flightMs_ = std::isfinite(flightMs) ? std::clamp(flightMs, 80.0, 5000.0) : kGenieFlightMs;
    dissolveMs_ = std::isfinite(dissolveMs) ? std::clamp(dissolveMs, 30.0, 2000.0) : kGenieDissolveMs;
    GenieFlightConfig cfg = stateMachine_.Config();
    cfg.flightMs = flightMs_;
    cfg.dissolveMs = dissolveMs_;
    stateMachine_.SetConfig(cfg);
}

void GenieMinimize::AcquireTransitions(HWND window) { transitionLeases_.Acquire(window, QueryTransitionsDisabled, SetTransitionsDisabled); }

void GenieMinimize::ReleaseTransitions(HWND window, bool restoreAttribute)
{
    transitionLeases_.Release(window, restoreAttribute, [](HWND h) { return IsWindow(h) != FALSE; }, SetTransitionsDisabled);
}

void GenieMinimize::Quiet(HWND window, bool on)
{
    if (on) {
        AcquireTransitions(window);
        return;
    }
    ReleaseTransitions(window, true);
    // Up now, and no hold of the genie's on it: its own animations (maximize, restore, close), whatever they were
    // while it was down (Work&Flow turns them off for a window it puts away).
    if (!transitionLeases_.Contains(window) && IsWindow(window) && !IsIconic(window))
        SetTransitionsDisabled(window, false);
}

// Win+Down on the window in front, where Windows would minimize it: kept from Windows and done as the bar's
// click is, under a fresh picture, so no animation of Windows' runs beneath. Any other use of it (a maximized
// window restored, a snapped one moved on) and any other window stay Windows'. On the hook thread.
bool GenieMinimize::OnKey(void* context, DWORD vk, DWORD, bool extended, bool down, bool, ULONG_PTR extraInfo)
{
    auto* self = static_cast<GenieMinimize*>(context);
    if (vk == 'M' && down && extraInfo != kWuYouSyntheticKey && ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) &&
        !(GetAsyncKeyState(VK_SHIFT) & 0x8000)) {
        if (const HWND front = self->keyWindow_.load(std::memory_order_acquire); front && GetForegroundWindow() == front)
            PostMessageW(self->surface_.Hwnd(), WM_GENIE_KEY, reinterpret_cast<WPARAM>(front), 1);
        return false; // Windows' own, all the same
    }
    if (vk != VK_DOWN || extraInfo == kWuYouSyntheticKey)
        return false;
    if (!down)
        return std::exchange(self->keyKept_, false);
    if (self->keyKept_)
        return true; // held down: once is enough
    auto held = [](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; };
    const HWND window = self->keyWindow_.load(std::memory_order_acquire);
    if (!extended || !window || !(held(VK_LWIN) || held(VK_RWIN)) || held(VK_SHIFT) || held(VK_CONTROL) || held(VK_MENU))
        return false;
    if (GetForegroundWindow() != window || IsZoomed(window) || IsIconic(window) || IsSnapped(window))
        return false;
    if (!PostMessageW(self->surface_.Hwnd(), WM_GENIE_KEY, reinterpret_cast<WPARAM>(window), 0))
        return false;
    // Windows did not see the arrow: another key in its place, or the Windows key would seem pressed alone
    // and open the start menu as it comes up (WuYou's too, WinKey: it goes by any other key).
    INPUT mask[2]{};
    mask[0].type = mask[1].type = INPUT_KEYBOARD;
    mask[0].ki.wVk = mask[1].ki.wVk = 0xE8; // assigned to nothing
    mask[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, mask, sizeof(INPUT));
    self->keyKept_ = true;
    return true;
}

void GenieMinimize::EndAllDown()
{
    KillTimer(surface_.Hwnd(), kAllDownTimer);
    if (const HWND window = std::exchange(allDown_, nullptr))
        Quiet(window, false);
}

void GenieMinimize::Release(HWND window, bool restoreTransitions)
{
    if (window && window == held_) {
        held_ = nullptr;
        ReleaseTransitions(window, restoreTransitions);
    }
}

void GenieMinimize::Hold(HWND window)
{
    if (window == held_ && (!window || transitionLeases_.Contains(window)))
        return;
    Release(held_, !held_ || !(skip_ && skip_(held_)));
    if (window && IsWindow(window)) {
        AcquireTransitions(window);
        held_ = window;
    }
}

std::optional<GenieMinimize::CachedPictureHit> GenieMinimize::LookupCachedPicture(HWND window)
{
    WindowSnapshotKey key{};
    if (!QueryWindowSnapshotKey(window, 0, key)) {
        pictureCache_.Erase(window);
        pictureMeta_.erase(window);
        return std::nullopt;
    }
    const WindowPictureCache::Entry* entry = pictureCache_.Find(window, key.pid);
    if (!entry || !entry->picture || !entry->picture->ok || entry->picture->image.Empty()) {
        if (const auto it = pictureMeta_.find(window); it != pictureMeta_.end() && it->second.key.pid != key.pid)
            pictureMeta_.erase(it);
        return std::nullopt;
    }
    const auto metaIt = pictureMeta_.find(window);
    const RECT frame = (metaIt != pictureMeta_.end() && !IsRectEmpty(&metaIt->second.frame)) ? metaIt->second.frame : entry->frame;
    const uint64_t pictureId = (metaIt != pictureMeta_.end() && metaIt->second.pictureId != 0) ? metaIt->second.pictureId : ++nextPictureId_;
    return CachedPictureHit{entry->picture, frame, pictureId};
}

std::optional<GenieMinimize::CachedPictureHit> GenieMinimize::StandIn(HWND window)
{
    if (!IsWindow(window) || !IsIconic(window))
        return std::nullopt;
    bool maximized = false;
    const RECT frame = ComebackFrame(window, maximized);
    const int fw = frame.right - frame.left, fh = frame.bottom - frame.top;
    if (fw < 16 || fh < 16)
        return std::nullopt;
    const float s = float(GetDpiForWindow(window)) / 96.f;
    const float g = std::min(1.f, (sharp_ ? kSharpStandInPx : kStandInPx) / float(std::max(fw, fh)));
    // Its icon about 96 DIP across on screen.
    IconImage icon;
    if (standInIcon_)
        for (const int px : {std::clamp(int(std::lround(96.f * s * g)), 32, 256), 128, 96, 64, 48, 32}) {
            icon = standInIcon_(window, px);
            if (!icon.Empty())
                break;
        }
    std::shared_ptr<const WindowPicture> picture = StandInPicture(frame, icon, maximized ? 0.f : 8.f * s * g, g);
    if (!picture)
        return std::nullopt;
    return CachedPictureHit{std::move(picture), frame, ++nextPictureId_};
}

void GenieMinimize::CameUp(HWND window)
{
    // Ours pour out of the icon (the bar's click); a window of which a picture was kept for that, coming up
    // some other way (Alt+Tab, its app, Windows), shows Windows' own animation: noted, it tells which it was.
    if (!enabled_ || std::ranges::any_of(hwFlights_, [window](const HardwareFlight& f) { return f.window == window; }) ||
        std::ranges::any_of(flights_, [window](const Flight& f) { return f.window == window; }))
        return;
    const auto meta = pictureMeta_.find(window);
    if (meta != pictureMeta_.end() && meta->second.poured)
        Log(L"genie: %p came up not from its icon (Alt+Tab, its app or Windows)", window);
}

// Why a window come to the front is not one the genie pours, once (core.log).
void GenieMinimize::NoteFront(const wchar_t* why) const
{
    if (newSeen_ && seen_)
        Log(L"genie: %p in front: %s (style %08llX, ex %08llX)", seen_, why, static_cast<unsigned long long>(GetWindowLongPtrW(seen_, GWL_STYLE)),
            static_cast<unsigned long long>(GetWindowLongPtrW(seen_, GWL_EXSTYLE)));
}

// The window in front, if it is one that minimizes and is the genie's, or handed off (HandedOff); else none.
HWND GenieMinimize::FrontWindow()
{
    HWND fg = GetForegroundWindow();
    HWND root = fg ? GetAncestor(fg, GA_ROOT) : nullptr;
    // A dialog goes down with the window it belongs to; one on the taskbar itself with a hidden owner (WeCom) is its own.
    if (root && !Minimizable(root)) {
        if (HWND owner = GetAncestor(fg, GA_ROOTOWNER); owner && owner != root)
            root = owner;
    }
    DWORD pid = 0;
    if (root)
        GetWindowThreadProcessId(root, &pid);
    const HWND seen = pid == GetCurrentProcessId() ? nullptr : root;
    newSeen_ = seen != seen_;
    seen_ = seen;
    if (pid == GetCurrentProcessId() || !Minimizable(root)) {
        if (root && pid != GetCurrentProcessId() && IsWindowVisible(root) && !IsIconic(root))
            NoteFront(L"not one that minimizes (a tool window, owned, the shell's, or not answering)");
        return nullptr;
    }
    if (!HandedOff(root) && skip_ && skip_(root)) {
        NoteFront(L"Work&Flow's");
        return nullptr;
    }
    return root;
}

void GenieMinimize::SetFront(HWND root, ULONGLONG now)
{
    if (!held_ || !HasActiveHardwareMinimize(held_))
        Release(held_, !(skip_ && skip_(held_)));
    if (front_)
        wasFront_ = front_;
    front_ = root;
    frontSince_ = now;
    keyWindow_ = nullptr; // until this one is known to pour
}

// Pictures stay of every window still open or gone down, whichever way it went, so each one pours into its
// icon and back out of it as itself (a stand-in only for one never seen); those not in front are kept
// smaller. A window gone, or hidden away (closed to its tray), has its picture dropped.
void GenieMinimize::ForgetGone(HWND front)
{
    std::erase_if(pictureMeta_, [&](const auto& kv) {
        const HWND h = kv.first;
        if (h == front || h == pending_ || h == forward_ || InFlight(h) || (IsWindow(h) && IsWindowVisible(h)))
            return false;
        pictureCache_.Erase(h);
        return true;
    });
}

// The window in front: a picture of it while the pointer is near its caption buttons, and the gate on them.
void GenieMinimize::Watch()
{
    if (pending_)
        return;
    // No one sees the screen: no pictures taken, nothing followed, until input comes (screen_state.h).
    if (ScreenAsleep()) {
        Pace(false);
        return;
    }
    HWND root = FrontWindow();
    // A window another animation owns: only the gate on its buttons, for its owner to cover it (HandOff).
    const bool handed = HandedOff(root);
    if (!handed)
        PrimeHanded(nullptr);
    const ULONGLONG now = GetTickCount64();
    const bool sameFront = root == front_;
    if (!sameFront)
        SetFront(root, now);
    ForgetGone(root);
    KeepSmaller(handed ? nullptr : root);
    PictureBackground(handed ? nullptr : root);
    if (primed_ && (primed_ != root || now > primedUntil_))
        Unprime();
    WindowSnapshotKey key{};
    const auto known = sameFront && root ? pictureMeta_.find(root) : pictureMeta_.end();
    if (known != pictureMeta_.end() && known->second.key.pid != 0)
        key = known->second.key; // the same window in front: its process is still the one asked last time
    else if (root && !QueryWindowSnapshotKey(root, 0, key)) {
        NoteFront(L"its process cannot be asked");
        root = nullptr;
    }
    if (!root) {
        keyWindow_ = nullptr;
        SetGate(nullptr, RECT{});
        Pace(false);
        return;
    }
    PictureMeta& meta = EnsureProcessMeta(root, key);
    if (!meta.integrityChecked) {
        meta.higherIntegrity = WindowHasHigherIntegrity(root);
        meta.integrityChecked = true;
    }
    if (meta.higherIntegrity) { // Windows keeps an elevated app's picture and animation from WuYou
        if (held_ == root && !HasActiveHardwareMinimize(root))
            Release(root);
        keyWindow_ = nullptr;
        SetGate(nullptr, RECT{});
        Pace(false);
        return;
    }
    const RECT was = meta.frame;
    meta.frame = Frame(root);
    // Up in front: a picture of it is no longer one of it gone down. Not while it goes down under its picture
    // (its flight under way, the app not done yet): marked up then, its picture was dropped once it had landed
    // and the next restore had none, so the window came back without pouring out of its icon.
    if (!HasActiveHardwareMinimize(root))
        meta.poured = false;
    if (!SameSize(was, meta.frame))
        meta.resizedAt = now;
    const bool settled = now - frontSince_ >= kDrawnMs && now - meta.resizedAt >= kDrawnMs;
    if (handed) {
        keyWindow_ = nullptr;
        HandOffGate(root, meta, settled, now);
    } else {
        WatchButtons(root, meta, settled, now);
    }
}

// The window in front and its caption buttons: the gate on them, its picture ready as the pointer comes near.
void GenieMinimize::WatchButtons(HWND root, PictureMeta& meta, bool settled, ULONGLONG now)
{
    // A picture of the window as it is now: a stale one of another size would pour the wrong shape.
    const WindowPictureCache::Entry* cached = pictureCache_.Find(root, meta.key.pid);
    const bool fits = cached && cached->picture && cached->picture->ok && SameSize(cached->frame, meta.frame);
    const bool icon = target_ && target_(root).has_value();
    if (!icon)
        NoteFront(L"no icon of it on a bar");
    POINT pt{};
    GetCursorPos(&pt);
    const RECT& r = meta.frame;
    const auto [buttons, band] = CaptionZoneOf(root, r);
    const bool atButtons = PtInRect(&buttons, pt) != FALSE;
    const bool nearButtons = icon && PtInRect(&band, pt) != FALSE;
    // A game or a video filling its screen (not maximized) is left alone until the pointer is at its buttons.
    const bool quiet = FullscreenLike(root, r) && !nearButtons;
    // Its caption buttons are hit-tested once for each size it settles at (again near them, now and then,
    // if they did not answer: a busy app).
    if (icon && !quiet && (settled || nearButtons) && (!SameSize(meta.probed, r) || (!meta.hitButtons && nearButtons && now - meta.probedAt >= kReprobeMs)))
        ProbeButtons(root, meta);
    // Windows' own animations stay on: the gate turns its minimize animation off as its minimize button is
    // released. Held while the pointer is at the buttons only where the gate cannot tell that button (an app
    // drawing its own), or the layer cannot cover the window first (no hardware layer).
    const bool gated = hardwareHost_ && icon && !quiet && meta.hitButtons;
    keyWindow_ = hardwareHost_ && icon && !quiet && fits ? root : nullptr; // Win+Down (OnKey)
    if (atButtons && fits && icon && !gated)
        Hold(root);
    else if (held_ == root && !HasActiveHardwareMinimize(root))
        Release(root);
    // The gate is on the buttons of the window in front all the while it is in front, whatever its size, not
    // only once this watch has seen the pointer near them: it looks every 300 ms, and a quick click came first.
    SetGate(gated ? root : nullptr, buttons);
    if (atButtons && fits && icon) {
        Arm(r);
        Prime(root);
    }
    Pace(nearButtons);
    if (icon && !quiet && settled)
        FreshPicture(root, meta, fits, atButtons ? kNearMs : nearButtons ? kBandMs : kFrontFreshMs, nearButtons, now);
}

// One picture once the window has settled in front (at each size it takes), so a click straight on its
// minimize button has one at hand; fresher ones while the pointer is near its buttons, and now and then
// while it is used, for the ways down that do not say so before (Win+M, the app itself). A picture that
// does not come is asked for again less and less often.
void GenieMinimize::FreshPicture(HWND root, PictureMeta& meta, bool fits, ULONGLONG freshMs, bool nearButtons, ULONGLONG now)
{
    if (fits ? now - meta.taken < freshMs || (!nearButtons && !UsedSince(meta.taken)) : now - meta.taken < (kDrawnMs << std::min(meta.tries, kMaxBackoff)))
        return;
    meta.taken = now;
    if (!fits)
        ++meta.tries;
    snapshots_.Request(root, 64, 64, 0, LargeMax(root));
}

// The gate on the caption buttons of a window another animation owns (HandedOff), its buttons hit-tested
// as the genie's own; no pictures taken, nothing held: its owner covers it as its minimize button is released.
void GenieMinimize::HandOffGate(HWND window, PictureMeta& meta, bool settled, ULONGLONG now)
{
    if (held_ == window && !HasActiveHardwareMinimize(window))
        Release(window, false);
    if (primed_ == window)
        Unprime();
    POINT pt{};
    GetCursorPos(&pt);
    const RECT& r = meta.frame;
    const auto [buttons, band] = CaptionZoneOf(window, r);
    const bool nearButtons = PtInRect(&band, pt) != FALSE;
    if ((settled || nearButtons) && (!SameSize(meta.probed, r) || (!meta.hitButtons && nearButtons && now - meta.probedAt >= kReprobeMs)))
        ProbeButtons(window, meta);
    // Always: many chat apps draw their buttons themselves and say nothing of them (OnRelease).
    SetGate(window, buttons);
    // Its cover drawn ahead while the pointer is near its buttons: on the release only shown.
    PrimeHanded(nearButtons && (meta.hitButtons || Docked(window)) ? window : nullptr);
    Pace(nearButtons);
}

void GenieMinimize::PrimeHanded(HWND window)
{
    if (!handPrime_ || (!window && !handPrimed_))
        return;
    handPrimed_ = window;
    handPrime_(window); // again for the same window too: its picture or frame may have changed
}

// Each picture of a window not in front is looked at once: a larger one than kBackPictureMax is made smaller
// on the snapshot worker (the result replaces it, WM_GENIE_PICTURE), so many windows' pictures fit the budget.
void GenieMinimize::KeepSmaller(HWND front)
{
    if (sharp_)
        return; // kept whole
    for (auto& [h, meta] : pictureMeta_) {
        if (h == front || h == pending_ || h == forward_ || meta.pictureId == 0 || meta.shrunkFrom == meta.pictureId || InFlight(h))
            continue;
        meta.shrunkFrom = meta.pictureId;
        const WindowPictureCache::Entry* e = pictureCache_.Find(h, meta.key.pid);
        if (!e || !e->picture || !e->picture->ok || std::max(e->picture->width, e->picture->height) <= kBackPictureMax)
            continue;
        meta.shrinkGen = ++nextShrinkGen_;
        snapshots_.RequestShrink(h, meta.shrinkGen, e->picture, kBackPictureMax);
    }
}

// Open windows with an icon and no picture of them at their size (not in front since WuYou started, or
// resized behind others): one is taken every kBackScanMs, smaller, so each has its own if it goes down or
// comes back without having been in front. Not while a game or a video fills the screen in front.
void GenieMinimize::PictureBackground(HWND front)
{
    const ULONGLONG now = GetTickCount64();
    if (now < backScanAt_ || (front && FullscreenLike(front, Frame(front))))
        return;
    backScanAt_ = now + kBackScanMs;
    std::vector<HWND> open;
    EnumWindows(
        [](HWND h, LPARAM lp) -> BOOL {
            if (Minimizable(h))
                reinterpret_cast<std::vector<HWND>*>(lp)->push_back(h);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&open));
    for (const HWND h : open) {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (h == front || h == pending_ || h == forward_ || pid == GetCurrentProcessId() || IsWindowCloaked(h) || (skip_ && skip_(h)) || !target_ ||
            !target_(h))
            continue;
        const RECT frame = Frame(h);
        if (FullscreenLike(h, frame) || PictureFits(h))
            continue;
        // Only into room the budget has: pictures from behind never push out others (nor each other, round
        // and round); one that will not come is given up on here, and tried again only once it is in front.
        const LONG w = frame.right - frame.left, hh = frame.bottom - frame.top;
        const int largeMax = sharp_ ? LargeMax(h) : std::min(LargeMax(h), kBackPictureMax);
        const double scale = std::min(1.0, double(largeMax) / double(std::max({LONG(1), w, hh})));
        const size_t bytes = size_t(double(w) * scale) * size_t(double(hh) * scale) * 4;
        if (w <= 0 || hh <= 0 || pictureCache_.TotalBytes() + bytes > pictureCache_.MaxBytes())
            continue;
        WindowSnapshotKey key{};
        if (!QueryWindowSnapshotKey(h, 0, key))
            continue;
        PictureMeta& meta = EnsureProcessMeta(h, key);
        if (meta.tries > kMaxBackoff || now - meta.taken < (kDrawnMs << std::min(meta.tries, kMaxBackoff)))
            continue;
        meta.taken = now;
        ++meta.tries;
        meta.frame = frame;
        snapshots_.Request(h, 64, 64, 0, largeMax);
        return; // one at a time
    }
}

void GenieMinimize::Pace(bool nearButtons)
{
    const UINT ms = nearButtons ? kNearWatchMs : kWatchMs;
    if (!enabled_ || ms == watchMs_)
        return;
    watchMs_ = ms;
    SetTimer(surface_.Hwnd(), kWatchTimer, ms, nullptr);
}

// Whether the window's caption buttons answer hit-testing: three points along its top right, where Windows,
// browsers, UWP and WinUI apps put close, maximize and minimize (46 DIP each).
void GenieMinimize::ProbeButtons(HWND window, PictureMeta& meta)
{
    const bool resized = !SameSize(meta.probed, meta.frame);
    meta.probed = meta.frame;
    meta.probedAt = GetTickCount64();
    meta.hitButtons = false;
    meta.minButton = RECT{};
    const float s = float(GetDpiForWindow(window)) / 96.f;
    const LONG y = meta.frame.top + LONG(12 * s);
    std::array<int, 3> hits{HTNOWHERE, HTNOWHERE, HTNOWHERE};
    constexpr std::array<float, 3> kAt{23.f, 69.f, 115.f};
    // On to the minimize button, wherever it is among them (it is remembered: OnMinButton); not past one that
    // does not answer (a busy app, each ask a moment of this thread's).
    for (size_t i = 0; i < kAt.size(); ++i) {
        hits[i] = CaptionHit(window, POINT{meta.frame.right - LONG(kAt[i] * s), y});
        if (hits[i] == HTMINBUTTON) {
            // Its middle 40 DIP across and the top 28 DIP down: on it, however tall the app's caption is.
            meta.minButton = RECT{-LONG((kAt[i] + 20) * s), 0, -LONG((kAt[i] - 20) * s), LONG(28 * s)};
            break;
        }
        if (hits[i] == HTNOWHERE)
            break;
    }
    // The gate only where it knows the minimize button: one whose close and maximize answered, its minimize not
    // (File Explorer's, at times), was gated and never poured; held at its buttons, it is.
    meta.hitButtons = !IsRectEmpty(&meta.minButton);
    // Once for each size it takes: an app whose buttons the gate cannot tell is covered only where it is held.
    if (!meta.hitButtons && resized)
        Log(L"genie: %p's minimize button does not answer (%d %d %d): held at its buttons instead", window, hits[0], hits[1], hits[2]);
}

void GenieMinimize::SetGate(HWND window, const RECT& zone)
{
    if (!window || IsRectEmpty(&zone)) {
        if (!gateWindow_)
            return;
        gateWindow_ = nullptr;
        pressHit_ = HTNOWHERE;
        pressPictureMs_ = 0;
        deferred_ = DeferredCover{};
        KillTimer(surface_.Hwnd(), kDeferTimer);
        KeyboardHook::Instance().ClearLeftButtonGate();
        const std::lock_guard l(gate_->lock);
        gate_->zone = gate_->title = RECT{};
        gate_->pressedIn = false;
        SetEvent(gate_->released); // a release still waiting goes on
        return;
    }
    if (!gate_) {
        auto gate = std::make_shared<ButtonGate>();
        gate->notify = surface_.Hwnd();
        gate->released = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!gate->released)
            return;
        gate_ = std::move(gate);
    }
    {
        const std::lock_guard l(gate_->lock);
        gate_->zone = zone;
        // The title bar of a window another animation owns: up to its buttons, no higher than any app's.
        gate_->title = RECT{};
        if (zoom_ && HandedOff(window)) {
            const RECT frame = Frame(window);
            gate_->title = RECT{frame.left, frame.top, zone.left, frame.top + LONG(std::lround(48.f * float(GetDpiForWindow(window)) / 96.f))};
        }
        if (gateWindow_ != window)
            ++gate_->zoneGen;
    }
    if (gateWindow_ == window)
        return;
    const bool wasSet = gateWindow_ != nullptr;
    gateWindow_ = window;
    pressHit_ = HTNOWHERE;
    if (wasSet)
        return; // already in: its zone is this window's now
    // On the hook thread: a press in the zone is looked at here (OnPress); the release after it waits until
    // OnRelease has the window covered, or let it go.
    KeyboardHook::Instance().SetLeftButtonGate([g = gate_](bool down, POINT pt) {
        std::unique_lock l(g->lock);
        const bool in = PtInRect(&g->zone, pt) != FALSE;
        if (down) {
            g->pressedIn = in;
            g->pressAt = pt;
            g->pressGen = g->zoneGen;
            if (in)
                PostMessageW(g->notify, WM_GENIE_PRESS, 0, MAKELPARAM(pt.x, pt.y));
            if (in || !PtInRect(&g->title, pt)) {
                g->titleMs = 0;
                return;
            }
            const ULONGLONG now = GetTickCount64();
            const bool twice = g->titleMs && now - g->titleMs <= GetDoubleClickTime() &&
                               2 * std::abs(pt.x - g->titleAt.x) <= GetSystemMetrics(SM_CXDOUBLECLK) &&
                               2 * std::abs(pt.y - g->titleAt.y) <= GetSystemMetrics(SM_CYDOUBLECLK);
            g->titleMs = twice ? 0 : now;
            g->titleAt = pt;
            if (!twice)
                return;
            const uint32_t seq = ++g->seq;
            ResetEvent(g->released);
            if (!PostMessageW(g->notify, WM_GENIE_TITLE, seq, MAKELPARAM(pt.x, pt.y)))
                return;
            const HANDLE released = g->released;
            l.unlock();
            WaitForSingleObject(released, kGateWaitMs);
            return;
        }
        // A press on the buttons of a window behind others brings it to the front, and the gate moves to it
        // only then: its release on the same buttons is looked at as one pressed there (OnRelease, late).
        const bool late = !g->pressedIn && g->pressGen != g->zoneGen && PtInRect(&g->zone, g->pressAt) != FALSE;
        if (!(std::exchange(g->pressedIn, false) || late) || !in)
            return;
        const uint32_t seq = ++g->seq;
        ResetEvent(g->released);
        if (!PostMessageW(g->notify, late ? WM_GENIE_LATE_RELEASE : WM_GENIE_RELEASE, seq, MAKELPARAM(pt.x, pt.y)))
            return;
        const HANDLE released = g->released;
        l.unlock();
        WaitForSingleObject(released, kGateWaitMs);
    });
    Log(L"genie: gate on %p's caption buttons", window);
}

bool GenieMinimize::PictureFits(HWND window)
{
    const auto meta = pictureMeta_.find(window);
    const WindowPictureCache::Entry* e = meta != pictureMeta_.end() ? pictureCache_.Find(window, meta->second.key.pid) : nullptr;
    if (!e || !e->picture || !e->picture->ok || !SameSize(e->frame, Frame(window)))
        return false;
    if (!sharp_)
        return true;
    // Sharp: a picture made smaller (before it was sharp) is taken again whole. One a few px short of the frame
    // (as Windows.Graphics.Capture gives some windows) is whole.
    const LONG side = std::max(e->frame.right - e->frame.left, e->frame.bottom - e->frame.top);
    return float(std::max(e->picture->width, e->picture->height)) >= 0.97f * float(std::min<LONG>(side, LargeMax(window)));
}

int GenieMinimize::LargeMax(HWND h) const { return LargePictureMax(h, sharp_); }

bool GenieMinimize::OnMinButton(HWND window, POINT pt, int live)
{
    if (live == HTMINBUTTON)
        return true;
    if (live == HTMAXBUTTON || live == HTCLOSE)
        return false;
    const auto meta = pictureMeta_.find(window);
    if (meta == pictureMeta_.end() || !InButton(meta->second.minButton, meta->second.probed, Frame(window), pt))
        return false;
    Log(L"genie: %p's minimize button by where it is (it said %d)", window, live);
    return true;
}

bool GenieMinimize::ReleasedOnMin(HWND window, POINT pt)
{
    const auto meta = pictureMeta_.find(window);
    if (meta != pictureMeta_.end() && InButton(meta->second.minButton, meta->second.probed, Frame(window), pt))
        return true;
    return OnMinButton(window, pt, CaptionHit(window, pt));
}

bool GenieMinimize::AmongOwnButtons(HWND window, POINT pt)
{
    const RECT r = Frame(window);
    const float s = float(GetDpiForWindow(window)) / 96.f;
    return pt.y >= r.top && pt.y < r.top + LONG(36 * s) && pt.x < r.right && pt.x >= r.right - LONG(150 * s);
}

void GenieMinimize::SetSharp(bool sharp)
{
    if (sharp == sharp_)
        return;
    sharp_ = sharp;
    pictureCache_.SetMaxBytes(sharp ? kSharpPictureBudget : kPictureBudget);
    if (!sharp)
        for (auto& [h, meta] : pictureMeta_)
            meta.shrunkFrom = 0; // each looked at again, made smaller (KeepSmaller)
    Log(L"genie: pictures %s", sharp ? L"sharp: whole, at the screen's resolution" : L"efficient: smaller ones of windows not in front");
}

void GenieMinimize::OnPress(POINT pt)
{
    pressPictureMs_ = 0;
    const bool on = enabled_ && PressedOn(gateWindow_, pt);
    pressHit_ = on ? CaptionHit(gateWindow_, pt) : HTNOWHERE;
    if (on && pressHit_ != HTMINBUTTON && OnMinButton(gateWindow_, pt, pressHit_))
        pressHit_ = HTMINBUTTON;
    if (!on && enabled_ && gateWindow_)
        if (const auto meta = pictureMeta_.find(gateWindow_);
            meta != pictureMeta_.end() && InButton(meta->second.minButton, meta->second.probed, Frame(gateWindow_), pt)) {
            const HWND under = WindowFromPoint(pt);
            wchar_t cls[64] = {};
            if (under)
                GetClassNameW(under, cls, int(std::size(cls)));
            Log(L"genie: a press on %p's minimize button went to %p (%s), another window over it", gateWindow_, under, cls[0] ? cls : L"?");
        }
    if (pressHit_ == HTMINBUTTON && HandedOff(gateWindow_))
        PrimeHanded(gateWindow_);
    // Before its release: what it shows as it changes its size takes Windows a few frames to give (ui/live_window.h).
    if (on && zoomSoon_ && HandedOff(gateWindow_) && (pressHit_ == HTMAXBUTTON || (pressHit_ == HTCLIENT && AmongOwnButtons(gateWindow_, pt))))
        zoomSoon_(gateWindow_);
    const auto meta = pressHit_ == HTMINBUTTON && !HandedOff(gateWindow_) ? pictureMeta_.find(gateWindow_) : pictureMeta_.end();
    if (meta == pictureMeta_.end())
        return;
    // Its minimize button: its layer made ready for the release, and the window as it is now, unless a
    // picture was taken a moment ago (the one at hand may be from when it came to the front).
    const bool fits = PictureFits(gateWindow_);
    if (fits)
        Prime(gateWindow_);
    if (fits && GetTickCount64() - meta->second.taken < kNearMs)
        return;
    meta->second.taken = GetTickCount64();
    pressPictureMs_ = ClockMs();
    snapshots_.Request(gateWindow_, 64, 64, 0, LargeMax(gateWindow_), true);
}

// The minimize button released (it was pressed too): the window's picture over it first, then the release
// goes to the app, which minimizes it under the picture; Minimizing finds the flight under way.
void GenieMinimize::OnRelease(uint32_t seq, POINT pt, bool late)
{
    const HWND window = gateWindow_;
    int pressed = std::exchange(pressHit_, HTNOWHERE);
    if (HandedOff(window)) {
        const int hit = late || pressed == HTMAXBUTTON ? CaptionHit(window, pt) : HTNOWHERE;
        if (late)
            pressed = !enabled_ || !PressedOn(window, pt) ? HTNOWHERE :
                      hit == HTMAXBUTTON                  ? HTMAXBUTTON :
                      OnMinButton(window, pt, hit)        ? HTMINBUTTON :
                                                            HTNOWHERE;
        if (enabled_ && pressed == HTMAXBUTTON && hit == HTMAXBUTTON && zoom_ && IsWindow(window) && !IsIconic(window) && PressedOn(window, pt) &&
            zoom_(window, [this, seq] { OpenGate(seq); }, false))
            return;
        // Among the buttons a window draws itself: it may be the one that maximizes it, or minimizes it.
        if (enabled_ && !late && pressed == HTCLIENT && zoom_ && IsWindow(window) && !IsIconic(window) && PressedOn(window, pt) &&
            AmongOwnButtons(window, pt) && !ReleasedOnMin(window, pt) && zoom_(window, [this, seq] { OpenGate(seq); }, true))
            return;
        if (enabled_ && pressed == HTMINBUTTON && IsWindow(window) && !IsIconic(window) && PressedOn(window, pt) && ReleasedOnMin(window, pt) &&
            handOff_(window, [this, seq] { OpenGate(seq); }))
            return;
        OpenGate(seq);
        return;
    }
    if (late) { // pressed before the gate was on it (OnPress did not see it): its picture kept from behind covers it
        pressed = enabled_ && PressedOn(window, pt) && OnMinButton(window, pt, CaptionHit(window, pt)) ? HTMINBUTTON : HTNOWHERE;
        pressPictureMs_ = 0;
        if (pressed == HTMINBUTTON) {
            Log(L"genie: %p minimize button pressed from behind", window);
            // Its picture from behind is of another size (resized there): one now, a moment for it below.
            WindowSnapshotKey key{};
            if (!PictureFits(window) && QueryWindowSnapshotKey(window, 0, key)) {
                EnsureProcessMeta(window, key).taken = GetTickCount64();
                pressPictureMs_ = ClockMs();
                snapshots_.Request(window, 64, 64, 0, LargeMax(window), true);
            }
        }
    }
    if (pressed != HTMINBUTTON) {
        OpenGate(seq);
        return;
    }
    const bool up = window && IsWindow(window) && !IsIconic(window), on = up && PressedOn(window, pt) && ReleasedOnMin(window, pt);
    const bool icon = target_ && target_(window).has_value();
    if (!enabled_ || !hardwareHost_ || !up || pending_ || HasActiveHardwareMinimize(window) || !on || !icon) {
        // Why a click on the minimize button is not poured (core.log).
        if (enabled_)
            Log(L"genie: %p minimize button released, not covered (layer %d, up %d, busy %d, on it %d, icon %d)", window, hardwareHost_ != nullptr, up,
                pending_ != nullptr || (up && HasActiveHardwareMinimize(window)), on, icon);
        OpenGate(seq);
        return;
    }
    // The picture asked for at the press is on its way: a moment for it (RunDeferredCover as it comes, or
    // kDeferTimer), then the one at hand covers the window.
    if (std::exchange(pressPictureMs_, 0.0) > ClockMs() - 400) {
        deferred_ = DeferredCover{window, seq, ClockMs()};
        SetTimer(surface_.Hwnd(), kDeferTimer, UINT(kDeferredCoverMs), nullptr);
        return;
    }
    if (CoverForRelease(window, seq))
        return;
    Log(L"genie: %p minimize button, no picture of it as it is: Windows animates it", window);
    OpenGate(seq);
}

void GenieMinimize::OnTitleClick(uint32_t seq, POINT pt)
{
    const HWND window = gateWindow_;
    if (enabled_ && zoom_ && HandedOff(window) && IsWindow(window) && !IsIconic(window) && PressedOn(window, pt) && CaptionHit(window, pt) == HTCAPTION &&
        zoom_(window, [this, seq] { OpenGate(seq); }, false))
        return;
    OpenGate(seq);
}

bool GenieMinimize::CoverForRelease(HWND window, uint32_t seq)
{
    const auto meta = pictureMeta_.find(window);
    const std::optional<CachedPictureHit> hit = meta != pictureMeta_.end() && PictureFits(window) ? LookupCachedPicture(window) : std::nullopt;
    const std::optional<RECT> to = target_ ? target_(window) : std::nullopt;
    if (!hit || !to)
        return false;
    Hold(window);
    eventMs_ = ClockMs();
    meta->second.poured = true;
    LaunchHardwareFlight(window, *hit, *to, [this, seq] { OpenGate(seq); }, false, true);
    return true;
}

void GenieMinimize::RunDeferredCover()
{
    KillTimer(surface_.Hwnd(), kDeferTimer);
    const DeferredCover d = std::exchange(deferred_, DeferredCover{});
    if (!d.window)
        return;
    const double late = ClockMs() - d.atMs;
    if (late <= kDeferredLateMs && enabled_ && hardwareHost_ && IsWindow(d.window) && !IsIconic(d.window) && !HasActiveHardwareMinimize(d.window) &&
        CoverForRelease(d.window, d.seq)) {
        Log(L"genie: %p minimize button, covered %.0f ms after the release", d.window, late);
        return;
    }
    Log(L"genie: %p minimize button, no picture of it as it is in time (%.0f ms): Windows animates it", d.window, late);
    OpenGate(d.seq);
}

void GenieMinimize::OpenGate(uint32_t seq) const
{
    if (!gate_)
        return;
    const std::lock_guard l(gate_->lock);
    if (gate_->seq == seq)
        SetEvent(gate_->released);
}

// Under its picture (its minimize button's, the bar's click): the picture has waited over it, unbent,
// for this moment, and flies now that the window has gone.
void GenieMinimize::DownUnderPicture(HWND window)
{
    // One under its picture pours once it is really off the screen (SettleCovered), not as Windows says it goes.
    for (HardwareFlight& f : hwFlights_)
        if (f.window == window && !f.isRestore && f.goingAtMs == 0.0)
            f.goingAtMs = ClockMs();
    if (const auto meta = pictureMeta_.find(window); meta != pictureMeta_.end())
        meta->second.poured = true; // its picture stays for its restore
    Release(window);
    if (front_ == window)
        front_ = nullptr;
    TickHardwareFlights(ClockMs());
}

// Told of only now that it is down (Win+M, its menu, the app itself), another window in front by then,
// maybe. The picture taken while it was in front, or behind the others, starts from its place and pours
// over Windows' own animation. Windows of WuYou's own other animations never come here (skip_).
void GenieMinimize::DownUnheld(HWND window)
{
    const bool front = window == front_ || (window == wasFront_ && GetTickCount64() - frontSince_ < kJustFrontMs);
    if (front_ == window)
        front_ = nullptr;
    const auto meta = front ? pictureMeta_.find(window) : pictureMeta_.end();
    if (meta == pictureMeta_.end())
        return;
    if (meta->second.higherIntegrity) {
        Log(L"genie: %p went down without it (the app runs as administrator)", window);
        return;
    }
    meta->second.poured = true;
    const WindowPictureCache::Entry* e = pictureCache_.Find(window, meta->second.key.pid);
    const bool fits = e && e->picture && e->picture->ok && SameSize(e->frame, meta->second.frame);
    const std::optional<RECT> icon = target_ ? target_(window) : std::nullopt;
    if (!hardwareHost_ || !fits || !icon || IsRectEmpty(&meta->second.frame)) {
        Log(L"genie: %p went down not held (picture %d, same size %d, icon %d)", window, e != nullptr, fits, icon.has_value());
        return;
    }
    // Moved since the last look, its size the same: from where it was as it went.
    bool maximized = false;
    if (const RECT place = ComebackFrame(window, maximized); !maximized && SameSize(place, meta->second.frame))
        meta->second.frame = place;
    const std::optional<CachedPictureHit> hit = LookupCachedPicture(window);
    if (!hit)
        return;
    eventMs_ = ClockMs();
    LaunchHardwareFlight(window, *hit, *icon, nullptr, false, false);
    Log(L"genie: %p went down on its own, poured from its picture", window);
}

void GenieMinimize::Minimizing(HWND window)
{
    if (!enabled_)
        return;
    if (HasActiveHardwareMinimize(window)) {
        DownUnderPicture(window);
        return;
    }
    if (window != held_ && skip_ && skip_(window)) {
        if (front_ == window)
            front_ = nullptr; // another animation's (Work&Flow's): not the genie's to note
        return;
    }
    if (window != held_) {
        DownUnheld(window);
        return;
    }
    if (skip_ && skip_(window)) {
        Release(window, false);
        front_ = nullptr;
        return;
    }
    eventMs_ = ClockMs();
    const std::optional<CachedPictureHit> hit = LookupCachedPicture(window);
    if (hit && !hardwareHost_)
        Rise(window); // drawn by the bar's thread: it comes up after the first frame (OnHardwareFramePresented)
    const std::optional<RECT> to = target_ ? target_(window) : std::nullopt;
    Release(window);
    front_ = nullptr;
    if (!hit || !to) {
        Log(L"genie: %p went down without it (picture %d, icon %d)", window, hit.has_value(), to.has_value());
        return;
    }
    pictureMeta_[window].poured = true;
    if (hardwareHost_) {
        LaunchHardwareFlight(window, *hit, *to, nullptr, false, false);
        return;
    }
    Launch(Flight{hit->picture, {}, hit->frame, *to, 0, window});
}

bool GenieMinimize::Minimize(HWND window, std::function<void()> minimize)
{
    if (!enabled_ || !Minimizable(window) || WindowHasHigherIntegrity(window))
        return false;
    if ((skip_ && skip_(window)) || !target_ || !target_(window)) {
        Log(L"genie: minimize of %p without it (icon %d, other owner %d)", window, target_ && target_(window).has_value(), skip_ && skip_(window));
        return false;
    }
    if (pending_) {
        // An app's windows going into its icon together: one after another, each with its fresh picture.
        if (window != pending_ && std::ranges::none_of(queued_, [window](const auto& q) { return q.first == window; }))
            queued_.emplace_back(window, std::move(minimize));
        return true;
    }
    WindowSnapshotKey key{};
    QueryWindowSnapshotKey(window, 0, key);
    PictureMeta& meta = EnsureProcessMeta(window, key);
    meta.frame = Frame(window);
    meta.taken = GetTickCount64();
    Hold(window);
    front_ = window;
    Arm(meta.frame);
    pending_ = window;
    pendingMinimize_ = std::move(minimize);
    // The overlay made ready over it (its swap chain, the picture there is) while the fresh one is taken:
    // the flight's first frame is then one draw and one present, over the window before it goes.
    Prime(window);
    pendingRequestId_ = ++nextSnapshotRequestId_;
    snapshots_.Request(window, 64, 64, 0, LargeMax(window), true, pendingRequestId_);
    SetTimer(surface_.Hwnd(), kFreshTimer, kFreshMs, nullptr);
    return true;
}

void GenieMinimize::RunPending()
{
    RunPendingOne();
    // The next of an app's windows going down together, now that this one is on its way.
    while (!pending_ && !queued_.empty()) {
        auto [window, minimize] = std::move(queued_.front());
        queued_.erase(queued_.begin());
        if (IsWindow(window) && !IsIconic(window) && !Minimize(window, minimize))
            minimize(); // no picture for it to pour (or the effect is off): down as Windows does it
    }
}

void GenieMinimize::RunPendingOne()
{
    KillTimer(surface_.Hwnd(), kFreshTimer);
    const HWND window = std::exchange(pending_, nullptr);
    pendingRequestId_ = 0;
    std::function<void()> minimize = std::exchange(pendingMinimize_, nullptr);
    if (!window || !minimize)
        return;
    const std::optional<CachedPictureHit> hit = LookupCachedPicture(window);
    if (enabled_ && hit && !hardwareHost_)
        Rise(window);
    const std::optional<RECT> to = target_ ? target_(window) : std::nullopt;
    if (!enabled_ || !hit || !to) {
        if (enabled_)
            Log(L"genie: minimize of %p without it (picture %d, icon %d)", window, hit.has_value(), to.has_value());
        Release(window);
        minimize();
        return;
    }
    pictureMeta_[window].poured = true;
    if (hardwareHost_) {
        eventMs_ = ClockMs();
        LaunchHardwareFlight(window, *hit, *to, std::move(minimize), false, true, kGenieDockCoverTimeoutMs);
        return;
    }
    minimize();
}

bool GenieMinimize::Forward(HWND window, std::function<void()> raise)
{
    if (!enabled_ || !hardwareHost_ || !window || !IsWindow(window) || !IsWindowVisible(window) || IsIconic(window) || IsWindowCloaked(window))
        return false;
    if ((skip_ && skip_(window)) || !target_ || !target_(window)) {
        Log(L"genie: %p to the front without it (icon %d, other owner %d)", window, target_ && target_(window).has_value(), skip_ && skip_(window));
        return false;
    }
    const RECT frame = Frame(window);
    if (FullscreenLike(window, frame))
        return false;
    if (forward_) // clicked again while the last one waits for its picture: that one comes up now
        RunForward();
    WindowSnapshotKey key{};
    QueryWindowSnapshotKey(window, 0, key);
    PictureMeta& meta = EnsureProcessMeta(window, key);
    forward_ = window;
    forwardStep_ = std::move(raise);
    // A picture of it as it is now, unless one of its size was taken a moment ago (it was in front then).
    if (PictureFits(window) && GetTickCount64() - meta.taken < kNearMs) {
        RunForward();
        return true;
    }
    meta.taken = GetTickCount64();
    snapshots_.Request(window, 64, 64, 0, LargeMax(window), true);
    SetTimer(surface_.Hwnd(), kForwardTimer, kFreshMs, nullptr);
    return true;
}

void GenieMinimize::RunForward()
{
    KillTimer(surface_.Hwnd(), kForwardTimer);
    const HWND window = std::exchange(forward_, nullptr);
    std::function<void()> raise = std::exchange(forwardStep_, nullptr);
    if (!window || !raise)
        return;
    const std::optional<CachedPictureHit> hit = enabled_ && IsWindow(window) && !IsIconic(window) ? LookupCachedPicture(window) : std::nullopt;
    const std::optional<RECT> to = hit && target_ ? target_(window) : std::nullopt;
    if (!hit || !to || !hardwareHost_) {
        if (enabled_)
            Log(L"genie: %p to the front without it (picture %d, icon %d)", window, hit.has_value(), to.has_value());
        raise();
        return;
    }
    Log(L"genie: %p comes to the front out of its icon", window);
    eventMs_ = ClockMs();
    LaunchHardwareFlight(window, *hit, *to, std::move(raise), true, false);
}

bool GenieMinimize::Restore(HWND window, std::function<void()> restore)
{
    if (!enabled_ || WindowHasHigherIntegrity(window))
        return false;
    if (skip_ && skip_(window)) {
        Log(L"genie: restore of %p left to its other owner", window);
        return false;
    }
    const std::optional<RECT> to = target_ ? target_(window) : std::nullopt;
    if (!to) {
        Log(L"genie: restore of %p without it: no icon of it on a bar", window);
        return false;
    }
    std::optional<CachedPictureHit> hit = LookupCachedPicture(window);
    if (!hit) {
        // No picture of it (it went down before one was taken, or behind other windows): it still pours out
        // of its icon, as a stand-in that dissolves into it, never coming up at once.
        hit = StandIn(window);
        Log(L"genie: restore of %p with no picture of it: %s", window, hit ? L"a stand-in pours out" : L"none either, Windows animates it");
        if (!hit)
            return false;
    }
    if (!hardwareHost_)
        Rise(window); // drawn by the bar's thread: it comes up after the first frame (OnHardwareFramePresented)
    eventMs_ = ClockMs();
    if (hardwareHost_) {
        LaunchHardwareFlight(window, *hit, *to, std::move(restore), true, false);
        return true;
    }
    Launch(Flight{hit->picture, {}, hit->frame, *to, 0, window, std::move(restore)});
    return true;
}

} // namespace wuyou
