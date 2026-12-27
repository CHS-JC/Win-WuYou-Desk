#include "ui/live_window.h"

#include "clock.h"
#include "log.h"
#include "performance.h"
#include "render/capture_origin.h"

#include <d3d11_4.h>
#include <dwmapi.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Graphics.DirectX.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <optional>
#include <utility>

namespace wgc = winrt::Windows::Graphics::Capture;
namespace wgd = winrt::Windows::Graphics::DirectX;

namespace wuyou {

namespace {

constexpr int kBuffers = 4; // one drawn, one drawn last, one ready, one Windows draws in
constexpr LONG kSparePx = 48;

// Known once for this PC: it can capture a window, and without a coloured border round it.
bool CanCapture()
{
    static const bool can = [] {
        try {
            const bool there = wgc::GraphicsCaptureSession::IsSupported() && winrt::Windows::Foundation::Metadata::ApiInformation::IsPropertyPresent(
                                                                                 L"Windows.Graphics.Capture.GraphicsCaptureSession", L"IsBorderRequired");
            if (!there) {
                Log(L"live: this Windows gives no live pictures of windows without a border");
                return false;
            }
            // Asked once, as Windows wants it; an app that is not from the Store is given it without a question.
            wgc::GraphicsCaptureAccess::RequestAccessAsync(wgc::GraphicsCaptureAccessKind::Borderless).wait_for(std::chrono::seconds(2));
            return true;
        } catch (const winrt::hresult_error& e) {
            Log(L"live: no live pictures of windows (0x%08X)", static_cast<unsigned>(e.code()));
            return false;
        }
    }();
    return can;
}

template<class F> void Quietly(F&& f)
{
    try {
        f();
    } catch (const winrt::hresult_error&) {
    }
}

} // namespace

struct LiveWindow::Core {
    HWND window = nullptr;
    SIZE most{};
    std::shared_ptr<DrawDevice> device; // its textures are on it
    std::atomic<State> state{State::Starting};
    CaptureOf origin = CaptureOf::Frame;
    double asked = 0;
    wgc::Direct3D11CaptureFramePool pool{nullptr};
    wgc::GraphicsCaptureSession session{nullptr};
    // UI thread, once it runs.
    wgc::Direct3D11CaptureFrame now{nullptr}, before{nullptr};
    winrt::com_ptr<ID3D11Texture2D> texture;
    std::array<std::pair<ID3D11Texture2D*, winrt::com_ptr<ID2D1Bitmap1>>, kBuffers + 1> bitmaps{};
    size_t next = 0;
    std::array<winrt::com_ptr<ID3D11Texture2D>, 3> copies; // where Windows' own textures cannot be drawn
    size_t copy = 0;
    winrt::com_ptr<ID3D11Texture2D> lines; // what Look asked for: StageLines::kLines of them
    LONG linesWide = 0;
    SIZE size{}, looked{};              // of the frame taken last; of the one looked at
    unsigned taken = 0, asking = 0, answered = 0; // Frame::nth; asking: 0 while nothing is asked
    bool first = true;
    winrt::com_ptr<ID3D11Texture2D> kept; // Keep
    SIZE keptRoom{}, keeps{};

    void Start();
    void Close();
    winrt::com_ptr<ID3D11Texture2D> Drawable(const winrt::com_ptr<ID3D11Texture2D>& of);
    ID2D1Bitmap1* Bitmap(ID2D1DeviceContext* context, const winrt::com_ptr<ID3D11Texture2D>& of);
};

void LiveWindow::Core::Start()
{
    try {
        if (!CanCapture()) {
            state = State::Failed;
            return;
        }
        const auto interop = winrt::get_activation_factory<wgc::GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
        wgc::GraphicsCaptureItem item{nullptr};
        winrt::check_hresult(interop->CreateForWindow(window, winrt::guid_of<wgc::GraphicsCaptureItem>(), winrt::put_abi(item)));
        const auto shown = item.Size();
        RECT whole{}, frame{};
        if (!GetWindowRect(window, &whole) || FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))))
            winrt::throw_hresult(E_FAIL);
        origin = CaptureOrigin(SIZE{shown.Width, shown.Height}, whole, frame);
        const auto dxgi = device->d3d.as<IDXGIDevice>();
        winrt::com_ptr<IInspectable> inspectable;
        winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(dxgi.get(), inspectable.put()));
        const winrt::Windows::Graphics::SizeInt32 room{std::max(LONG(shown.Width), most.cx) + kSparePx, std::max(LONG(shown.Height), most.cy) + kSparePx};
        pool = wgc::Direct3D11CaptureFramePool::CreateFreeThreaded(inspectable.as<wgd::Direct3D11::IDirect3DDevice>(),
                                                                   wgd::DirectXPixelFormat::B8G8R8A8UIntNormalized, kBuffers, room);
        session = pool.CreateCaptureSession(item);
        session.IsBorderRequired(false); // refused: no live picture, rather than one with a border
        session.IsCursorCaptureEnabled(false);
        if (const auto newer = session.try_as<wgc::IGraphicsCaptureSession5>()) // else 60 a second
            Quietly([&] { newer.MinUpdateInterval(std::chrono::milliseconds(Lean() ? 14 : 1)); });
        session.StartCapture();
        state.store(State::Runs, std::memory_order_release);
    } catch (const winrt::hresult_error& e) {
        Log(L"live: no live picture of %p (0x%08X)", window, static_cast<unsigned>(e.code()));
        Close();
        state = State::Failed;
    }
}

void LiveWindow::Core::Close()
{
    for (auto* frame : {&now, &before})
        if (*frame)
            Quietly([&] { std::exchange(*frame, nullptr).Close(); });
    if (session)
        Quietly([&] { std::exchange(session, nullptr).Close(); });
    if (pool)
        Quietly([&] { std::exchange(pool, nullptr).Close(); });
}

winrt::com_ptr<ID3D11Texture2D> LiveWindow::Core::Drawable(const winrt::com_ptr<ID3D11Texture2D>& of)
{
    D3D11_TEXTURE2D_DESC desc{};
    of->GetDesc(&desc);
    if (desc.BindFlags & D3D11_BIND_SHADER_RESOURCE)
        return of;
    auto& own = copies[copy];
    copy = (copy + 1) % copies.size();
    if (!own) {
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags = desc.CPUAccessFlags = 0;
        desc.Usage = D3D11_USAGE_DEFAULT;
        winrt::check_hresult(device->d3d->CreateTexture2D(&desc, nullptr, own.put()));
    }
    winrt::com_ptr<ID3D11DeviceContext> context;
    device->d3d->GetImmediateContext(context.put());
    context->CopyResource(own.get(), of.get());
    return own;
}

ID2D1Bitmap1* LiveWindow::Core::Bitmap(ID2D1DeviceContext* context, const winrt::com_ptr<ID3D11Texture2D>& of)
{
    for (auto& [have, bitmap] : bitmaps)
        if (have == of.get() && bitmap)
            return bitmap.get();
    const auto surface = of.try_as<IDXGISurface>();
    winrt::com_ptr<ID2D1Bitmap1> made;
    const D2D1_BITMAP_PROPERTIES1 as =
        D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (const HRESULT hr = surface ? context->CreateBitmapFromDxgiSurface(surface.get(), &as, made.put()) : E_NOINTERFACE; FAILED(hr)) {
        Log(L"live: a frame of %p cannot be drawn (0x%08X)", window, static_cast<unsigned>(hr));
        return nullptr;
    }
    auto& slot = bitmaps[next];
    next = (next + 1) % bitmaps.size();
    slot = {of.get(), std::move(made)}; // (the bitmap holds the texture: no other gets its address meanwhile)
    return slot.second.get();
}

LiveWindow::LiveWindow(Key, std::shared_ptr<Core> core, LiveWindows* owner) : core_(std::move(core)), owner_(owner) {}

LiveWindow::~LiveWindow()
{
    core_->lines = core_->kept = nullptr;
    core_->texture = nullptr;
    owner_->Do([core = std::move(core_)] {
        core->bitmaps = {};
        core->copies = {};
        core->Close();
    });
}

LiveWindow::State LiveWindow::Now() const { return core_->state.load(std::memory_order_acquire); }

int LiveWindow::Origin() const { return int(core_->origin); }

bool LiveWindow::Next(ID2D1DeviceContext* context, double blindFrom, double blindTo, Frame& frame)
{
    if (Now() != State::Runs)
        return false;
    try {
        wgc::Direct3D11CaptureFrame newest{nullptr};
        double at = 0;
        while (auto f = core_->pool.TryGetNextFrame()) {
            const double made = double(f.SystemRelativeTime().count()) / 10'000; // the same clock as ours
            if (made >= blindFrom && made <= blindTo) {
                f.Close();
                continue;
            }
            if (newest)
                newest.Close();
            newest = std::move(f);
            at = made;
        }
        if (!newest)
            return false;
        winrt::com_ptr<ID3D11Texture2D> texture;
        winrt::check_hresult(newest.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>()->GetInterface(
            winrt::guid_of<ID3D11Texture2D>(), texture.put_void()));
        texture = core_->Drawable(texture);
        ID2D1Bitmap1* const bitmap = core_->Bitmap(context, texture);
        const auto size = newest.ContentSize();
        if (!bitmap || size.Width <= 0 || size.Height <= 0) {
            newest.Close();
            core_->state = bitmap ? State::Runs : State::Failed;
            return false;
        }
        const D2D1_SIZE_U room = bitmap->GetPixelSize();
        frame.bitmap.copy_from(bitmap);
        frame.size = SIZE{std::min(LONG(size.Width), LONG(room.width)), std::min(LONG(size.Height), LONG(room.height))};
        frame.at = at;
        frame.nth = ++core_->taken;
        if (std::exchange(core_->first, false))
            Log(L"live: %p's first frame %.0f ms after it was asked for, %ldx%ld", core_->window, ClockMs() - core_->asked, frame.size.cx, frame.size.cy);
        if (core_->before)
            core_->before.Close(); // drawn two frames ago
        core_->before = std::exchange(core_->now, std::move(newest));
        core_->texture = std::move(texture);
        core_->size = frame.size;
        return true;
    } catch (const winrt::hresult_error& e) {
        Log(L"live: %p's frames ended (0x%08X)", core_->window, static_cast<unsigned>(e.code()));
        core_->state = State::Failed;
        return false;
    }
}

void LiveWindow::Back()
{
    Core& c = *core_;
    if (!c.before)
        return;
    if (c.now)
        Quietly([&] { std::exchange(c.now, nullptr).Close(); });
    c.now = std::exchange(c.before, nullptr);
    if (c.copies[0])
        c.copy = (c.copy + c.copies.size() - 1) % c.copies.size(); // its own is drawn over, not the other's
}

void LiveWindow::Room(SIZE size)
{
    Core& c = *core_;
    if (size.cx <= 0 || size.cy <= 0 || (c.kept && c.keptRoom.cx == size.cx && c.keptRoom.cy == size.cy))
        return;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = UINT(size.cx);
    desc.Height = UINT(size.cy);
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    c.kept = nullptr;
    if (SUCCEEDED(c.device->d3d->CreateTexture2D(&desc, nullptr, c.kept.put())))
        c.keptRoom = size;
}

bool LiveWindow::Keep(POINT from, SIZE size)
{
    Core& c = *core_;
    if (!c.texture || from.x < 0 || from.y < 0 || from.x + size.cx > c.size.cx || from.y + size.cy > c.size.cy)
        return false;
    Room(size);
    if (!c.kept)
        return false;
    winrt::com_ptr<ID3D11DeviceContext> context;
    c.device->d3d->GetImmediateContext(context.put());
    const D3D11_BOX box{UINT(from.x), UINT(from.y), 0, UINT(from.x + size.cx), UINT(from.y + size.cy), 1};
    context->CopySubresourceRegion(c.kept.get(), 0, 0, 0, 0, c.texture.get(), 0, &box);
    context->Flush();
    c.keeps = size;
    return true;
}

std::optional<LiveWindow::Copy> LiveWindow::Kept()
{
    Core& c = *core_;
    if (!c.kept || c.keeps.cx <= 0)
        return std::nullopt;
    winrt::com_ptr<ID3D11DeviceContext> context;
    c.device->d3d->GetImmediateContext(context.put());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(c.kept.get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped)))
        return std::nullopt;
    c.keptRoom = {}; // it stays mapped, and is let go as it is once it was read
    return Copy{std::exchange(c.kept, nullptr), static_cast<const uint8_t*>(mapped.pData), int(mapped.RowPitch), std::exchange(c.keeps, SIZE{})};
}

std::optional<LiveWindow::Seen> LiveWindow::Look(bool ask)
{
    Core& c = *core_;
    if (!c.texture)
        return std::nullopt;
    winrt::com_ptr<ID3D11DeviceContext> context;
    c.device->d3d->GetImmediateContext(context.put());
    std::optional<Seen> seen;
    if (c.asking != 0) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        const HRESULT hr = context->Map(c.lines.get(), 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mapped);
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING)
            return std::nullopt;
        seen = Seen{{}, std::exchange(c.asking, 0)};
        c.answered = seen->nth;
        if (SUCCEEDED(hr)) {
            for (int i = 0; i < StageLines::kLines; ++i)
                seen->lines.Add(static_cast<const uint8_t*>(mapped.pData) + size_t(i) * mapped.RowPitch, int(c.looked.cx),
                                StageLines::At(i, int(c.looked.cy)) >= int(c.looked.cy) / kStageEmptyTop);
            context->Unmap(c.lines.get(), 0);
        }
    }
    if (!ask || c.taken == c.answered)
        return seen;
    D3D11_TEXTURE2D_DESC desc{};
    c.texture->GetDesc(&desc);
    if (!c.lines || c.linesWide != LONG(desc.Width)) {
        c.lines = nullptr;
        c.linesWide = LONG(desc.Width);
        desc.Height = StageLines::kLines;
        desc.MipLevels = desc.ArraySize = 1;
        desc.SampleDesc = {1, 0};
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = desc.MiscFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(c.device->d3d->CreateTexture2D(&desc, nullptr, c.lines.put()))) {
            c.answered = c.taken;
            return Seen{{}, c.taken}; // (not known, and nothing says it is empty)
        }
    }
    for (int i = 0; i < StageLines::kLines; ++i) {
        const UINT y = UINT(StageLines::At(i, int(c.size.cy)));
        const D3D11_BOX box{0, y, 0, UINT(c.size.cx), y + 1, 1};
        context->CopySubresourceRegion(c.lines.get(), 0, 0, UINT(i), 0, c.texture.get(), 0, &box);
    }
    context->Flush();
    c.asking = c.taken;
    c.looked = c.size;
    return seen;
}

LiveWindows::~LiveWindows()
{
    {
        const std::lock_guard l(lock_);
        stop_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable())
        thread_.join();
}

std::shared_ptr<LiveWindow> LiveWindows::Open(HWND window, SIZE most, const std::shared_ptr<DrawDevice>& device)
{
    if (!device || !device->hardware || most.cx <= 0 || most.cy <= 0 || most.cx > 16'000 || most.cy > 16'000)
        return nullptr;
    auto core = std::make_shared<LiveWindow::Core>();
    core->window = window;
    core->most = most;
    core->device = device;
    core->asked = ClockMs();
    Do([core] { core->Start(); });
    return std::make_shared<LiveWindow>(LiveWindow::Key{}, std::move(core), this);
}

void LiveWindows::Do(std::function<void()> work)
{
    {
        const std::lock_guard l(lock_);
        work_.push_back(std::move(work));
        if (!thread_.joinable())
            thread_ = std::thread([this] { Run(); });
    }
    wake_.notify_all();
}

void LiveWindows::Run()
{
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    for (std::unique_lock l(lock_);;) {
        wake_.wait(l, [this] { return stop_ || !work_.empty(); });
        std::vector<std::function<void()>> work = std::exchange(work_, {});
        if (work.empty())
            break; // (told to stop, all of it done)
        l.unlock();
        for (const auto& w : work)
            w();
        work.clear();
        l.lock();
    }
    winrt::uninit_apartment();
}

} // namespace wuyou
