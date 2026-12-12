#include "ui/desktop_gestures.h"

#include "clock.h"
#include "log.h"
#include "motion.h"
#include "shell/keyboard_hook.h"
#include "shell/touchpad_gesture.h"
#include "ui/window_place.h"
#include "ui/window_preview.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <string>

namespace atrium {

namespace {

// The screen follows the fingers; let go, it goes on (or back) on one spring, critically damped. The first frames
// seen catch up with the fingers (kCatch) rather than jump to where they already are.
constexpr motion::Spring kSlide{0.38f, 1.f}, kCatch{0.1f, 1.f};
// The screen moves on every refresh, not only when the pad reports (125 times a second against a screen's 240):
// where the fingers will be as the frame is seen, from where they were last and how fast they went, at most
// kAheadMs on (their speed is that of the last few tens of ms, so it fades as they stop).
constexpr double kAheadMs = 16;
// Past the first or the last desktop the screen gives at most kRubber of itself. kGap DIP of black between two
// desktops; a window sent off the screen goes kEdge DIP past its edge.
constexpr float kRubber = 0.1f, kGap = 18, kEdge = 40;
// Windows is asked once the screen is nearly there (kSendNear), at the latest kSendLateMs after the fingers
// lift: were its own swipe still on (its setting not read again yet), it has done it by then, and is not asked a
// second time.
constexpr float kSendNear = 0.04f;
constexpr double kSendLateMs = 360;
// The layer goes once Windows shows the desktop switched to, its own slide between the two over (kSettleMs after
// it does, not before kSwitchMinMs after it was asked; at most kSwitchMaxMs), or once the desktop is in front
// after Win+D (or behind again: kShownMs after, at most kShownMaxMs). A swipe again within kRecentMs goes from
// the desktop switched to (Windows may not have written it down yet).
constexpr double kSettleMs = 120, kSwitchMinMs = 260, kSwitchMaxMs = 1500, kShownMs = 50, kShownMaxMs = 1000, kRecentMs = 1500;
// kSafetyTimer: no fingers for kSafetyMs (the input stopped), no end kReleasedMs after they lifted: it goes all
// the same. kWaitTimer: at rest, waiting for Windows, a look every kWaitMs instead of a frame on every refresh.
constexpr UINT_PTR kSafetyTimer = 0x5F01, kWaitTimer = 0x5F02;
constexpr UINT kSafetyMs = 8000, kReleasedMs = 3000, kWaitMs = 30;
// The layer goes, and the keys are sent, from the message loop: never inside a frame of its own.
constexpr UINT kEndMessage = WM_APP + 0x35, kSendMessage = WM_APP + 0x36;
constexpr wchar_t kDesktopsKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\VirtualDesktops";

DWORD CloakOf(HWND h)
{
    DWORD cloaked = 0;
    return SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) ? cloaked : 0;
}

bool ClassIs(HWND h, std::initializer_list<const wchar_t*> names)
{
    wchar_t cls[32] = {};
    if (!GetClassNameW(h, cls, int(std::size(cls))))
        return false;
    return std::any_of(names.begin(), names.end(), [&](const wchar_t* n) { return wcscmp(cls, n) == 0; });
}

bool IsDesktopWindow(HWND h) { return ClassIs(h, {L"Progman", L"WorkerW"}); }

bool Own(HWND h)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    return pid == GetCurrentProcessId();
}

LONG_PTR ExStyle(HWND h) { return GetWindowLongPtrW(h, GWL_EXSTYLE); }

// A window of an app the screen shows: seen, not minimized; neither the desktop, nor WuYou's, nor a click-through
// overlay, nor Windows' taskbar.
bool Slides(HWND h)
{
    if (!IsWindowVisible(h) || IsIconic(h) || IsDesktopWindow(h) || Own(h) || (ExStyle(h) & WS_EX_TRANSPARENT) != 0)
        return false;
    if (ClassIs(h, {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"}))
        return false;
    RECT r{};
    return GetWindowRect(h, &r) && r.right > r.left && r.bottom > r.top;
}

// What lies under every window: Explorer's desktop windows (the wallpaper, the icons), WuYou's own there (its
// widgets).
bool UnderAll(HWND h, HWND layer)
{
    if (h == layer || !IsWindowVisible(h) || IsIconic(h) || CloakOf(h) != 0)
        return false;
    return IsDesktopWindow(h) || (Own(h) && (ExStyle(h) & WS_EX_TOPMOST) == 0);
}

std::vector<HWND> TopDown()
{
    std::vector<HWND> stack;
    EnumWindows(
        [](HWND h, LPARAM l) -> BOOL {
            reinterpret_cast<std::vector<HWND>*>(l)->push_back(h);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&stack));
    return stack;
}

// Windows' virtual desktops, left to right (none written down while there is only one).
std::vector<GUID> DesktopIds()
{
    std::vector<GUID> ids;
    DWORD bytes = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kDesktopsKey, L"VirtualDesktopIDs", RRF_RT_REG_BINARY, nullptr, nullptr, &bytes) != ERROR_SUCCESS ||
        bytes < sizeof(GUID))
        return ids;
    ids.resize(bytes / sizeof(GUID));
    bytes = DWORD(ids.size() * sizeof(GUID));
    if (RegGetValueW(HKEY_CURRENT_USER, kDesktopsKey, L"VirtualDesktopIDs", RRF_RT_REG_BINARY, nullptr, ids.data(), &bytes) != ERROR_SUCCESS)
        ids.clear();
    else
        ids.resize(bytes / sizeof(GUID));
    return ids;
}

bool ReadCurrent(const wchar_t* key, GUID& id)
{
    DWORD bytes = sizeof(id);
    return RegGetValueW(HKEY_CURRENT_USER, key, L"CurrentVirtualDesktop", RRF_RT_REG_BINARY, nullptr, &id, &bytes) == ERROR_SUCCESS && bytes == sizeof(id);
}

// The desktop shown: Windows 11 writes it beside the list, Windows 10 under the session.
bool CurrentDesktopId(GUID& id)
{
    if (ReadCurrent(kDesktopsKey, id))
        return true;
    DWORD session = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session))
        return false;
    const std::wstring key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\SessionInfo\\" + std::to_wstring(session) + L"\\VirtualDesktops";
    return ReadCurrent(key.c_str(), id);
}

// Show Desktop is on (Win+D): the desktop lies over the windows (those kept on top aside), not just under them.
bool DesktopRaised()
{
    bool desktop = false;
    for (HWND h : TopDown()) {
        if (!IsWindowVisible(h) || CloakOf(h) != 0 || Own(h) || (ExStyle(h) & WS_EX_TOPMOST) != 0)
            continue;
        if (IsDesktopWindow(h))
            desktop = true;
        else if (Slides(h))
            return desktop; // a window under it
    }
    return false;
}

// Show desktop: from the middle of the screen outward, until the window `r` (DIP of a screen w x h) is off it
// by kEdge. One in the middle goes left or right, in turn.
D2D1_POINT_2F Away(const D2D1_RECT_F& r, float w, float h, size_t index)
{
    float dx = ((r.left + r.right) / 2 - w / 2) / w, dy = ((r.top + r.bottom) / 2 - h / 2) / h;
    if (std::fabs(dx) < 0.02f && std::fabs(dy) < 0.02f) {
        dx = index % 2 ? 1.f : -1.f;
        dy = 0;
    }
    const float n = std::hypot(dx, dy);
    dx /= n;
    dy /= n;
    float t = std::numeric_limits<float>::max();
    if (dx > 1e-3f)
        t = std::min(t, (w - r.left + kEdge) / dx);
    if (dx < -1e-3f)
        t = std::min(t, (r.right + kEdge) / -dx);
    if (dy > 1e-3f)
        t = std::min(t, (h - r.top + kEdge) / dy);
    if (dy < -1e-3f)
        t = std::min(t, (r.bottom + kEdge) / -dy);
    return D2D1::Point2F(dx * t, dy * t);
}

bool Covers(const D2D1_RECT_F& over, const D2D1_RECT_F& r)
{
    return over.left <= r.left + 0.5f && over.top <= r.top + 0.5f && over.right >= r.right - 0.5f && over.bottom >= r.bottom - 0.5f;
}

} // namespace

void SendShortcut(std::initializer_list<WORD> keys)
{
    std::vector<INPUT> in;
    auto add = [&](WORD vk, bool up) {
        INPUT i{};
        i.type = INPUT_KEYBOARD;
        i.ki.wVk = vk;
        i.ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0u) | (vk == VK_LWIN || vk == VK_LEFT || vk == VK_RIGHT ? KEYEVENTF_EXTENDEDKEY : 0u);
        i.ki.dwExtraInfo = kAtriumSyntheticKey;
        in.push_back(i);
    };
    for (WORD vk : keys)
        add(vk, false);
    for (auto it = std::rbegin(keys); it != std::rend(keys); ++it)
        add(*it, true);
    SendInput(UINT(in.size()), in.data(), sizeof(INPUT));
}

DesktopGestures::DesktopGestures(HINSTANCE instance) : layer_(instance, L"Atrium Desktop Slide", false, 0, false, true)
{
    layer_.SetGlassless(true);
    layer_.SetUnderGlass(true); // the bars' glass shows it, as it shows the windows
    layer_.paint = [this](Canvas& c) { Paint(c); };
    layer_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); };
    layer_.onPresented = [this] {
        // Seen only once a frame with the pictures is on the screen: it then looks just as the screen did.
        if (mode_ != Mode::None && !revealed_ && readyFrame_) {
            layer_.SetRegion(D2D1::RectF(0, 0, 0, 0));
            revealed_ = true;
        }
    };
    if (FAILED(CoCreateInstance(CLSID_VirtualDesktopManager, nullptr, CLSCTX_ALL, IID_PPV_ARGS(desktops_.put()))))
        desktops_ = nullptr;
}

DesktopGestures::~DesktopGestures() { Stop(); }

bool DesktopGestures::BeginDesktops()
{
    if (Active())
        Stop();
    const std::vector<GUID> ids = DesktopIds();
    // The desktop shown: the one just switched to, else the one the window in front is on, else Windows' word.
    GUID current{};
    bool known = false;
    if (toAt_ >= 0 && ClockMs() - toAt_ < kRecentMs) {
        current = to_;
        known = true;
    }
    if (!known && desktops_) {
        const HWND fg = GetForegroundWindow();
        const HWND root = fg ? GetAncestor(fg, GA_ROOT) : nullptr;
        GUID id{};
        if (root && CloakOf(root) == 0 && !IsDesktopWindow(root) && SUCCEEDED(desktops_->GetWindowDesktopId(root, &id)) &&
            std::find(ids.begin(), ids.end(), id) != ids.end()) {
            current = id;
            known = true;
        }
    }
    if (!known)
        known = CurrentDesktopId(current);
    current_ = known ? current : GUID{};
    hasLeft_ = hasRight_ = false;
    const auto at = known ? std::find(ids.begin(), ids.end(), current) : ids.end();
    if (at != ids.end()) {
        if (at != ids.begin()) {
            left_ = *(at - 1);
            hasLeft_ = true;
        }
        if (at + 1 != ids.end()) {
            right_ = *(at + 1);
            hasRight_ = true;
        }
    }
    start_ = 0;
    if (!Open(Mode::Desktops))
        return false;
    Log(L"desktops: %zu desktop(s)%s, %s on the left, %s on the right; %zu window(s), %zu picture(s) of the desktop", ids.size(),
        known ? L"" : L" (which one shown: unknown)", hasLeft_ ? L"one" : L"none", hasRight_ ? L"one" : L"none", tiles_.size(), backdrops_.size());
    return true;
}

bool DesktopGestures::BeginShowDesktop(bool show)
{
    if (Active())
        Stop();
    // Down with the desktop in front already, or up without: the screen would not look as the layer starts.
    if (show == DesktopRaised())
        return false;
    showing_ = show;
    start_ = show ? 0.f : 1.f;
    if (!Open(Mode::ShowDesktop))
        return false;
    Log(L"desktops: show desktop %s, %zu window(s)", show ? L"(down)" : L"undone (up)", tiles_.size());
    return true;
}

bool DesktopGestures::DesktopShown() { return DesktopRaised(); }

bool DesktopGestures::Open(Mode mode)
{
    POINT pt{};
    GetCursorPos(&pt);
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi))
        return false;
    // The whole screen, to its last row: a pixel short, that row showed the screen under the layer, a line along
    // its edge. Windows takes it for a full-screen app the while (it holds its notifications back): it is up for
    // moments only, not as Stage Manager's layer is (stage_layout.cpp); WuYou's bars do not count their own.
    screen_ = mi.rcMonitor;
    mode_ = mode;
    following_ = true;
    caught_ = registered_ = revealed_ = readyFrame_ = ending_ = sendPosted_ = false;
    p_ = grab_ = target_ = start_;
    v_ = grabV_ = 0;
    grabAt_ = ClockMs();
    lastMs_ = 0;
    releasedAt_ = sentAt_ = switchedAt_ = -1;
    tiles_.clear();
    backdrops_.clear();
    // Unseen until it shows the screen as it is (onPresented); then it follows the fingers.
    layer_.SetRegionNone();
    layer_.Show(screen_, false, POINT{screen_.left, screen_.top}, false, false);
    constexpr UINT kZOnly = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
    SetWindowPos(layer_.Hwnd(), underBars ? underBars() : HWND_TOPMOST, 0, 0, 0, 0, kZOnly);
    Register();
    SetTimer(layer_.Hwnd(), kSafetyTimer, kSafetyMs, nullptr);
    layer_.Invalidate();
    return true;
}

// The desktop's own windows first, once for each desktop shown; then the windows, bottom first (DWM draws the
// pictures in the order they were asked for: where they lie over one another, the one in front is in front).
// Show Desktop undone: the windows behind the desktop, starting off the screen, as Win+D left them.
void DesktopGestures::Register()
{
    const std::vector<HWND> stack = TopDown();
    const HWND self = layer_.Hwnd();
    std::vector<int> sides{0};
    if (mode_ == Mode::Desktops) {
        if (hasLeft_)
            sides.push_back(-1);
        if (hasRight_)
            sides.push_back(1);
    }
    for (int side : sides)
        for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
            const HWND h = *it;
            RECT r{}, on{};
            if (!UnderAll(h, self) || !GetWindowRect(h, &r) || !IntersectRect(&on, &r, &screen_))
                continue;
            Backdrop b;
            b.side = side;
            if (FAILED(DwmRegisterThumbnail(self, h, &b.thumb)))
                continue;
            b.source = RECT{on.left - r.left, on.top - r.top, on.right - r.left, on.bottom - r.top};
            b.dest = RECT{on.left - screen_.left, on.top - screen_.top, on.right - screen_.left, on.bottom - screen_.top};
            backdrops_.push_back(b);
        }
    size_t index = 0;
    for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
        const HWND h = *it;
        if (!Slides(h))
            continue;
        int side = 0;
        bool here = false;
        if (mode_ == Mode::Desktops) {
            side = SideOf(h, here);
            if (side == -2)
                continue;
        } else if (CloakOf(h) != 0) {
            continue;
        }
        AddTile(h, side, here, index++);
    }
    registered_ = true;
}

void DesktopGestures::AddTile(HWND window, int side, bool here, size_t index)
{
    RECT place{}, on{};
    if (!PlaceOf(window, place) || !IntersectRect(&on, &place, &screen_))
        return;
    Tile t;
    t.window = window;
    t.side = side;
    t.here = here;
    SIZE source{};
    HRESULT hr = DwmRegisterThumbnail(layer_.Hwnd(), window, &t.thumb);
    if (SUCCEEDED(hr)) {
        hr = DwmQueryThumbnailSourceSize(t.thumb, &source);
        if (!ValidThumbnailSource(hr, source)) {
            DwmUnregisterThumbnail(t.thumb);
            if (SUCCEEDED(hr))
                hr = E_FAIL;
        }
    }
    if (FAILED(hr)) {
        Log(L"desktops: no picture of %p (0x%08X)", window, unsigned(hr));
        return;
    }
    RECT shows{};
    t.source = SourceOf(window, source, &shows);
    if (!IsIconic(window) && !IsRectEmpty(&shows))
        place = shows; // the picture lies over the window to the px
    const float s = layer_.Scale();
    t.home = D2D1::RectF(float(place.left - screen_.left) / s, float(place.top - screen_.top) / s, float(place.right - screen_.left) / s,
                         float(place.bottom - screen_.top) / s);
    const LONG_PTR ex = ExStyle(window);
    t.opaque = (ex & WS_EX_LAYERED) == 0;
    // Show desktop leaves a window kept on top where it is (Win+D does).
    if (mode_ == Mode::ShowDesktop && (ex & WS_EX_TOPMOST) == 0)
        t.away = Away(t.home, float(screen_.right - screen_.left) / s, float(screen_.bottom - screen_.top) / s, index);
    tiles_.push_back(t);
}

// The desktop a window is on: shown now (0), or hidden by Windows (cloaked by the shell) on the one beside.
// `here`: written down as on this one (not on every one): Windows hides it as it switches away.
int DesktopGestures::SideOf(HWND window, bool& here) const
{
    here = false;
    const DWORD cloak = CloakOf(window);
    if (cloak != 0 && cloak != DWM_CLOAKED_SHELL)
        return -2; // hidden by its app (a suspended one), or with its owner
    GUID id{};
    if (desktops_ && SUCCEEDED(desktops_->GetWindowDesktopId(window, &id)) && id != GUID{}) {
        if (id == current_ && current_ != GUID{}) {
            here = cloak == 0;
            return cloak ? -2 : 0;
        }
        if (hasLeft_ && id == left_)
            return -1;
        if (hasRight_ && id == right_)
            return 1;
    }
    return cloak ? -2 : 0; // shown: on this one (or on every one)
}

float DesktopGestures::Shown() const
{
    const float lo = hasLeft_ ? -1.f : 0.f, hi = hasRight_ ? 1.f : 0.f;
    if (p_ > hi)
        return hi + PadRubber(p_ - hi, kRubber);
    if (p_ < lo)
        return lo + PadRubber(p_ - lo, kRubber);
    return p_;
}

void DesktopGestures::Move(float progress, float velocity)
{
    if (!following_)
        return;
    if (mode_ == Mode::ShowDesktop) {
        grab_ = std::clamp(showing_ ? progress : 1 - progress, 0.f, 1.f);
        grabV_ = showing_ ? velocity : -velocity;
    } else {
        grab_ = progress;
        grabV_ = velocity;
    }
    grabAt_ = ClockMs();
    SetTimer(layer_.Hwnd(), kSafetyTimer, kSafetyMs, nullptr);
    // The next frame (they come on every refresh while the fingers are down) shows it.
}

void DesktopGestures::Release(bool commit, float velocity)
{
    if (!following_)
        return;
    following_ = false;
    releasedAt_ = ClockMs();
    velocity = std::clamp(velocity, -12.f, 12.f); // the spring goes on at the fingers' speed
    if (mode_ == Mode::Desktops) {
        v_ = velocity;
        const float way = grab_ != 0 ? grab_ : velocity;
        const int dir = way > 0 ? 1 : way < 0 ? -1 : 0;
        if (commit && ((dir > 0 && hasRight_) || (dir < 0 && hasLeft_))) {
            target_ = float(dir);
            to_ = dir > 0 ? right_ : left_;
        } else {
            target_ = 0;
        }
        Log(L"desktops: let go at %.2f screen(s), %.1f/s: %s", double(grab_), double(velocity),
            target_ > 0                      ? L"to the one on the right" :
            target_ < 0                      ? L"to the one on the left" :
            dir == 0                         ? L"back" :
            (dir > 0 ? hasRight_ : hasLeft_) ? L"back (short of half)" :
                                               L"back (none that way)");
    } else {
        v_ = showing_ ? velocity : -velocity;
        target_ = commit ? 1 - start_ : start_;
        Log(L"desktops: show desktop let go at %.2f, %.1f/s: %s", double(grab_), double(velocity), commit ? L"done" : L"back");
    }
    SetTimer(layer_.Hwnd(), kSafetyTimer, kReleasedMs, nullptr);
    layer_.Invalidate();
}

void DesktopGestures::Stop()
{
    if (mode_ == Mode::None)
        return;
    // Let go to go on: Windows is asked all the same.
    const bool commit = !following_ && (mode_ == Mode::Desktops ? target_ != 0 : target_ != start_);
    if (commit && sentAt_ < 0)
        Send();
    Finish();
}

void DesktopGestures::Paint(Canvas& c)
{
    // Nothing before the pictures are asked for: the first frame seen has them.
    if (mode_ == Mode::None || !registered_)
        return;
    const double now = c.now;
    // Where it was until the layer is seen (it then looks just as the screen did).
    const float dt = revealed_ && lastMs_ > 0 ? float(std::clamp(now - lastMs_, 0.0, FrameStepCap()) / 1000.0) : 0.f;
    lastMs_ = now;
    bool moving = false;
    if (revealed_ && following_) {
        // Where the fingers are as this frame is seen.
        float want = grab_ + grabV_ * float(std::clamp(now - grabAt_, 0.0, kAheadMs) / 1000.0);
        if (mode_ == Mode::ShowDesktop)
            want = std::clamp(want, 0.f, 1.f);
        if (!caught_) {
            kCatch.Step(p_, v_, want, dt);
            caught_ = std::fabs(p_ - want) < 0.004f;
        }
        if (caught_) {
            p_ = want; // where the fingers have it
            v_ = 0;
        }
    } else if (revealed_) {
        kSlide.Step(p_, v_, target_, dt);
        moving = !motion::Spring::AtRest(p_, v_, target_, 0.0005f);
        if (!moving) {
            p_ = target_;
            v_ = 0;
        }
    }

    const float s = c.scale, w = float(screen_.right - screen_.left) / s;
    const LONG pw = screen_.right - screen_.left, ph = screen_.bottom - screen_.top;
    c.D2D()->Clear(D2D1::ColorF(0, 0, 0, 1)); // between two desktops; the whole layer at once, not blended in
    const float at = mode_ == Mode::Desktops ? Shown() : 0.f, e = mode_ == Mode::ShowDesktop ? std::clamp(p_, 0.f, 1.f) : 0.f;
    // Each desktop's offset, whole px: every picture of one moves as one, none changes size.
    const auto offset = [&](int side) { return mode_ == Mode::Desktops ? LONG(std::lround((float(side) - at) * (w + kGap) * s)) : 0L; };
    std::vector<POINT> moves(tiles_.size());
    for (size_t i = 0; i < tiles_.size(); ++i) {
        Tile& t = tiles_[i];
        moves[i] = POINT{offset(t.side) + LONG(std::lround(t.away.x * e * s)), LONG(std::lround(t.away.y * e * s))};
        t.shown = D2D1::RectF(t.home.left + float(moves[i].x) / s, t.home.top + float(moves[i].y) / s, t.home.right + float(moves[i].x) / s,
                              t.home.bottom + float(moves[i].y) / s);
    }
    // A picture wholly behind another's is put away (maximized windows over one another): DWM drew every one of
    // them, the whole screen over, on every frame. The desktop too, behind one over all of it.
    for (size_t i = 0; i < tiles_.size(); ++i) {
        Tile& t = tiles_[i];
        t.covered = false;
        for (size_t j = i + 1; j < tiles_.size() && !t.covered; ++j)
            t.covered = tiles_[j].opaque && tiles_[j].side == t.side && Covers(tiles_[j].shown, t.shown);
    }
    const auto push = [&](HTHUMBNAIL thumb, RECT dest, const RECT& source, bool hidden) {
        DWM_THUMBNAIL_PROPERTIES p{};
        p.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
        p.rcDestination = dest;
        p.rcSource = source;
        p.opacity = 255;
        p.fVisible = !hidden && dest.right > 0 && dest.left < pw && dest.bottom > 0 && dest.top < ph && dest.right > dest.left && dest.bottom > dest.top;
        p.fSourceClientAreaOnly = FALSE;
        DwmUpdateThumbnailProperties(thumb, &p);
    };
    for (const Backdrop& b : backdrops_) {
        RECT dest = b.dest;
        OffsetRect(&dest, offset(b.side), 0);
        const D2D1_RECT_F d = D2D1::RectF(float(dest.left) / s, float(dest.top) / s, float(dest.right) / s, float(dest.bottom) / s);
        const bool hidden = std::any_of(tiles_.begin(), tiles_.end(), [&](const Tile& t) { return t.opaque && t.side == b.side && Covers(t.shown, d); });
        push(b.thumb, dest, b.source, hidden);
    }
    for (size_t i = 0; i < tiles_.size(); ++i) {
        const Tile& t = tiles_[i];
        RECT dest{LONG(std::lround(t.home.left * s)), LONG(std::lround(t.home.top * s)), LONG(std::lround(t.home.right * s)),
                  LONG(std::lround(t.home.bottom * s))};
        OffsetRect(&dest, moves[i].x, moves[i].y);
        push(t.thumb, dest, t.source, t.covered);
    }
    readyFrame_ = true;

    if (!revealed_ || following_) {
        c.Continue();
        return;
    }
    if (ending_)
        return;
    if (Done(now, moving)) {
        ending_ = true;
        KillTimer(layer_.Hwnd(), kWaitTimer);
        if (!PostMessageW(layer_.Hwnd(), kEndMessage, 0, 0))
            SetTimer(layer_.Hwnd(), kSafetyTimer, USER_TIMER_MINIMUM, nullptr);
        return;
    }
    if (moving)
        c.Continue();
    else
        SetTimer(layer_.Hwnd(), kWaitTimer, kWaitMs, nullptr); // at rest, waiting for Windows
}

bool DesktopGestures::Done(double now, bool moving)
{
    const bool commit = mode_ == Mode::Desktops ? target_ != 0 : target_ != start_;
    if (!commit)
        return !moving; // back as it was: nothing to ask
    if (sentAt_ < 0) {
        if (!sendPosted_ && (std::fabs(p_ - target_) < kSendNear || now - releasedAt_ >= kSendLateMs)) {
            sendPosted_ = true;
            if (!PostMessageW(layer_.Hwnd(), kSendMessage, 0, 0))
                Send();
        }
        return false;
    }
    // Not before Windows shows it done (the desktop in front or behind again, the desktop switched to): under the
    // layer's last frame, the screen would change once it has gone.
    const bool desktops = mode_ == Mode::Desktops;
    if (switchedAt_ < 0 && (desktops ? Switched(true) : DesktopRaised() == showing_)) {
        switchedAt_ = now;
        Log(L"desktops: Windows has it %.0f ms after asked", now - sentAt_);
    }
    const bool settled = switchedAt_ >= 0 && (desktops ? now - switchedAt_ >= kSettleMs && now - sentAt_ >= kSwitchMinMs : now - switchedAt_ >= kShownMs);
    const bool late = now - sentAt_ >= (desktops ? kSwitchMaxMs : kShownMaxMs);
    if (!moving && late && !settled)
        Log(L"desktops: not seen done in %.0f ms: the layer goes all the same", now - sentAt_);
    return !moving && (settled || late);
}

void DesktopGestures::Send()
{
    sendPosted_ = false;
    if (mode_ == Mode::None || sentAt_ >= 0)
        return;
    sentAt_ = ClockMs();
    if (mode_ == Mode::Desktops) {
        toAt_ = sentAt_;
        if (Switched(false)) {
            Log(L"desktops: Windows had switched by itself (its own four-finger swipe still on: sign out once)");
        } else {
            SendShortcut({VK_LCONTROL, VK_LWIN, WORD(target_ > 0 ? VK_RIGHT : VK_LEFT)});
        }
    } else {
        if (DesktopRaised() == showing_) {
            switchedAt_ = sentAt_;
            Log(L"desktops: the desktop was %s by itself (Windows' own three-finger swipe still on: sign out once)", showing_ ? L"shown" : L"put back");
        } else {
            SendShortcut({VK_LWIN, WORD('D')});
        }
    }
    layer_.Invalidate();
}

// Windows has switched: the windows of the desktop switched to are shown, or those of this one hidden. `whole`:
// both, where there are such windows (its own slide from one to the other is over: under the layer, they show
// in between). With none to see, Windows' word.
bool DesktopGestures::Switched(bool whole) const
{
    const int side = target_ > 0 ? 1 : -1;
    bool comes = false, came = false, goes = false, gone = false;
    for (const Tile& t : tiles_) {
        if (t.side == side) {
            comes = true;
            came = came || !IsWindow(t.window) || (CloakOf(t.window) == 0 && IsWindowVisible(t.window));
        } else if (t.side == 0) {
            const bool hidden = (CloakOf(t.window) & DWM_CLOAKED_SHELL) != 0;
            gone = gone || hidden;
            goes = goes || (t.here && IsWindow(t.window));
        }
    }
    if (whole && (comes || goes))
        return (!comes || came) && (!goes || gone);
    if (came || gone)
        return true;
    GUID id{};
    return CurrentDesktopId(id) && id == to_;
}

void DesktopGestures::Finish()
{
    KillTimer(layer_.Hwnd(), kSafetyTimer);
    KillTimer(layer_.Hwnd(), kWaitTimer);
    mode_ = Mode::None;
    following_ = ending_ = sendPosted_ = false;
    // The layer first, its pictures after: the other way round, its own black showed for a frame between.
    if (layer_.Visible())
        layer_.Hide(false);
    Unregister();
}

void DesktopGestures::Unregister()
{
    for (const Tile& t : tiles_)
        if (t.thumb)
            DwmUnregisterThumbnail(t.thumb);
    for (const Backdrop& b : backdrops_)
        if (b.thumb)
            DwmUnregisterThumbnail(b.thumb);
    tiles_.clear();
    backdrops_.clear();
    registered_ = false;
}

bool DesktopGestures::Message(UINT m, WPARAM w, LPARAM, LRESULT&)
{
    switch (m) {
    case kEndMessage:
        if (ending_ && mode_ != Mode::None) // not a later gesture's
            Finish();
        return true;
    case kSendMessage:
        if (sendPosted_)
            Send();
        return true;
    case WM_TIMER:
        if (w == kWaitTimer) {
            KillTimer(layer_.Hwnd(), kWaitTimer);
            layer_.Invalidate();
            return true;
        }
        if (w == kSafetyTimer) {
            if (mode_ == Mode::None) {
                KillTimer(layer_.Hwnd(), kSafetyTimer);
            } else if (following_) {
                Log(L"desktops: no fingers for %u ms: back", kSafetyMs);
                Release(false, 0);
            } else {
                if (!ending_)
                    Log(L"desktops: no end in time");
                Stop();
            }
            return true;
        }
        return false;
    default: return false;
    }
}

} // namespace atrium
