// Hardware D3D11 + DirectComposition Genie mesh renderer owned exclusively by Bar's render thread.
#pragma once

#include "../icon_image.h"
#include "genie_mesh.h"
#include "gpu.h"

#include <windows.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi1_3.h>
#include <winrt/base.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace atrium {

struct GenieFlightDraw {
    uint64_t flightId = 0;
    uint64_t pictureId = 0;
    std::shared_ptr<const IconImage> image;
    int picWidth = 0;
    int picHeight = 0;
    int padPx = kGenieDefaultPicturePadPx;
    RECT fromRect{};
    RECT toRect{};
    GenieFlightPhase phase = GenieFlightPhase::Flying;
    bool isRestore = false;
    double phaseStartMs = 0.0;
    double flightMs = kGenieFlightMs;
    double dissolveMs = kGenieDissolveMs;
    GenieDirection direction = GenieDirection::Down;
    bool inferDirection = true;
};

inline constexpr size_t kMaxGenieCutouts = 4;

struct GenieCutoutPack {
    int count = 0;
    std::array<std::array<float, 4>, kMaxGenieCutouts> rects{};
    bool operator==(const GenieCutoutPack&) const = default;
};

// Converts visible screen-space bar rects into surface-local pixel cutouts capped at kMaxGenieCutouts.
inline GenieCutoutPack BuildGenieCutoutPack(std::span<const RECT> screenCutouts, const RECT& surfaceBounds)
{
    GenieCutoutPack pack;
    for (const RECT& r : screenCutouts) {
        if (pack.count >= static_cast<int>(kMaxGenieCutouts))
            break;
        RECT ix{};
        if (!IntersectRect(&ix, &r, &surfaceBounds) || IsRectEmpty(&ix))
            continue;
        pack.rects[static_cast<size_t>(pack.count++)] = {static_cast<float>(ix.left - surfaceBounds.left), static_cast<float>(ix.top - surfaceBounds.top),
                                                         static_cast<float>(ix.right - surfaceBounds.left), static_cast<float>(ix.bottom - surfaceBounds.top)};
    }
    return pack;
}

struct GenieSceneSnapshot {
    uint64_t seq = 0;
    uint64_t epoch = 0;
    HWND overlayHwnd = nullptr;
    RECT overlayBounds{};
    std::vector<RECT> cutoutRects;
    std::vector<GenieFlightDraw> flights;
    // With no flights: pictures a flight is about to use (the window under the pointer near its caption
    // buttons). Their textures and the overlay's swap chain are made ready, nothing is drawn, so a minimize
    // from the window's own button costs one draw and one present.
    std::vector<GenieFlightDraw> primes;
    // The layer is over the bars (a window pouring into its icon, as macOS draws the genie over the Dock): the
    // flights' icons are drawn again over their pictures. Under them (one coming out), the bar's own are in front.
    bool overBars = false;
};

// An app's icon where the bar last drew it (screen px): where the picture of a window going into it or
// coming out of it ends. The icon stays in front and the window passes behind it, as the Dock's icon does on
// macOS: drawn again over the picture while the layer is over the bar (overBars), the bar's own under it.
struct GenieIconDraw {
    float left = 0.0f, top = 0.0f, right = 0.0f, bottom = 0.0f;
    std::shared_ptr<const IconImage> image;
    uint64_t imageId = 0;
    float opacity = 1.0f;
    bool operator==(const GenieIconDraw& o) const
    {
        return left == o.left && top == o.top && right == o.right && bottom == o.bottom && imageId == o.imageId && opacity == o.opacity;
    }
};

// The icon a flight goes into or comes out of: the one nearest the icon rect it was launched at (the icon
// has risen a little since, or bounced), no further than an icon's size from it. -1: none on this bar.
inline int GenieIconFor(const RECT& toRect, std::span<const GenieIconDraw> icons)
{
    const float cx = 0.5f * static_cast<float>(toRect.left + toRect.right), cy = 0.5f * static_cast<float>(toRect.top + toRect.bottom);
    const float reach = static_cast<float>(std::max(toRect.right - toRect.left, toRect.bottom - toRect.top));
    int best = -1;
    float bestD = reach * reach;
    for (size_t i = 0; i < icons.size(); ++i) {
        const GenieIconDraw& icon = icons[i];
        if (!icon.image || icon.image->Empty() || icon.right <= icon.left || icon.bottom <= icon.top || icon.opacity <= 0.002f)
            continue;
        const float dx = 0.5f * (icon.left + icon.right) - cx, dy = 0.5f * (icon.top + icon.bottom) - cy;
        if (const float d = dx * dx + dy * dy; d <= bestD) {
            bestD = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

constexpr UINT WM_GENIE_FRAME_PRESENTED = WM_APP + 0x44;
constexpr UINT WM_GENIE_DEVICE_LOST = WM_APP + 0x45;

// Host interface implemented by the primary Bar to receive Genie scenes on the UI thread.
class GenieHost {
public:
    GenieHost() = default;
    virtual ~GenieHost() = default;
    GenieHost(const GenieHost&) = delete;
    GenieHost& operator=(const GenieHost&) = delete;
    GenieHost(GenieHost&&) = delete;
    GenieHost& operator=(GenieHost&&) = delete;
    virtual void SetGenieOverlay(HWND hwnd, uint64_t epoch) = 0;
    // The layer goes over the bars (true) or under them: out of their glass's backdrop over them, in it under.
    virtual void SetGenieOverBars(bool over) = 0;
    virtual void SubmitGenieFlights(GenieSceneSnapshot scene) = 0;
    virtual void ClearGenieFlights() = 0;
};

struct GenieFlightEval {
    float meshT = 0.0f;
    float opacity = 0.0f;
    bool animating = false;
    bool pourFinished = false;
};

inline GenieFlightEval EvaluateGenieFlightAt(const GenieFlightDraw& f, double nowMs)
{
    const double flightMs = std::max(1.0, f.flightMs);
    const double dissolveMs = std::max(1.0, f.dissolveMs);
    switch (f.phase) {
    case GenieFlightPhase::CoverWait: return {0.0f, 1.0f, false, false};
    case GenieFlightPhase::Flying: {
        const double elapsed = std::max(0.0, nowMs - f.phaseStartMs);
        const float t = static_cast<float>(std::clamp(elapsed / flightMs, 0.0, 1.0));
        return {t, 1.0f - GenieSmoothStep(0.86f, 1.0f, t), elapsed < flightMs, false};
    }
    case GenieFlightPhase::PouringOut: {
        const double elapsed = std::max(0.0, nowMs - f.phaseStartMs);
        const float t = 1.0f - static_cast<float>(std::clamp(elapsed / flightMs, 0.0, 1.0));
        return {t, 1.0f - GenieSmoothStep(0.86f, 1.0f, t), elapsed < flightMs, elapsed >= flightMs};
    }
    case GenieFlightPhase::RestoreHolding: return {0.0f, 1.0f, false, false};
    case GenieFlightPhase::Dissolving: {
        const double elapsed = std::max(0.0, nowMs - f.phaseStartMs);
        const float alpha = 1.0f - GenieSmoothStep(0.0f, static_cast<float>(dissolveMs), static_cast<float>(elapsed));
        return {0.0f, alpha, elapsed < dissolveMs, false};
    }
    case GenieFlightPhase::Completed: return {0.0f, 0.0f, false, false};
    }
    return {};
}

struct GeniePresentedFlags {
    bool notify = false;
    bool firstFrame = false;
    bool pourDone = false;
};

// Gates first-frame CoverReady notification on an actual draw call so failed uploads fall back to CoverTimeout.
inline GeniePresentedFlags EvaluateGenieFlightNotify(uint64_t flightId, bool drewFlight, bool pourFinished, std::unordered_set<uint64_t>& reportedFirstFrames,
                                                     std::unordered_set<uint64_t>& reportedPourDone)
{
    const bool firstFrame = drewFlight && reportedFirstFrames.insert(flightId).second;
    const bool pourDone = pourFinished && reportedPourDone.insert(flightId).second;
    return {firstFrame || pourDone, firstFrame, pourDone};
}

class GenieRenderer {
public:
    static constexpr double kIdleReleaseMs = 4000.0;

    enum class RenderStatus { Ok, DeviceLost };
    struct RenderResult {
        RenderStatus status = RenderStatus::Ok;
        bool active = false;
    };
    using FrameNotifyFn = std::function<void(uint64_t flightId, double nowMs, bool pourFinished)>;

    explicit GenieRenderer(Gpu gpu);
    ~GenieRenderer();
    GenieRenderer(const GenieRenderer&) = delete;
    GenieRenderer& operator=(const GenieRenderer&) = delete;

    // `icons`: the bar's app icons as it last drew them; a flight ends at its own (FlightTarget), drawn over its
    // picture when the layer is over the bars (scene.overBars).
    RenderResult Render(const GenieSceneSnapshot& scene, double nowMs, const FrameNotifyFn& onFramePresented, std::span<const RECT> extraCutouts = {},
                        std::span<const GenieIconDraw> icons = {});
    bool DrawIntoTarget(const GenieSceneSnapshot& scene, double nowMs, ID3D11RenderTargetView* targetRtv, const RECT& targetBounds, bool& deviceLost,
                        std::span<const RECT> cutouts = {}, std::span<const GenieIconDraw> icons = {});
    void ReleaseSurfaceResources();

private:
    struct CachedTexture {
        winrt::com_ptr<ID3D11Texture2D> texture;
        winrt::com_ptr<ID3D11ShaderResourceView> srv;
    };

    bool EnsurePipeline();
    bool EnsureIndexBuffer(int cols, int rows);
    bool EnsureVertexBuffer(size_t vertexCount);
    bool EnsureSurface(HWND overlayHwnd, int width, int height, bool& surfaceLost);
    ID3D11ShaderResourceView* LookupOrUploadTexture(uint64_t pictureId, const IconImage& image);
    RenderResult RenderIdle(const GenieSceneSnapshot& scene, double nowMs);
    RenderResult RenderPrime(const GenieSceneSnapshot& scene);
    void BindFramePipeline(ID3D11RenderTargetView* rtv, int width, int height, bool clearTarget);
    bool DrawFlight(const GenieFlightDraw& f, const GenieFlightEval& ev, const RECT& overlayBounds, const GenieCutoutPack& cutouts, bool& drewFlight,
                    bool& deviceLost, RECT* drawnBounds = nullptr, const RECT* toRect = nullptr);
    // Where flight `f` goes into its icon: the part of the icon that shows (GenieOpaqueBox), where the bar
    // draws it now (risen, bouncing, magnified); its launch rect when the bar has none. `iconAt`: its icon in
    // `icons`, -1 for none.
    RECT FlightTarget(const GenieFlightDraw& f, std::span<const GenieIconDraw> icons, int& iconAt);
    bool DrawIcon(const GenieIconDraw& icon, const RECT& overlayBounds, const GenieCutoutPack& cutouts, bool& deviceLost);
    bool DrawIcons(std::span<const GenieIconDraw> icons, const std::vector<bool>& iconOver, const RECT& overlayBounds, const GenieCutoutPack& cutouts,
                   bool& deviceLost);
    void PruneUnusedTextures(const GenieSceneSnapshot& scene, std::span<const GenieIconDraw> icons = {});
    void PruneFlightTracking(const GenieSceneSnapshot& scene);
    bool IsDeviceRemoved(HRESULT hr) const;

    Gpu gpu_;
    bool pipelineReady_ = false;
    bool canAutoGenMips_ = false;

    winrt::com_ptr<ID3D11VertexShader> vs_;
    winrt::com_ptr<ID3D11PixelShader> ps_;
    winrt::com_ptr<ID3D11InputLayout> inputLayout_;
    winrt::com_ptr<ID3D11Buffer> cb_;
    winrt::com_ptr<ID3D11SamplerState> sampler_;
    winrt::com_ptr<ID3D11BlendState> blend_;
    winrt::com_ptr<ID3D11RasterizerState> rasterizer_;
    winrt::com_ptr<ID3D11Buffer> vb_;
    winrt::com_ptr<ID3D11Buffer> ib_;
    size_t vbCapacity_ = 0;
    int ibCols_ = 0;
    int ibRows_ = 0;
    UINT ibIndexCount_ = 0;

    HWND overlayHwnd_ = nullptr;
    int swapW_ = 0;
    int swapH_ = 0;
    winrt::com_ptr<IDCompositionDevice> dcomp_;
    winrt::com_ptr<IDCompositionTarget> target_;
    winrt::com_ptr<IDCompositionVisual> visual_;
    winrt::com_ptr<IDXGISwapChain1> swap_;
    winrt::com_ptr<ID3D11RenderTargetView> rtv_;

    std::unordered_map<uint64_t, CachedTexture> textures_;
    std::unordered_map<uint64_t, GenieIconBox> iconBoxes_; // by icon imageId
    std::unordered_set<uint64_t> reportedFirstFrames_;
    std::unordered_set<uint64_t> reportedPourDone_;

    uint64_t presentedSeq_ = 0;
    GenieCutoutPack presentedCutouts_;
    std::vector<GenieIconDraw> presentedIcons_; // the flights' icons in the frame on screen
    bool hasPresentedNonEmpty_ = false;
    double idleSinceMs_ = 0.0;
};

} // namespace atrium
