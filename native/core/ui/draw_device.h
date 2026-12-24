// The device WuYou's own surfaces are drawn with (ui/surface.h): the graphics card that drives the screen. Drawn by the
// processor (WARP), as they were, a window flying over a 4K screen took it longer than a frame, on all its cores, just as
// the apps laid themselves out anew beside it. The processor still draws where there is no card, or one that fails again
// and again.
//
// One for all surfaces, kept while WuYou runs: making it takes far longer than a frame.
#pragma once

#include "icon_image.h"

#include <d2d1_1.h>
#include <d3d11_4.h>
#include <dcomp.h>
#include <dxgi1_4.h>
#include <winrt/base.h>

#include <memory>

namespace wuyou {

inline constexpr wchar_t kSurfaceClass[] = L"WuYouSurface";

// A card that was lost so often in a row is not asked again: its driver would take every surface with it each time.
struct GpuTrust {
    static constexpr int kMost = 3;
    static constexpr double kWithinMs = 120'000;
    int losses = 0;
    double last = -1e12;

    // Lost at `now` (ms). True: do without it from now on.
    bool Lost(double now)
    {
        losses = now - last < kWithinMs ? losses + 1 : 1;
        last = now;
        return losses >= kMost;
    }
};

class DrawDevice {
public:
    winrt::com_ptr<ID3D11Device> d3d;
    winrt::com_ptr<IDXGIFactory2> dxgi;
    winrt::com_ptr<IDCompositionDevice> dcomp;
    winrt::com_ptr<ID2D1Factory1> d2dFactory;
    winrt::com_ptr<ID2D1Device> d2d;
    bool hardware = false;

    DrawDevice() = default;
    ~DrawDevice();
    DrawDevice(const DrawDevice&) = delete;
    DrawDevice& operator=(const DrawDevice&) = delete;

    // UI thread only.
    static std::shared_ptr<DrawDevice> Get(); // null: none at all
    static void Keep(bool on);                // while WuYou runs; else it goes with the last surface that uses it
    void Lose();                              // it failed: the next Get() makes another
    void Idle();                              // a surface is done with it: what it kept for later goes
    static size_t CardMb();                   // of the card's memory, what this process holds

    // A picture on the card before a frame needs it. Any thread, best not the UI's: a window's picture on a 4K screen is
    // 33 MB to copy. Kept while the picture is, in a limited room; nothing happens where the processor draws.
    static void Put(const IconImage& image);
    static winrt::com_ptr<ID2D1Bitmap> Find(const IconImage& image, ID2D1DeviceContext* context); // null: not there

private:
    bool Complete();
    void Watch();
    static void CALLBACK Removed(PTP_CALLBACK_INSTANCE, void* context, PTP_WAIT, TP_WAIT_RESULT);

    bool lost_ = false;
    HANDLE removed_ = nullptr;
    PTP_WAIT wait_ = nullptr;
    DWORD cookie_ = 0, thread_ = 0;
};

} // namespace wuyou
