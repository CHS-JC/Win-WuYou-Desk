// Popup theme colors, monitor-edge placement helpers, and the compositor-paced frame pump.
#pragma once

#include <windows.h>
#include <d2d1_3.h>

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

namespace wuyou {

// Ink and washes over the popup glass, which is the bar's clear material:
// dark ink where the glass shows something bright, light ink elsewhere (the
// render thread decides, WM_GLASS_INK). Text gets a soft halo, as on the bar.
// `panel` is only painted when the glass is unavailable (its own tone).
struct Theme {
    bool light = false; // dark ink
    D2D1_COLOR_F panel, border, text, subtext, faint, hover, press, accent, accentText, divider, card, cardHot, halo;
    static Theme For(bool darkInk);
    // Between the light (0) and the dark (1) ink, while the ink fades.
    static Theme Mix(float darkInk);
    // The plain stand-in panel: its tone, and the ink over it.
    static Theme Panel();
    // The bar's tint and transparency (ApplySettings), which decide the stand-in's tone.
    static void SetGlass(uint32_t tint, double transparency);
};

// Where every popup goes (D32): kPopupGapDip inside the bar's glass on whichever
// edge it sits on; Left aligns with the bar's start (left, or top on a side edge),
// Right with its end, Center with the work area's middle; inside the work area.
constexpr float kPopupGapDip = 12;
enum class PopupAlign { Left, Right, Center };
float PopupScale(RECT bar); // px per DIP on the bar's monitor
RECT PopupRect(RECT bar, D2D1_SIZE_F sizeDip, PopupAlign align);
POINT PopupAnchor(RECT bar, RECT rect);
POINT PopupOrigin(RECT bar, RECT popup, RECT anchor);

constexpr UINT WM_SURFACE_FRAME = WM_APP + 0x42;

// One corner for all WuYou draws (setting cornerRadius, DIP): the bar, its panels and menus, a docked window's
// neighbours, the keyboard layouts, the widgets. What is smaller than two of them ends in a half circle; what lies
// `pad` inside one is concentric with it. Windows' own are kWindowCorner, whatever the app, and cannot be told
// another one: with the setting there, all are alike. UI thread.
inline constexpr float kWindowCorner = 8;
void SetCorner(float dip);
float Corner(float height = 1000);
float InnerCorner(float pad, float height = 1000);

// The compositor at the display's highest refresh rate while anything moves (DCompositionBoostCompositorClock,
// Windows 11): a display that lowers its rate while little changes (Dynamic Refresh Rate: most 120 Hz and faster
// laptops, some desktop monitors) showed every animation at 60 frames a second. Each holder (the frame pump, the
// render thread of each bar) holds it while its frames come, each hold let go once; it ends as the last one
// lets go. Nothing before build 22000.
void HoldCompositorBoost(bool hold);
// The display's refresh rate as the compositor runs now (frames a second; 0 if not known).
double CompositorRate();
// When the frame drawn now will be on the screen (ClockMs's clock): the compositor's next tick after `nowMs`, as
// the frame pump last saw it tick; `nowMs` itself if it has not lately. Animations take their time from it: each
// frame then moves them on by whole refresh periods, however soon after the tick the UI thread came to draw it
// (taken as the moment it was drawn, the steps went uneven, a few ms either way at 240 Hz: visible as judder).
double FrameTime(double nowMs);
// Waits for the next frame this PC is to draw (performance.h), for the threads that move windows: false if the compositor
// gave none.
bool WaitFrame();
// The compositor's clock has ticked lately: a frame that does not come is late.
bool ClockTicks();
// Told of each animation as it ends: how many frames it had in how many ms (FramePace).
void NotePace(int frames, double ms);
// How far one frame may move an animation on (ms). A frame later than that (the UI thread held up) moves it only
// that far: the motion waits rather than jumps.
double FrameStepCap();
// The same for a window's picture on its way: late, it goes on from where it was, a step no longer than usual.
inline double StageStepCap() { return std::min(34.0, FrameStepCap()); }

// Frames for the popups' animations, in step with the compositor: a thread
// waits for each tick of its clock (DCompositionWaitForCompositorClock; before
// Windows 11, DwmFlush) and tells the windows that want a frame. (A 10 ms timer
// really fires every 16-31 ms and stutters.) The boost is held while frames are
// wanted and a moment after (kBoostLingerMs), so that one animation following
// another does not drop the display's rate in between.
class FramePump {
public:
    FramePump(const FramePump&) = delete;
    FramePump& operator=(const FramePump&) = delete;
    static FramePump& Get();
    void Want(HWND h);
    void Shutdown();

private:
    FramePump() = default;
    ~FramePump();
    void Run();
    void Boost(bool on);

    std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<HWND> wanting_;
    double wantedAt_ = 0; // since when, the first of them
    DWORD painter_ = 0; // the thread the windows are drawn on: it goes first while they move
    bool stop_ = false, boosted_ = false;
    std::thread thread_;
};

} // namespace wuyou
