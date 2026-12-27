#include "ui/draw_device.h"

#include "clock.h"
#include "log.h"
#include "performance.h"
#include "render/continuous_corners.h"
#include "render/gpu.h"
#include "ui/popup_theme.h"

#include <algorithm>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

namespace wuyou {

namespace {

constexpr size_t kRoomMost = 384ULL << 20, kRoomShared = 96ULL << 20; // of the card's own memory; of the PC's
constexpr UINT kIdleMs = 1500;

// UI thread.
std::shared_ptr<DrawDevice> g_kept;
std::weak_ptr<DrawDevice> g_last;
GpuTrust g_trust;
bool g_processor = false, g_keep = false;

// The pictures on the card, by their px in memory.
struct Shelf {
    struct Item {
        std::weak_ptr<const std::vector<uint8_t>> pixels;
        winrt::com_ptr<ID3D11Texture2D> texture;
        size_t bytes = 0;
        uint64_t used = 0;
    };
    std::mutex lock;
    winrt::com_ptr<ID3D11Device> device;
    std::map<const void*, Item> items;
    size_t bytes = 0, room = 0;
    uint64_t uses = 0;

    void Empty(winrt::com_ptr<ID3D11Device> next, size_t space)
    {
        std::lock_guard g(lock);
        items.clear();
        bytes = 0;
        room = space;
        device = std::move(next);
    }
    bool Has(const void* pixels) const // (another picture may lie where one was that is gone)
    {
        const auto it = items.find(pixels);
        return it != items.end() && !it->second.pixels.expired();
    }
    size_t Room() const { return Lean() ? std::min(room, kRoomShared) : room; }
    void Prune(size_t coming)
    {
        std::erase_if(items, [this](const auto& kv) {
            const bool gone = kv.second.pixels.expired();
            if (gone)
                bytes -= kv.second.bytes;
            return gone;
        });
        while (!items.empty() && bytes + coming > Room()) {
            const auto oldest = std::ranges::min_element(items, [](const auto& a, const auto& b) { return a.second.used < b.second.used; });
            bytes -= oldest->second.bytes;
            items.erase(oldest);
        }
    }
};

Shelf& Pictures()
{
    static Shelf shelf;
    return shelf;
}

} // namespace

DrawDevice::~DrawDevice()
{
    if (cookie_)
        if (const auto device = d3d.try_as<ID3D11Device4>())
            device->UnregisterDeviceRemoved(cookie_);
    if (wait_) {
        SetThreadpoolWait(wait_, nullptr, nullptr);
        WaitForThreadpoolWaitCallbacks(wait_, TRUE);
        CloseThreadpoolWait(wait_);
    }
    if (removed_)
        CloseHandle(removed_);
    if (d2d)
        ForgetContinuousMaskDomain(d2d.as<IUnknown>().get());
}

bool DrawDevice::Complete()
{
    const auto dxgiDevice = d3d.try_as<IDXGIDevice>();
    winrt::com_ptr<IDXGIAdapter> adapter;
    if (!dxgiDevice || FAILED(dxgiDevice->GetAdapter(adapter.put())) || !adapter || FAILED(adapter->GetParent(IID_PPV_ARGS(dxgi.put()))) || !dxgi)
        return false;
    // Its frames are small and due now; what an app draws as it comes up in a large size can wait for them a moment.
    dxgiDevice->SetGPUThreadPriority(3); // (as it is, where the driver does not allow it)
    D2D1_FACTORY_OPTIONS fo{};
    return SUCCEEDED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &fo, d2dFactory.put_void())) && d2dFactory &&
           SUCCEEDED(d2dFactory->CreateDevice(dxgiDevice.get(), d2d.put())) && d2d &&
           SUCCEEDED(DCompositionCreateDevice(dxgiDevice.get(), IID_PPV_ARGS(dcomp.put()))) && dcomp;
}

// A card can go while nothing is being drawn (its driver is updated, or started anew): a surface that stands still would
// stay empty. Each draws a frame then, and finds out.
void CALLBACK DrawDevice::Removed(PTP_CALLBACK_INSTANCE, void* context, PTP_WAIT, TP_WAIT_RESULT)
{
    EnumThreadWindows(
        static_cast<const DrawDevice*>(context)->thread_,
        [](HWND h, LPARAM) -> BOOL {
            wchar_t name[32]{};
            if (GetClassNameW(h, name, int(std::size(name))) && std::wstring_view(name) == kSurfaceClass)
                PostMessageW(h, WM_SURFACE_FRAME, 0, 0);
            return TRUE;
        },
        0);
}

void DrawDevice::Watch()
{
    const auto device = d3d.try_as<ID3D11Device4>();
    if (!device)
        return;
    thread_ = GetCurrentThreadId();
    removed_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    wait_ = removed_ ? CreateThreadpoolWait(&DrawDevice::Removed, this, nullptr) : nullptr;
    if (!wait_ || FAILED(device->RegisterDeviceRemovedEvent(removed_, &cookie_)))
        return;
    SetThreadpoolWait(wait_, removed_, nullptr);
}

std::shared_ptr<DrawDevice> DrawDevice::Get()
{
    if (auto s = g_last.lock(); s && !s->lost_)
        return s;
    if (!g_processor) {
        const double from = ClockMs();
        auto s = std::make_shared<DrawDevice>();
        size_t room = kRoomShared;
        try {
            const Gpu gpu = Gpu::ForMonitor(MonitorFromPoint(POINT{}, MONITOR_DEFAULTTOPRIMARY));
            s->d3d = gpu.device;
            winrt::com_ptr<IDXGIAdapter> adapter;
            DXGI_ADAPTER_DESC about{};
            if (SUCCEEDED(gpu.device.as<IDXGIDevice>()->GetAdapter(adapter.put())) && SUCCEEDED(adapter->GetDesc(&about)))
                room = std::clamp<size_t>(about.DedicatedVideoMemory / 8, kRoomShared, kRoomMost);
        } catch (const winrt::hresult_error& e) {
            Log(L"surface: no graphics card to draw with (0x%08X)", unsigned(e.code().value));
        }
        if (s->d3d && s->Complete()) {
            s->hardware = true;
            s->Watch();
            Pictures().Empty(s->d3d, room);
            Log(L"surface: drawn by the graphics card (ready in %.0f ms, %zu MB for pictures)", ClockMs() - from, room >> 20);
            g_last = s;
            if (g_keep)
                g_kept = s;
            return s;
        }
        g_processor = true;
    }
    auto s = std::make_shared<DrawDevice>();
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, ARRAYSIZE(levels), D3D11_SDK_VERSION,
                                 s->d3d.put(), nullptr, nullptr)) ||
        !s->Complete()) {
        Log(L"surface: device setup failed");
        return nullptr;
    }
    Log(L"surface: drawn by the processor");
    g_last = s; // not kept: it goes with the last surface that uses it
    return s;
}

void DrawDevice::Keep(bool on)
{
    g_keep = on;
    g_kept = on ? g_last.lock() : nullptr;
    if (g_kept && !g_kept->hardware)
        g_kept = nullptr;
    if (!on)
        Pictures().Empty(nullptr, 0);
}

void DrawDevice::Lose()
{
    if (std::exchange(lost_, true) || !hardware)
        return;
    const HRESULT why = d3d->GetDeviceRemovedReason();
    g_processor = g_trust.Lost(ClockMs());
    Log(L"surface: the graphics card was lost (0x%08X)%s", unsigned(why), g_processor ? L", the processor draws from now on" : L"");
    g_kept = nullptr;
    Pictures().Empty(nullptr, 0);
}

void DrawDevice::Idle()
{
    if (!hardware)
        return;
    winrt::com_ptr<ID3D11DeviceContext> context;
    d3d->GetImmediateContext(context.put());
    d2d->ClearResources(kIdleMs);
    {
        Shelf& shelf = Pictures();
        std::lock_guard g(shelf.lock);
        shelf.Prune(0);
    }
    context->Flush(); // what was let go of goes only then
    if (const auto device = Lean() ? d3d.try_as<IDXGIDevice3>() : nullptr)
        device->Trim(); // and what the driver keeps for itself
}

size_t DrawDevice::CardMb()
{
    const auto s = g_last.lock();
    winrt::com_ptr<IDXGIAdapter> adapter;
    if (!s || !s->hardware || FAILED(s->d3d.as<IDXGIDevice>()->GetAdapter(adapter.put())))
        return 0;
    const auto from = adapter.try_as<IDXGIAdapter3>();
    DXGI_QUERY_VIDEO_MEMORY_INFO is{};
    return from && SUCCEEDED(from->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &is)) ? size_t(is.CurrentUsage >> 20) : 0;
}

void DrawDevice::Put(const IconImage& image)
{
    Shelf& shelf = Pictures();
    const size_t bytes = size_t(std::max(image.width, 0)) * size_t(std::max(image.height, 0)) * 4;
    winrt::com_ptr<ID3D11Device> device;
    {
        std::lock_guard g(shelf.lock);
        if (!shelf.device || !bytes || image.ByteSize() < bytes || bytes > shelf.Room() / 2 || shelf.Has(image.pixels.get()))
            return;
        device = shelf.device;
    }
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = UINT(image.width);
    desc.Height = UINT(image.height);
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA data{image.Data(), UINT(image.width) * 4, 0};
    winrt::com_ptr<ID3D11Texture2D> texture;
    if (FAILED(device->CreateTexture2D(&desc, &data, texture.put())))
        return;
    std::lock_guard g(shelf.lock);
    if (shelf.device != device)
        return; // lost meanwhile
    shelf.Prune(bytes);
    if (shelf.items.try_emplace(image.pixels.get(), Shelf::Item{image.pixels, std::move(texture), bytes, ++shelf.uses}).second)
        shelf.bytes += bytes;
}

winrt::com_ptr<ID2D1Bitmap> DrawDevice::Find(const IconImage& image, ID2D1DeviceContext* context)
{
    winrt::com_ptr<ID3D11Texture2D> texture;
    {
        Shelf& shelf = Pictures();
        std::lock_guard g(shelf.lock);
        if (!shelf.Has(image.pixels.get()))
            return nullptr;
        const auto it = shelf.items.find(image.pixels.get());
        it->second.used = ++shelf.uses;
        texture = it->second.texture;
    }
    winrt::com_ptr<ID2D1Bitmap1> bitmap;
    const D2D1_BITMAP_PROPERTIES1 bp =
        D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (FAILED(context->CreateBitmapFromDxgiSurface(texture.as<IDXGISurface>().get(), &bp, bitmap.put())))
        return nullptr; // (a surface still on an earlier device)
    return bitmap.as<ID2D1Bitmap>();
}

} // namespace wuyou
