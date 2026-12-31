#include "shell/window_border.h"

#include "clock.h"

#include <dwmapi.h>

#include <mutex>
#include <optional>
#include <unordered_map>

namespace wuyou {

namespace {

constexpr LONG_PTR kStyles = WS_CAPTION | WS_THICKFRAME;
constexpr size_t kMostKept = 64;

LONG SideOf(UINT dpi) { return GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi); }

RECT Usual(LONG_PTR style, UINT dpi, bool zoomed)
{
    if (!(style & WS_THICKFRAME))
        return RECT{};
    const LONG b = SideOf(dpi);
    return RECT{-b, zoomed ? -b : 0, b, b};
}

struct Kept {
    WindowBorder ordinary, zoomed;
};

std::mutex lock;
std::unordered_map<HWND, Kept> kept;

// As it is up now; none: it is not.
std::optional<RECT> Seen(HWND h)
{
    RECT window{}, frame{};
    if (!UpRect(h, window) || FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame))) || IsRectEmpty(&frame))
        return std::nullopt;
    const UINT dpi = GetDpiForWindow(h);
    const LONG_PTR style = GetWindowLongPtrW(h, GWL_STYLE) & kStyles;
    const bool zoomed = IsZoomed(h) != FALSE;
    std::lock_guard hold(lock);
    if (kept.size() >= kMostKept && !kept.contains(h))
        std::erase_if(kept, [](const auto& kv) { return !IsWindow(kv.first); });
    Kept& k = kept[h];
    return (zoomed ? k.zoomed : k.ordinary).Look(window, frame, dpi, style, 2 * SideOf(dpi), Usual(style, dpi, zoomed), ClockMs());
}

} // namespace

RECT WindowBorder::Look(const RECT& window, const RECT& frame, UINT dpi, LONG_PTR style, LONG most, const RECT& usual, double now)
{
    const RECT is{window.left - frame.left, window.top - frame.top, window.right - frame.right, window.bottom - frame.bottom};
    const bool likely = Likely(is, most);
    if (!EqualRect(&window, &window_) || !EqualRect(&frame, &frame_)) {
        window_ = window;
        frame_ = frame;
        since_ = now;
    } else if (likely && now - since_ >= kStillMs) {
        border_ = is;
        dpi_ = dpi;
        style_ = style;
    }
    return dpi_ && style_ == style ? Known(dpi, style, usual) : likely ? is : usual;
}

RECT WindowBorder::Known(UINT dpi, LONG_PTR style, const RECT& usual) const
{
    if (!dpi_ || style_ != style)
        return usual;
    const auto to = [&](LONG px) { return dpi == dpi_ ? px : LONG(MulDiv(px, int(dpi), int(dpi_))); };
    return RECT{to(border_.left), to(border_.top), to(border_.right), to(border_.bottom)};
}

bool UpRect(HWND h, RECT& rect) { return !IsIconic(h) && GetWindowRect(h, &rect) && !IconPlace(rect); }

bool UpFrame(HWND h, RECT& frame)
{
    RECT window{};
    if (!UpRect(h, window))
        return false;
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &frame, sizeof(frame)))) {
        frame = window;
    } else if (IconPlace(frame)) { // up, but DWM has it there still
        const RECT b = BorderOf(h);
        frame = RECT{window.left - b.left, window.top - b.top, window.right - b.right, window.bottom - b.bottom};
    }
    return true;
}

RECT BorderOf(HWND h)
{
    if (const auto seen = Seen(h))
        return *seen;
    return OrdinaryBorderOf(h);
}

RECT OrdinaryBorderOf(HWND h)
{
    if (!IsIconic(h) && !IsZoomed(h))
        if (const auto seen = Seen(h))
            return *seen;
    const UINT dpi = GetDpiForWindow(h);
    const LONG_PTR style = GetWindowLongPtrW(h, GWL_STYLE) & kStyles;
    const RECT usual = Usual(style, dpi, false);
    std::lock_guard hold(lock);
    const auto it = kept.find(h);
    return it != kept.end() ? it->second.ordinary.Known(dpi, style, usual) : usual;
}

void NoteBorder(HWND h) { Seen(h); }

} // namespace wuyou
