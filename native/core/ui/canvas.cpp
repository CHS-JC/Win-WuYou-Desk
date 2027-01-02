// Canvas: what a popup's paint callback draws with, in DIP, on its surface's device context.
#include "ui/surface.h"

#include "render/battery_glyph.h"
#include "render/callout_profile.h"
#include "render/continuous_corners.h"
#include "render/ime_glyph.h"
#include "render/round_stroke.h"
#include "render/ui_font.h"
#include "render/wifi_glyph.h"
#include "ui/draw_device.h"
#include "ui/quad_sampling.h"

#include <d2d1effects.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <string>

namespace wuyou {

namespace {

// Small text over glass is a step heavier: below 12.5 DIP a regular reads as a medium (D40).
DWRITE_FONT_WEIGHT GlassWeight(float size, DWRITE_FONT_WEIGHT w) { return size <= 12.5f && w <= DWRITE_FONT_WEIGHT_NORMAL ? DWRITE_FONT_WEIGHT_MEDIUM : w; }

D2D1_RECT_F TransformRect(D2D1_RECT_F r, const D2D1_MATRIX_3X2_F& m)
{
    auto pt = [&](float x, float y) -> D2D1_POINT_2F { return {x * m._11 + y * m._21 + m._31, x * m._12 + y * m._22 + m._32}; };
    const D2D1_POINT_2F c0 = pt(r.left, r.top), c1 = pt(r.right, r.top), c2 = pt(r.left, r.bottom), c3 = pt(r.right, r.bottom);
    return D2D1::RectF(std::min({c0.x, c1.x, c2.x, c3.x}), std::min({c0.y, c1.y, c2.y, c3.y}), std::max({c0.x, c1.x, c2.x, c3.x}),
                       std::max({c0.y, c1.y, c2.y, c3.y}));
}

} // namespace

D2D1_RECT_F Canvas::Px(D2D1_RECT_F r) const { return D2D1::RectF(r.left * scale, r.top * scale, r.right * scale, r.bottom * scale); }

ID2D1SolidColorBrush* Canvas::Brush(D2D1_COLOR_F c)
{
    c.a *= alpha_; // the fade of the enclosing groups
    if (!s_.brush_)
        d2d_->CreateSolidColorBrush(c, s_.brush_.put());
    else
        s_.brush_->SetColor(c);
    return s_.brush_.get();
}

void Canvas::Fill(D2D1_RECT_F r, float radius, D2D1_COLOR_F c)
{
    D2D1_COLOR_F unused;
    c = InkAt(r, c, unused);
    ID2D1SolidColorBrush* brush = Brush(c);
    if (!brush)
        return;
    if (radius > 0)
        FillContinuousRect(d2d_, Px(r), radius * scale, brush);
    else
        d2d_->FillRectangle(Px(r), brush);
}

void Canvas::Callout(D2D1_RECT_F body, float radius, float tipX, float halfWidth, float tailHeight, float tailInset, D2D1_COLOR_F color)
{
    if (tailHeight <= 0) {
        Fill(body, radius, color);
        return;
    }
    auto rect = Px(body);
    rect = D2D1::RectF(std::round(rect.left), std::round(rect.top), std::round(rect.right), std::round(rect.bottom));
    const float width = rect.right - rect.left, height = rect.bottom - rect.top;
    if (width <= 0 || height <= 0)
        return;
    const std::array<float, 7> key{
        width, height, radius * scale, std::round(tipX * scale) - rect.left, halfWidth * scale, tailHeight * scale, tailInset * scale};
    if (!s_.calloutMask_ || key != s_.calloutMaskKey_) {
        const UINT32 w = UINT32(std::ceil(width)), h = UINT32(std::ceil(height + key[5]));
        std::vector<BYTE> pixels(size_t(w) * h);
        for (UINT32 y = 0; y < h; ++y)
            for (UINT32 x = 0; x < w; ++x)
                pixels[size_t(y) * w + x] = BYTE(std::lround(
                    255 * std::clamp(0.5f - CalloutEdge(float(x) + 0.5f, float(y) + 0.5f, key[0], key[1], key[2], key[3], key[4], key[5], key[6]), 0.f, 1.f)));
        s_.calloutMask_ = nullptr;
        const auto properties = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96);
        if (FAILED(d2d_->CreateBitmap(D2D1::SizeU(w, h), pixels.data(), w, properties, s_.calloutMask_.put())))
            return;
        s_.calloutMaskKey_ = key;
    }
    ID2D1SolidColorBrush* brush = Brush(color);
    if (!brush)
        return;
    const auto antialias = d2d_->GetAntialiasMode();
    d2d_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
    const auto size = s_.calloutMask_->GetSize();
    d2d_->FillOpacityMask(s_.calloutMask_.get(), brush, D2D1_OPACITY_MASK_CONTENT_GRAPHICS,
                          D2D1::RectF(rect.left, rect.top, rect.left + size.width, rect.top + size.height), D2D1::RectF(0, 0, size.width, size.height));
    d2d_->SetAntialiasMode(antialias);
}

void Canvas::Stroke(D2D1_RECT_F r, float radius, D2D1_COLOR_F c, float width)
{
    D2D1_COLOR_F unused;
    c = InkAt(r, c, unused);
    ID2D1SolidColorBrush* brush = Brush(c);
    if (!brush)
        return;
    float h = width * scale / 2;
    D2D1_RECT_F p = Px(r);
    p = D2D1::RectF(p.left + h, p.top + h, p.right - h, p.bottom - h);
    StrokeContinuousRect(d2d_, p, std::max(0.f, radius * scale - h), brush, width * scale);
}

void Canvas::Line(float x0, float y0, float x1, float y1, D2D1_COLOR_F c, float width)
{
    D2D1_COLOR_F unused;
    c = InkAt(D2D1::RectF(std::min(x0, x1), std::min(y0, y1), std::max(x0, x1) + 1, std::max(y0, y1) + 1), c, unused);
    if (ID2D1SolidColorBrush* brush = Brush(c))
        d2d_->DrawLine(D2D1::Point2F(x0 * scale, y0 * scale), D2D1::Point2F(x1 * scale, y1 * scale), brush, width * scale);
}

void Canvas::Capsule(float x0, float y0, float x1, float y1, D2D1_COLOR_F c, float width)
{
    D2D1_COLOR_F unused;
    c = InkAt(D2D1::RectF(std::min(x0, x1), std::min(y0, y1), std::max(x0, x1) + 1, std::max(y0, y1) + 1), c, unused);
    if (ID2D1SolidColorBrush* brush = Brush(c))
        d2d_->DrawLine(D2D1::Point2F(x0 * scale, y0 * scale), D2D1::Point2F(x1 * scale, y1 * scale), brush, width * scale, RoundStroke(d2d_, &s_.roundStroke_));
}

void Canvas::Circle(float cx, float cy, float radius, D2D1_COLOR_F c)
{
    D2D1_COLOR_F unused;
    c = InkAt(D2D1::RectF(cx - radius, cy - radius, cx + radius, cy + radius), c, unused);
    if (ID2D1SolidColorBrush* brush = Brush(c))
        d2d_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx * scale, cy * scale), radius * scale, radius * scale), brush);
}

void Canvas::Gradient(D2D1_RECT_F r, float radius, D2D1_COLOR_F a, D2D1_COLOR_F b, bool vertical)
{
    a.a *= alpha_;
    b.a *= alpha_;
    const D2D1_RECT_F p = Px(r);
    D2D1_GRADIENT_STOP stops[] = {{0, a}, {1, b}};
    winrt::com_ptr<ID2D1GradientStopCollection> collection;
    winrt::com_ptr<ID2D1LinearGradientBrush> brush;
    if (FAILED(d2d_->CreateGradientStopCollection(stops, 2, collection.put())) ||
        FAILED(d2d_->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(p.left, p.top), vertical ? D2D1::Point2F(p.left, p.bottom) : D2D1::Point2F(p.right, p.top)),
            collection.get(), brush.put())))
        return;
    if (radius > 0)
        FillContinuousRect(d2d_, p, radius * scale, brush.get());
    else
        d2d_->FillRectangle(p, brush.get());
}

void Canvas::Crescent(float cx, float cy, float radius, float dx, float dy, float cut, D2D1_COLOR_F c)
{
    winrt::com_ptr<ID2D1Factory> f;
    d2d_->GetFactory(f.put());
    winrt::com_ptr<ID2D1EllipseGeometry> disc, bite;
    winrt::com_ptr<ID2D1PathGeometry> path;
    winrt::com_ptr<ID2D1GeometrySink> sink;
    if (FAILED(f->CreateEllipseGeometry(D2D1::Ellipse(D2D1::Point2F(cx * scale, cy * scale), radius * scale, radius * scale), disc.put())) ||
        FAILED(f->CreateEllipseGeometry(D2D1::Ellipse(D2D1::Point2F((cx + dx) * scale, (cy + dy) * scale), cut * scale, cut * scale), bite.put())) ||
        FAILED(f->CreatePathGeometry(path.put())) || FAILED(path->Open(sink.put())))
        return;
    disc->CombineWithGeometry(bite.get(), D2D1_COMBINE_MODE_EXCLUDE, nullptr, sink.get());
    if (FAILED(sink->Close()))
        return;
    if (ID2D1SolidColorBrush* brush = Brush(c))
        d2d_->FillGeometry(path.get(), brush);
}

void Canvas::Polygon(std::span<const D2D1_POINT_2F> points, D2D1_COLOR_F c, float round)
{
    if (points.size() < 3)
        return;
    D2D1_RECT_F bounds = D2D1::RectF(points[0].x, points[0].y, points[0].x, points[0].y);
    for (const auto& p : points.subspan(1)) {
        bounds.left = std::min(bounds.left, p.x);
        bounds.top = std::min(bounds.top, p.y);
        bounds.right = std::max(bounds.right, p.x);
        bounds.bottom = std::max(bounds.bottom, p.y);
    }
    D2D1_COLOR_F unused;
    c = InkAt(bounds, c, unused);
    winrt::com_ptr<ID2D1Factory> f;
    d2d_->GetFactory(f.put());
    winrt::com_ptr<ID2D1PathGeometry> path;
    winrt::com_ptr<ID2D1GeometrySink> sink;
    if (FAILED(f->CreatePathGeometry(path.put())) || FAILED(path->Open(sink.put())))
        return;
    sink->BeginFigure(D2D1::Point2F(points[0].x * scale, points[0].y * scale), D2D1_FIGURE_BEGIN_FILLED);
    for (const auto& p : points.subspan(1))
        sink->AddLine(D2D1::Point2F(p.x * scale, p.y * scale));
    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
    if (FAILED(sink->Close()))
        return;
    ID2D1SolidColorBrush* brush = Brush(c);
    if (!brush)
        return;
    d2d_->FillGeometry(path.get(), brush);
    if (round <= 0)
        return;
    // Round corners: the outline stroked as wide as the rounding, with round joins.
    winrt::com_ptr<ID2D1StrokeStyle> joins;
    const auto props = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    if (SUCCEEDED(f->CreateStrokeStyle(props, nullptr, 0, joins.put())))
        d2d_->DrawGeometry(path.get(), brush, 2 * round * scale, joins.get());
}

void Canvas::Arc(float cx, float cy, float radius, float a0, float a1, D2D1_COLOR_F c, float width)
{
    if (a1 - a0 < 0.5f)
        return;
    D2D1_COLOR_F unused;
    c = InkAt(D2D1::RectF(cx - radius, cy - radius, cx + radius, cy + radius), c, unused);
    winrt::com_ptr<ID2D1Factory> f;
    d2d_->GetFactory(f.put());
    winrt::com_ptr<ID2D1PathGeometry> g;
    winrt::com_ptr<ID2D1GeometrySink> sink;
    if (FAILED(f->CreatePathGeometry(g.put())) || FAILED(g->Open(sink.put())))
        return;
    const float k = std::numbers::pi_v<float> / 180.f, r = radius * scale;
    a1 = std::min(a1, a0 + 359.9f);
    sink->BeginFigure(D2D1::Point2F(cx * scale + r * std::cos(a0 * k), cy * scale + r * std::sin(a0 * k)), D2D1_FIGURE_BEGIN_HOLLOW);
    sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(cx * scale + r * std::cos(a1 * k), cy * scale + r * std::sin(a1 * k)), D2D1::SizeF(r, r), 0,
                                  D2D1_SWEEP_DIRECTION_CLOCKWISE, a1 - a0 > 180 ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
    sink->EndFigure(D2D1_FIGURE_END_OPEN);
    if (FAILED(sink->Close()))
        return;
    if (ID2D1SolidColorBrush* brush = Brush(c))
        d2d_->DrawGeometry(g.get(), brush, width * scale, RoundStroke(d2d_, &s_.roundStroke_));
}

IDWriteTextFormat* Canvas::Format(float px, DWRITE_FONT_WEIGHT w, bool glyph, int align, bool wrap)
{
    if (!s_.dwrite_)
        return nullptr;
    const auto key = std::make_tuple(int(std::lround(px * 8)), int(w), glyph, align, wrap);
    if (const auto it = s_.formats_.find(key); it != s_.formats_.end() && it->second)
        return it->second.get();
    winrt::com_ptr<IDWriteTextFormat> f;
    if (glyph)
        s_.dwrite_->CreateTextFormat(IconFontFamily(), nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, px, L"", f.put());
    else
        UiTextFormat(s_.dwrite_.get(), px, w, f.put());
    if (!f)
        return nullptr;
    f->SetTextAlignment(align == 1 ? DWRITE_TEXT_ALIGNMENT_CENTER : align == 2 ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
    f->SetParagraphAlignment(wrap ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    f->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    if (!glyph) {
        DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        winrt::com_ptr<IDWriteInlineObject> ellipsis;
        s_.dwrite_->CreateEllipsisTrimmingSign(f.get(), ellipsis.put());
        f->SetTrimming(&trim, ellipsis.get());
    }
    auto* raw = f.get();
    s_.formats_.emplace(key, std::move(f));
    return raw;
}

float Canvas::DarkAt(D2D1_RECT_F r) const
{
    if (ink.dark.empty())
        return inkDark;
    D2D1_MATRIX_3X2_F m;
    d2d_->GetTransform(&m);
    const D2D1_RECT_F p = TransformRect(Px(r), m);
    return ink.DarkAt(p.left, p.top, p.right, p.bottom, inkDark);
}

D2D1_COLOR_F Canvas::InkAt(D2D1_RECT_F r, D2D1_COLOR_F c, D2D1_COLOR_F& haloInk) const
{
    haloInk = theme.halo;
    if (ink.dark.empty())
        return c;
    // Only the theme's own ink and washes switch (accents and colours stay).
    auto same = [](const D2D1_COLOR_F& a, const D2D1_COLOR_F& b) {
        return std::fabs(a.r - b.r) < 0.01f && std::fabs(a.g - b.g) < 0.01f && std::fabs(a.b - b.b) < 0.01f;
    };
    // Opaque white (a slider's knob, text on an accent) is not ink: the
    // theme's inks are at most 0.96 opaque.
    if (c.a > 0.965f)
        return c;
    const bool sharedRgb = same(theme.text, theme.hover);
    const bool isText = same(c, theme.text) && (!sharedRgb || c.a >= 0.40f);
    const bool isWash = !isText && same(c, theme.hover);
    if (!isText && !isWash)
        return c;
    const D2D1_COLOR_F& from = isText ? theme.text : theme.hover;
    D2D1_MATRIX_3X2_F m;
    d2d_->GetTransform(&m); // groups move and scale what they draw
    const D2D1_RECT_F p = TransformRect(Px(inkArea_ ? *inkArea_ : r), m);
    float dark = ink.DarkAt(p.left, p.top, p.right, p.bottom, inkDark);
    if (std::fabs(dark - inkDark) < 0.002f)
        return c;
    Theme t = Theme::Mix(dark);
    haloInk = t.halo;
    const D2D1_COLOR_F& to = isText ? t.text : t.hover;
    return D2D1::ColorF(to.r, to.g, to.b, std::min(1.f, c.a * to.a / std::max(0.01f, from.a)));
}

IDWriteTextLayout* Canvas::Layout(const std::wstring& s, IDWriteTextFormat* f, float width, float height)
{
    // A format lives as long as its surface (formats_): its address names it. Sizes to a quarter px (a box that
    // moves by a fraction of one is laid out once).
    std::wstring key = std::to_wstring(reinterpret_cast<uintptr_t>(f)) + L'|' + std::to_wstring(std::lround(width * 4)) + L'|' +
                       std::to_wstring(std::lround(height * 4)) + L'|' + s;
    if (const auto it = s_.layouts_.find(key); it != s_.layouts_.end())
        return it->second.get();
    if (s_.layouts_.size() >= 256)
        s_.layouts_.clear(); // text that changes on every frame (a box that grows) is laid out each time, as before
    winrt::com_ptr<IDWriteTextLayout> layout;
    if (FAILED(UiTextLayout(s_.dwrite_.get(), s, f, std::max(width, 0.f), std::max(height, 0.f), layout.put())) || !layout)
        return nullptr;
    return s_.layouts_.emplace(std::move(key), std::move(layout)).first->second.get();
}

void Canvas::Text(const std::wstring& s, D2D1_RECT_F r, float size, D2D1_COLOR_F c, DWRITE_FONT_WEIGHT w, int align, bool wrap)
{
    if (s.empty() || !s_.dwrite_)
        return;
    D2D1_COLOR_F haloInk;
    c = InkAt(r, c, haloInk);
    if (IDWriteTextFormat* f = Format(size * scale, GlassWeight(size, w), false, align, wrap)) {
        D2D1_RECT_F p = Px(r);
        IDWriteTextLayout* layout = Layout(s, f, p.right - p.left, p.bottom - p.top);
        const auto draw = [&](D2D1_RECT_F at, ID2D1Brush* brush) {
            if (layout)
                d2d_->DrawTextLayout(D2D1::Point2F(at.left, at.top), layout, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            else
                DrawUiText(d2d_, s_.dwrite_.get(), s, f, at, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        };
        if (halo && haloInk.a > 0) { // the bar's halo: a soft copy just below the ink
            float o = std::max(1.0f, scale * 0.6f);
            D2D1_COLOR_F hc = haloInk;
            hc.a *= c.a;
            if (ID2D1SolidColorBrush* haloBrush = Brush(hc))
                draw(D2D1::RectF(p.left, p.top + o, p.right, p.bottom + o), haloBrush);
        }
        if (ID2D1SolidColorBrush* textBrush = Brush(c))
            draw(p, textBrush);
    }
}

void Canvas::ImeGlyph(const std::wstring& s, D2D1_RECT_F r, float size, D2D1_COLOR_F c, DWRITE_FONT_WEIGHT w)
{
    if (s.empty() || !d2d_ || !s_.dwrite_)
        return;
    IDWriteTextFormat* fmt = Format(size * scale, GlassWeight(size, w), false, 1, false);
    if (!fmt)
        return;
    D2D1_COLOR_F haloInk{};
    c = InkAt(r, c, haloInk);
    ID2D1SolidColorBrush* brush = Brush(c);
    if (!brush)
        return;
    const D2D1_RECT_F pxRect = Px(r);
    if (halo && haloInk.a > 0) {
        const float o = std::max(1.0f, scale * 0.6f);
        D2D1_COLOR_F haloColor = haloInk;
        haloColor.a *= c.a;
        DrawImeGlyph(d2d_, s_.dwrite_.get(), fmt, s, D2D1::RectF(pxRect.left, pxRect.top + o, pxRect.right, pxRect.bottom + o), brush, haloColor, alpha_,
                     &s_.imeGlyphs_);
    }
    DrawImeGlyph(d2d_, s_.dwrite_.get(), fmt, s, pxRect, brush, c, alpha_, &s_.imeGlyphs_);
}

void Canvas::WifiFan(float cx, float cy, float radius, int lit, D2D1_COLOR_F c)
{
    D2D1_COLOR_F unused;
    c = InkAt(D2D1::RectF(cx - radius, cy - radius / 2, cx + radius, cy + radius / 2), c, unused);
    D2D1_COLOR_F off = c;
    off.a *= 0.28f;
    c.a *= alpha_;
    off.a *= alpha_;
    if (ID2D1SolidColorBrush* brush = Brush(c))
        DrawWifiFan(d2d_, brush, cx * scale, cy * scale, radius * scale, lit, c, off, &s_.wifiGlyphs_);
}

void Canvas::Battery(D2D1_RECT_F r, int percent, bool charging, D2D1_COLOR_F c)
{
    D2D1_COLOR_F unused;
    c = InkAt(r, c, unused);
    c.a *= alpha_;
    if (ID2D1SolidColorBrush* brush = Brush(c))
        DrawBatteryGlyph(d2d_, brush, Px(r), c, percent, charging);
}

void Canvas::Glyph(const std::wstring& g, D2D1_RECT_F r, float size, D2D1_COLOR_F c)
{
    D2D1_COLOR_F haloInk;
    c = InkAt(r, c, haloInk);
    if (IDWriteTextFormat* f = Format(size * scale, DWRITE_FONT_WEIGHT_NORMAL, true, 1, false)) {
        D2D1_RECT_F p = Px(r);
        if (halo && haloInk.a > 0) {
            float o = std::max(1.0f, scale * 0.6f);
            D2D1_COLOR_F hc = haloInk;
            hc.a *= c.a;
            if (ID2D1SolidColorBrush* haloBrush = Brush(hc))
                d2d_->DrawText(g.c_str(), UINT32(g.size()), f, D2D1::RectF(p.left, p.top + o, p.right, p.bottom + o), haloBrush);
        }
        if (ID2D1SolidColorBrush* textBrush = Brush(c))
            d2d_->DrawText(g.c_str(), UINT32(g.size()), f, p, textBrush);
    }
}

float Canvas::TextWidth(const std::wstring& s, float size, DWRITE_FONT_WEIGHT w)
{
    if (!s_.dwrite_)
        return 0;
    IDWriteTextFormat* f = Format(size * scale, GlassWeight(size, w), false, 0, false);
    IDWriteTextLayout* layout = f ? Layout(s, f, 100000, 1000) : nullptr;
    if (!layout)
        return 0;
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    return m.widthIncludingTrailingWhitespace / scale;
}

ID2D1Bitmap* Canvas::Bitmap(const std::wstring& key, const IconImage& image)
{
    if (const auto it = s_.bitmaps_.find(key); it != s_.bitmaps_.end() && it->second.bitmap) {
        it->second.lastUsed = ++s_.bitmapUseSeq_;
        return it->second.bitmap.get();
    }
    if (image.Empty() || image.width <= 0 || image.height <= 0)
        return nullptr;
    const size_t rowBytes = static_cast<size_t>(image.width) * 4;
    if (static_cast<size_t>(image.height) > (std::numeric_limits<size_t>::max)() / rowBytes)
        return nullptr;
    const size_t bytes = rowBytes * static_cast<size_t>(image.height);
    if (image.ByteSize() < bytes)
        return nullptr;
    winrt::com_ptr<ID2D1Bitmap> bmp = DrawDevice::Find(image, d2d_); // there already?
    const D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    if (!bmp && (FAILED(d2d_->CreateBitmap(D2D1::SizeU(UINT32(image.width), UINT32(image.height)), image.Data(), UINT32(rowBytes), &bp, bmp.put())) || !bmp))
        return nullptr;
    return Keep(key, std::move(bmp), bytes);
}

ID2D1Bitmap* Canvas::Keep(const std::wstring& key, winrt::com_ptr<ID2D1Bitmap> bmp, size_t bytes)
{
    while (!s_.bitmaps_.empty() && (s_.bitmaps_.size() >= Surface::kMaxBitmapCount || s_.bitmapBytes_ + bytes > s_.bitmapRoom_)) {
        const auto victim = std::ranges::min_element(s_.bitmaps_, [](const auto& a, const auto& b) { return a.second.lastUsed < b.second.lastUsed; });
        if (victim == s_.bitmaps_.end())
            break;
        s_.bitmapBytes_ -= victim->second.bytes;
        s_.bitmaps_.erase(victim);
    }
    ID2D1Bitmap* raw = bmp.get();
    s_.bitmapBytes_ += bytes;
    s_.bitmaps_.emplace(key, Surface::CachedBitmap{std::move(bmp), bytes, ++s_.bitmapUseSeq_});
    return raw;
}

void Canvas::Image(const std::wstring& key, const IconImage& image, D2D1_RECT_F r, float opacity)
{
    if (ID2D1Bitmap* b = Bitmap(key, image))
        d2d_->DrawBitmap(b, Px(r), opacity * alpha_, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}

void Canvas::AppIcon(const std::wstring& key, const IconImage& image, D2D1_RECT_F r, float opacity)
{
    ID2D1Bitmap* b = Bitmap(key, image);
    if (!b)
        return;
    D2D1_RECT_F px = Px(r);
    const float size = std::round(px.right - px.left), grown = px.right - px.left;
    D2D1_MATRIX_3X2_F t{};
    d2d_->GetTransform(&t);
    if (std::abs(size - grown) < 0.02f && std::abs(t._11 - 1) < 1e-4f && std::abs(t._22 - 1) < 1e-4f) { // it stands: each px of it is one of the screen's
        const float x = std::round(px.left + t._31) - t._31, y = std::round(px.top + t._32) - t._32;
        px = D2D1::RectF(x, y, x + size, y + size);
    }
    const D2D1_SIZE_F has = b->GetSize();
    if (!s_.iconShadow_ && FAILED(d2d_->CreateEffect(CLSID_D2D1Shadow, s_.iconShadow_.put())))
        s_.iconShadow_ = nullptr;
    if (ID2D1Effect* shadow = s_.iconShadow_.get(); shadow && has.width > 0 && has.height > 0) {
        const float kx = (px.right - px.left) / has.width, ky = (px.bottom - px.top) / has.height;
        shadow->SetInput(0, b);
        shadow->SetValue(D2D1_SHADOW_PROP_BLUR_STANDARD_DEVIATION, 2.6f * scale / std::max(kx, 0.01f));
        shadow->SetValue(D2D1_SHADOW_PROP_COLOR, D2D1::Vector4F(0, 0, 0, 0.42f * opacity * alpha_));
        d2d_->SetTransform(D2D1::Matrix3x2F::Scale(kx, ky) * D2D1::Matrix3x2F::Translation(px.left, px.top + 1.8f * scale) * t);
        d2d_->DrawImage(shadow, D2D1_INTERPOLATION_MODE_LINEAR);
        d2d_->SetTransform(t);
        shadow->SetInput(0, nullptr);
    }
    d2d_->DrawBitmap(b, &px, opacity * alpha_, D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC);
}

void Canvas::ImagePart(const std::wstring& key, const IconImage& image, D2D1_RECT_F source, D2D1_RECT_F r, float opacity)
{
    if (ID2D1Bitmap* b = Bitmap(key, image))
        d2d_->DrawBitmap(b, Px(r), opacity * alpha_, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, &source);
}

void Canvas::ImagePerspective(const std::wstring& key, const IconImage& image, D2D1_RECT_F r, const D2D1_MATRIX_4X4_F& perspective, float opacity,
                              const D2D1_RECT_F* source)
{
    if (ID2D1Bitmap* b = Bitmap(key, image)) {
        const D2D1_RECT_F px = Px(r);
        // Much smaller than it is (a window on its way out of its card): with but one look at it a px, thin lines came and went.
        const float has = source ? source->right - source->left : b->GetSize().width;
        const bool small_ = has > 1.6f * (px.right - px.left);
        d2d_->DrawBitmap(b, &px, opacity * alpha_, small_ ? D2D1_INTERPOLATION_MODE_MULTI_SAMPLE_LINEAR : D2D1_INTERPOLATION_MODE_LINEAR, source, &perspective);
    }
}

// Black below every px of `b` whose colour is more than its opacity allows, and a little round it: black letters there have
// neither.
void Canvas::SolidPx(ID2D1Bitmap* b, D2D1_POINT_2F origin, D2D1_SIZE_F size, const D2D1_RECT_F& px, float corner, float opacity)
{
    if (!s_.loose_ || !s_.looseWide_) {
        constexpr float k = 32; // from none to all of it within a few steps of colour
        const D2D1_MATRIX_5X4_F matrix = D2D1::Matrix5x4F(0, 0, 0, k, 0, 0, 0, k, 0, 0, 0, k, 0, 0, 0, -3 * k, 0, 0, 0, 0);
        winrt::com_ptr<ID2D1Effect> found, wide;
        if (FAILED(d2d_->CreateEffect(CLSID_D2D1ColorMatrix, found.put())) || FAILED(d2d_->CreateEffect(CLSID_D2D1Morphology, wide.put())) ||
            FAILED(found->SetValue(D2D1_COLORMATRIX_PROP_COLOR_MATRIX, matrix)) ||
            FAILED(found->SetValue(D2D1_COLORMATRIX_PROP_ALPHA_MODE, D2D1_COLORMATRIX_ALPHA_MODE_STRAIGHT)) ||
            FAILED(found->SetValue(D2D1_COLORMATRIX_PROP_CLAMP_OUTPUT, TRUE)) || FAILED(wide->SetValue(D2D1_MORPHOLOGY_PROP_MODE, D2D1_MORPHOLOGY_MODE_DILATE)))
            return;
        wide->SetInputEffect(0, found.get());
        s_.loose_ = std::move(found), s_.looseWide_ = std::move(wide);
    }
    const UINT32 reach = UINT32(std::lround(2 * scale)) * 2 + 1;
    s_.looseWide_->SetValue(D2D1_MORPHOLOGY_PROP_WIDTH, reach);
    s_.looseWide_->SetValue(D2D1_MORPHOLOGY_PROP_HEIGHT, reach);
    s_.loose_->SetInput(0, b);
    winrt::com_ptr<ID2D1Image> image;
    s_.looseWide_->GetOutput(image.put());
    const float x = std::round(px.left), y = std::round(px.top);
    winrt::com_ptr<ID2D1ImageBrush> brush;
    if (image && SUCCEEDED(d2d_->CreateImageBrush(image.get(), D2D1::ImageBrushProperties(D2D1::RectF(0, 0, origin.x + size.width, origin.y + size.height)),
                                                  D2D1::BrushProperties(opacity, D2D1::Matrix3x2F::Translation(x - origin.x, y - origin.y)), brush.put()))) {
        d2d_->PushAxisAlignedClip(D2D1::RectF(x, y, std::min(px.right, x + size.width), std::min(px.bottom, y + size.height)), D2D1_ANTIALIAS_MODE_ALIASED);
        d2d_->FillRoundedRectangle(D2D1::RoundedRect(px, corner, corner), brush.get());
        d2d_->PopAxisAlignedClip();
    }
    s_.loose_->SetInput(0, nullptr);
}

// Its margin is transparent, and a brush repeats that beyond it.
void Canvas::WithinPx(ID2D1Bitmap* b, D2D1_POINT_2F origin, D2D1_SIZE_F size, const D2D1_RECT_F& px, float corner, float opacity, bool loose, float across,
                      const StageCalm* calm)
{
    const float x = std::round(px.left + across), y = std::round(px.top);
    const float right = x + size.width, bottom = y + size.height;
    const auto laid = [&](float dx, float dy) { return D2D1::Matrix3x2F::Translation(x - origin.x + dx, y - origin.y + dy); };
    winrt::com_ptr<ID2D1BitmapBrush1> brush;
    if (FAILED(d2d_->CreateBitmapBrush(b, D2D1::BitmapBrushProperties1(D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_INTERPOLATION_MODE_LINEAR),
                                       D2D1::BrushProperties(opacity, laid(0, 0)), brush.put())))
        return;
    if (calm && !loose && across == 0) {
        const float wantX = std::round(px.right) - x, wantY = std::round(px.bottom) - y;
        const auto reaches = [](const StageParts& p, float to) { return p.count > 0 && p.parts[p.count - 1].end + 1 >= to; };
        StageParts wide = StagePartsOf(calm->columns, size.width, wantX);
        std::array<StageParts, StageBands::kMost> talls;
        size_t bands = 1;
        const bool learnt = calm->bands.count > 0 && std::abs(wantX - size.width) <= 2;
        bool all = true;
        if (learnt) { // side by side, each as it is wide
            bands = calm->bands.count, wide = {};
            for (size_t j = 0; j < bands; ++j) {
                const StageBands::Band& band = calm->bands.all[j];
                const float to = j + 1 == bands ? size.width : float(band.right);
                wide.Add(float(band.left), to, float(band.left), to);
                talls[j] = StagePartsOf(StageBandRun(calm->bands, j, int(size.height)), size.height, wantY);
                all &= reaches(talls[j], px.bottom - y);
            }
            all &= wide.count == bands;
        } else {
            talls[0] = StagePartsOf(calm->rows, size.height, wantY);
            all = reaches(wide, px.right - x) && reaches(talls[0], px.bottom - y);
        }
        if (all) {
            // One part: `from` of the picture at `at`. A line drawn out is taken from its middle, where no other shows through.
            const auto lay = [](const StageParts::Part& p, bool last, float far_, float& by, float& shift, float& stop) {
                by = p.end - p.at > p.to - p.from + 0.01f && p.to - p.from <= 1.01f ? 1e-4f : 1.f;
                shift = by < 1 ? (p.from + 0.5f) : p.from - p.at;
                stop = last ? far_ : p.end;
            };
            for (size_t j = 0; j < wide.count; ++j) {
                const StageParts& tall = talls[learnt ? j : 0];
                for (size_t i = 0; i < tall.count; ++i) {
                    float bx = 1, by = 1, sx = 0, sy = 0, endX = 0, endY = 0;
                    lay(wide.parts[j], j + 1 == wide.count, px.right - x + 1, bx, sx, endX);
                    lay(tall.parts[i], i + 1 == tall.count, px.bottom - y + 1, by, sy, endY);
                    // From the target's px to the picture's: p * b + s; the brush wants it the other way round.
                    const auto to = [](float b_, float s, float start, float from) { return start - (s + from) / b_; };
                    brush->SetTransform(D2D1::Matrix3x2F(1 / bx, 0, 0, 1 / by, to(bx, sx, x, origin.x), to(by, sy, y, origin.y)));
                    const float left = j == 0 ? std::floor(px.left) : x + wide.parts[j].at, top = i == 0 ? std::floor(px.top) : y + tall.parts[i].at;
                    d2d_->PushAxisAlignedClip(D2D1::RectF(left, top, x + endX, y + endY), D2D1_ANTIALIAS_MODE_ALIASED);
                    d2d_->FillRoundedRectangle(D2D1::RoundedRect(px, corner, corner), brush.get());
                    d2d_->PopAxisAlignedClip();
                }
            }
            return;
        }
        brush->SetTransform(laid(0, 0));
    }
    int layers = 0;
    const auto end = [&](D2D1_POINT_2F from, D2D1_POINT_2F to) {
        const D2D1_GRADIENT_STOP stops[] = {{0.f, D2D1::ColorF(1, 1, 1, 1)}, {1.f, D2D1::ColorF(1, 1, 1, 0)}};
        winrt::com_ptr<ID2D1GradientStopCollection> collection;
        winrt::com_ptr<ID2D1LinearGradientBrush> mask;
        if (FAILED(d2d_->CreateGradientStopCollection(stops, 2, collection.put())) ||
            FAILED(d2d_->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(from, to), collection.get(), mask.put())))
            return;
        d2d_->PushLayer(D2D1::LayerParameters1(px, nullptr, D2D1_ANTIALIAS_MODE_ALIASED, D2D1::IdentityMatrix(), 1.f, mask.get(), D2D1_LAYER_OPTIONS1_NONE),
                        nullptr);
        ++layers;
    };
    // The further the window has grown past it, the softer it ends. A few px are its own last ones once more: a window can come
    // out that much smaller than it was asked to be, and a line in another colour along its edge is seen.
    const float over = px.right - right, below = px.bottom - bottom, before = x - px.left, soft = 40 * scale, few = 6 * scale;
    const bool wider = over > 0.25f && over <= few, taller = below > 0.25f && below <= few;
    if (over > few)
        end(D2D1::Point2F(right - std::min({soft, over, size.width / 3}), 0), D2D1::Point2F(right, 0));
    if (below > few)
        end(D2D1::Point2F(0, bottom - std::min({soft, below, size.height / 3})), D2D1::Point2F(0, bottom));
    if (before > 1)
        end(D2D1::Point2F(x + std::min({soft, before, size.width / 3}), 0), D2D1::Point2F(x, 0));
    if (loose)
        SolidPx(b, origin, size, px, corner, opacity);
    const D2D1_ROUNDED_RECT shape = D2D1::RoundedRect(px, corner, corner);
    if (wider || taller) {
        const auto fill = [&](const D2D1_RECT_F& clip, float dx, float dy) {
            brush->SetTransform(laid(dx, dy));
            d2d_->PushAxisAlignedClip(clip, D2D1_ANTIALIAS_MODE_ALIASED);
            d2d_->FillRoundedRectangle(shape, brush.get());
            d2d_->PopAxisAlignedClip();
        };
        const float r = wider ? right : px.right, t = taller ? bottom : px.bottom;
        fill(D2D1::RectF(px.left, px.top, r, t), 0, 0);
        if (wider)
            fill(D2D1::RectF(r, px.top, px.right, t), over, 0);
        if (taller)
            fill(D2D1::RectF(px.left, t, r, px.bottom), 0, below);
        if (wider && taller)
            fill(D2D1::RectF(r, t, px.right, px.bottom), over, below);
    } else {
        d2d_->FillRoundedRectangle(shape, brush.get());
    }
    for (; layers > 0; --layers)
        d2d_->PopLayer();
}

void Canvas::Plain(D2D1_RECT_F r, float corner, D2D1_COLOR_F c)
{
    if (ID2D1SolidColorBrush* brush = Brush(c))
        d2d_->FillRoundedRectangle(D2D1::RoundedRect(Px(r), corner, corner), brush);
}

void Canvas::ImageWithin(const std::wstring& key, const IconImage& image, float pad, D2D1_RECT_F r, float corner, float opacity, float across,
                         const StageCalm* calm)
{
    if (ID2D1Bitmap* b = Bitmap(key, image)) {
        const D2D1_SIZE_F size = b->GetSize();
        WithinPx(b, D2D1::Point2F(pad, pad), D2D1::SizeF(size.width - 2 * pad, size.height - 2 * pad), Px(r), corner, opacity * alpha_, false, across, calm);
    }
}

void Canvas::Live(ID2D1Bitmap* bitmap, D2D1_POINT_2F origin, D2D1_SIZE_F size, D2D1_RECT_F r, float corner, float opacity, bool loose, const StageCalm* calm,
                  float across)
{
    if (!bitmap || size.width <= 0 || size.height <= 0)
        return;
    WithinPx(bitmap, origin, size, Px(r), corner, opacity * alpha_, loose, across, calm);
}

winrt::com_ptr<ID2D1Bitmap1> Canvas::Copied(ID2D1Bitmap* bitmap, D2D1_POINT_2U origin, D2D1_SIZE_U size)
{
    winrt::com_ptr<ID2D1Bitmap1> copy;
    if (!bitmap || !size.width || !size.height)
        return copy;
    const D2D1_SIZE_U room = bitmap->GetPixelSize();
    const D2D1_RECT_U part = D2D1::RectU(origin.x, origin.y, std::min(room.width, origin.x + size.width), std::min(room.height, origin.y + size.height));
    if (part.left >= part.right || part.top >= part.bottom ||
        FAILED(d2d_->CreateBitmap(size, nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE, bitmap->GetPixelFormat()), copy.put())))
        return nullptr;
    const D2D1_POINT_2U at = D2D1::Point2U(0, 0);
    return SUCCEEDED(copy->CopyFromBitmap(&at, bitmap, &part)) ? copy : nullptr;
}

bool Canvas::Hardware() const { return s_.shared_ && s_.shared_->hardware; }

void Canvas::MakeGrown(const std::wstring& made, const std::wstring& key, const IconImage& image, D2D1_COLOR_F tone, D2D1_SIZE_U size, float pad, float corner,
                       float of, float& madeOf)
{
    winrt::com_ptr<ID2D1Bitmap> out;
    out.copy_from(Bitmap(made, {}));
    if (out && std::abs(of - madeOf) < 1e-4f)
        return;
    winrt::com_ptr<ID2D1Bitmap> b;
    b.copy_from(Bitmap(key, image));
    if (!b || of <= 0 || float(size.width) <= 2 * pad || float(size.height) <= 2 * pad)
        return;
    const bool fresh = !out;
    if (fresh) {
        winrt::com_ptr<ID2D1Bitmap1> room;
        if (FAILED(d2d_->CreateBitmap(size, nullptr, 0, D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, b->GetPixelFormat()), room.put())))
            return;
        out = room;
    }
    winrt::com_ptr<ID2D1Image> target;
    d2d_->GetTarget(target.put());
    D2D1_MATRIX_3X2_F was{};
    d2d_->GetTransform(&was);
    d2d_->SetTarget(out.get());
    d2d_->SetTransform(D2D1::Matrix3x2F::Identity());
    d2d_->Clear(D2D1::ColorF(0, 0, 0, 0));
    const D2D1_RECT_F px = D2D1::RectF(pad, pad, float(size.width) - pad, float(size.height) - pad);
    if (ID2D1SolidColorBrush* brush = Brush(tone))
        d2d_->FillRoundedRectangle(D2D1::RoundedRect(px, corner, corner), brush);
    const D2D1_SIZE_F all = b->GetSize();
    d2d_->SetTransform(D2D1::Matrix3x2F::Scale(of, of) * D2D1::Matrix3x2F::Translation(pad, pad));
    WithinPx(b.get(), D2D1::Point2F(pad, pad), D2D1::SizeF(all.width - 2 * pad, all.height - 2 * pad),
             D2D1::RectF(0, 0, (px.right - px.left) / of, (px.bottom - px.top) / of), corner / of, 1);
    d2d_->SetTarget(target.get());
    d2d_->SetTransform(was);
    madeOf = of;
    if (fresh)
        Keep(made, out, size_t(size.width) * size.height * 4);
}

bool Canvas::MakeSeen(const std::wstring& made, ID2D1Bitmap* frame, D2D1_POINT_2F from, D2D1_SIZE_U size, float pad, float corner, bool solid)
{
    if (!frame || !size.width || !size.height)
        return false;
    winrt::com_ptr<ID2D1Bitmap> out;
    out.copy_from(Bitmap(made, {}));
    const bool fresh = !out;
    if (fresh) {
        winrt::com_ptr<ID2D1Bitmap1> room;
        if (FAILED(d2d_->CreateBitmap(D2D1::SizeU(size.width + UINT32(2 * pad), size.height + UINT32(2 * pad)), nullptr, 0,
                                      D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET, frame->GetPixelFormat()), room.put())))
            return false;
        out = room;
    }
    winrt::com_ptr<ID2D1BitmapBrush1> brush;
    if (FAILED(d2d_->CreateBitmapBrush(frame,
                                       D2D1::BitmapBrushProperties1(D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR),
                                       D2D1::BrushProperties(1, D2D1::Matrix3x2F::Translation(pad - from.x, pad - from.y)), brush.put())))
        return false;
    winrt::com_ptr<ID2D1Image> target;
    d2d_->GetTarget(target.put());
    D2D1_MATRIX_3X2_F was{};
    d2d_->GetTransform(&was);
    d2d_->SetTarget(out.get());
    d2d_->SetTransform(D2D1::Matrix3x2F::Identity());
    d2d_->Clear(D2D1::ColorF(0, 0, 0, 0));
    const D2D1_ROUNDED_RECT shape = D2D1::RoundedRect(D2D1::RectF(pad, pad, pad + float(size.width), pad + float(size.height)), corner, corner);
    if (ID2D1SolidColorBrush* black = solid ? Brush(D2D1::ColorF(0, 0, 0, 1)) : nullptr)
        d2d_->FillRoundedRectangle(shape, black);
    d2d_->FillRoundedRectangle(shape, brush.get());
    d2d_->SetTarget(target.get());
    d2d_->SetTransform(was);
    if (fresh)
        Keep(made, out, size_t(size.width) * size.height * 4);
    return true;
}

void Canvas::ImageQuad(const std::wstring& key, const IconImage& image, D2D1_RECT_F source, const std::array<D2D1_POINT_2F, 4>& quad, float opacity)
{
    ID2D1Bitmap* b = Bitmap(key, image);
    if (!b)
        return;
    // The projective map of the unit square onto the quad (Heckbert), its corners in px.
    std::array<D2D1_POINT_2F, 4> p{};
    for (size_t i = 0; i < 4; ++i)
        p[i] = D2D1::Point2F(quad[i].x * scale, quad[i].y * scale);
    const float dx1 = p[1].x - p[2].x, dx2 = p[3].x - p[2].x, dx3 = p[0].x - p[1].x + p[2].x - p[3].x;
    const float dy1 = p[1].y - p[2].y, dy2 = p[3].y - p[2].y, dy3 = p[0].y - p[1].y + p[2].y - p[3].y;
    const float det = dx1 * dy2 - dx2 * dy1;
    const float g = std::abs(det) < 1e-6f ? 0.f : (dx3 * dy2 - dx2 * dy3) / det, h = std::abs(det) < 1e-6f ? 0.f : (dx1 * dy3 - dx3 * dy1) / det;
    const float a = p[1].x - p[0].x + g * p[1].x, bx = p[3].x - p[0].x + h * p[3].x, d = p[1].y - p[0].y + g * p[1].y, e = p[3].y - p[0].y + h * p[3].y;
    // The source drawn at its own size at the origin, then mapped (row vectors: x' = x m11 + y m21 + m41).
    const float w = source.right - source.left, ht = source.bottom - source.top;
    if (w <= 0 || ht <= 0)
        return;
    const D2D1::Matrix4x4F m(a / w, d / w, 0, g / w, bx / ht, e / ht, 0, h / ht, 0, 0, 1, 0, p[0].x, p[0].y, 0, 1);
    const D2D1_RECT_F dest = D2D1::RectF(0, 0, w, ht);
    // A slice pours into a few pixels near the icon: bilinear alone picks single source rows and
    // the picture breaks into stripes. Multi-sample averages four, which the fade then hides.
    const D2D1_INTERPOLATION_MODE mode = NeedsMultiSampleQuad(w, ht, p.data()) ? D2D1_INTERPOLATION_MODE_MULTI_SAMPLE_LINEAR : D2D1_INTERPOLATION_MODE_LINEAR;
    d2d_->DrawBitmap(b, &dest, opacity * alpha_, mode, &source, &m);
}

bool Canvas::Cached(const std::wstring& key) const
{
    auto it = s_.bitmaps_.find(key);
    return it != s_.bitmaps_.end() && it->second.bitmap;
}

D2D1_RECT_F Canvas::Caret(const std::wstring& s, D2D1_RECT_F r, float size, DWRITE_FONT_WEIGHT w, size_t pos)
{
    D2D1_RECT_F fallback = D2D1::RectF(r.left, r.top, r.left + 1.5f, r.top + size * 1.33f);
    IDWriteTextFormat* f = Format(size * scale, GlassWeight(size, w), false, 0, true);
    // A zero-width space after the text: a caret after a final line break sits on the new line.
    std::wstring text = s + L"\u200B";
    winrt::com_ptr<IDWriteTextLayout> layout;
    if (!f || FAILED(UiTextLayout(s_.dwrite_.get(), text, f, (r.right - r.left) * scale, 1e6f, layout.put())))
        return fallback;
    float x = 0, y = 0;
    DWRITE_HIT_TEST_METRICS m{};
    if (FAILED(layout->HitTestTextPosition(UINT32(std::min(pos, s.size())), FALSE, &x, &y, &m)))
        return fallback;
    return D2D1::RectF(r.left + x / scale, r.top + y / scale, r.left + x / scale + 1.5f, r.top + (y + m.height) / scale);
}

size_t Canvas::TextPosition(const std::wstring& s, D2D1_RECT_F r, float size, DWRITE_FONT_WEIGHT w, D2D1_POINT_2F p)
{
    IDWriteTextFormat* f = Format(size * scale, GlassWeight(size, w), false, 0, true);
    winrt::com_ptr<IDWriteTextLayout> layout;
    if (!f || FAILED(UiTextLayout(s_.dwrite_.get(), s + L"\u200B", f, (r.right - r.left) * scale, 1e6f, layout.put())))
        return s.size();
    BOOL trailing = FALSE, inside = FALSE;
    DWRITE_HIT_TEST_METRICS m{};
    if (FAILED(layout->HitTestPoint((p.x - r.left) * scale, (p.y - r.top) * scale, &trailing, &inside, &m)))
        return s.size();
    return std::min<size_t>(size_t(m.textPosition) + (trailing ? m.length : 0), s.size());
}

std::vector<D2D1_RECT_F> Canvas::TextRange(const std::wstring& s, D2D1_RECT_F r, float size, DWRITE_FONT_WEIGHT w, size_t from, size_t to)
{
    std::vector<D2D1_RECT_F> boxes;
    to = std::min(to, s.size());
    IDWriteTextFormat* f = Format(size * scale, GlassWeight(size, w), false, 0, true);
    winrt::com_ptr<IDWriteTextLayout> layout;
    if (from >= to || !f || FAILED(UiTextLayout(s_.dwrite_.get(), s + L"\u200B", f, (r.right - r.left) * scale, 1e6f, layout.put())))
        return boxes;
    UINT32 count = 0;
    layout->HitTestTextRange(UINT32(from), UINT32(to - from), 0, 0, nullptr, 0, &count);
    std::vector<DWRITE_HIT_TEST_METRICS> m(count);
    if (!count || FAILED(layout->HitTestTextRange(UINT32(from), UINT32(to - from), 0, 0, m.data(), count, &count)))
        return boxes;
    for (const DWRITE_HIT_TEST_METRICS& h : m) // a line break selected shows as a little box at the line's end
        boxes.push_back(D2D1::RectF(r.left + h.left / scale, r.top + h.top / scale, r.left + (h.left + std::max(h.width, 4.f * scale)) / scale,
                                    r.top + (h.top + h.height) / scale));
    return boxes;
}

void Canvas::ImageCircle(const std::wstring& key, const IconImage& image, D2D1_RECT_F r)
{
    winrt::com_ptr<ID2D1Factory> f;
    d2d_->GetFactory(f.put());
    winrt::com_ptr<ID2D1EllipseGeometry> g;
    D2D1_RECT_F p = Px(r);
    if (FAILED(f->CreateEllipseGeometry(
            D2D1::Ellipse(D2D1::Point2F((p.left + p.right) / 2, (p.top + p.bottom) / 2), (p.right - p.left) / 2, (p.bottom - p.top) / 2), g.put())))
        return;
    d2d_->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), g.get(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE), nullptr);
    Image(key, image, r);
    d2d_->PopLayer();
}

void Canvas::Ripple(D2D1_RECT_F r, float radius, float x, float y, float t, D2D1_COLOR_F c)
{
    t = std::clamp(t, 0.f, 1.f);
    const D2D1_RECT_F p = Px(r);
    float reach = std::hypot(r.right - r.left, r.bottom - r.top) * scale;
    float rr = std::max(1.f, reach * (1 - (1 - t) * (1 - t) * (1 - t)));
    float a = c.a * alpha_ * (1 - t) * (1 - t);
    D2D1_GRADIENT_STOP stops[] = {
        {0.f, D2D1::ColorF(c.r, c.g, c.b, a * 0.55f)}, {0.75f, D2D1::ColorF(c.r, c.g, c.b, a)}, {1.f, D2D1::ColorF(c.r, c.g, c.b, 0)}};
    winrt::com_ptr<ID2D1GradientStopCollection> coll;
    winrt::com_ptr<ID2D1RadialGradientBrush> brush;
    D2D1_POINT_2F centre = D2D1::Point2F(x * scale, y * scale);
    if (FAILED(d2d_->CreateGradientStopCollection(stops, 3, coll.put())) ||
        FAILED(d2d_->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(centre, D2D1::Point2F(), rr, rr), coll.get(), brush.put())))
        return;
    FillContinuousRect(d2d_, p, radius * scale, brush.get());
}

void Canvas::BeginBlur()
{
    // Recorded into a command list, drawn through a Gaussian blur at EndBlur.
    blurList_ = nullptr;
    blurTarget_ = nullptr;
    if (FAILED(d2d_->CreateCommandList(blurList_.put())))
        return;
    d2d_->GetTarget(blurTarget_.put());
    d2d_->SetTarget(blurList_.get());
}

void Canvas::EndBlur(float radius)
{
    if (!blurList_ || !blurTarget_)
        return;
    d2d_->SetTarget(blurTarget_.get());
    winrt::com_ptr<ID2D1CommandList> list = std::move(blurList_);
    blurTarget_ = nullptr;
    if (FAILED(list->Close()))
        return;
    D2D1_MATRIX_3X2_F transform;
    d2d_->GetTransform(&transform);
    d2d_->SetTransform(D2D1::Matrix3x2F::Identity()); // the commands carry their own transforms
    if (radius > 0.05f && (s_.blur_ || SUCCEEDED(d2d_->CreateEffect(CLSID_D2D1GaussianBlur, s_.blur_.put())))) {
        s_.blur_->SetInput(0, list.get());
        s_.blur_->SetValue(D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION, radius * scale);
        s_.blur_->SetValue(D2D1_GAUSSIANBLUR_PROP_BORDER_MODE, D2D1_BORDER_MODE_SOFT);
        s_.blur_->SetValue(D2D1_GAUSSIANBLUR_PROP_OPTIMIZATION, D2D1_GAUSSIANBLUR_OPTIMIZATION_SPEED); // downsampled: a frame's budget
        d2d_->DrawImage(s_.blur_.get());
        s_.blur_->SetInput(0, nullptr);
    } else {
        d2d_->DrawImage(list.get());
    }
    d2d_->SetTransform(transform);
}

void Canvas::BeginFade(D2D1_POINT_2F from, D2D1_POINT_2F to, std::span<const D2D1_GRADIENT_STOP> stops, D2D1_RECT_F contentBounds)
{
    const bool bounded = std::isfinite(contentBounds.left) && std::isfinite(contentBounds.top) && std::isfinite(contentBounds.right) &&
                         std::isfinite(contentBounds.bottom) && contentBounds.right > contentBounds.left && contentBounds.bottom > contentBounds.top;
    const D2D1_RECT_F bounds = bounded ? Px(contentBounds) : D2D1::InfiniteRect();
    winrt::com_ptr<ID2D1GradientStopCollection> collection;
    winrt::com_ptr<ID2D1LinearGradientBrush> mask;
    if (FAILED(d2d_->CreateGradientStopCollection(stops.data(), UINT32(stops.size()), collection.put())) ||
        FAILED(d2d_->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(from.x * scale, from.y * scale), D2D1::Point2F(to.x * scale, to.y * scale)), collection.get(),
            mask.put()))) {
        d2d_->PushLayer(D2D1::LayerParameters1(bounds), nullptr); // EndFade pops it either way
        return;
    }
    d2d_->PushLayer(D2D1::LayerParameters1(bounds, nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(), 1.f, mask.get()), nullptr);
}

void Canvas::EndFade() { d2d_->PopLayer(); }

void Canvas::Clip(D2D1_RECT_F r) { d2d_->PushAxisAlignedClip(Px(r), D2D1_ANTIALIAS_MODE_ALIASED); }
void Canvas::Unclip() { d2d_->PopAxisAlignedClip(); }

void Canvas::MaskRounded(D2D1_RECT_F r, float radius)
{
    const auto p = Px(r);
    const float rp = radius * scale;
    const auto& old = s_.roundedMaskRect_;
    if (!s_.roundedMask_ || old.left != p.left || old.top != p.top || old.right != p.right || old.bottom != p.bottom || s_.roundedMaskRadius_ != rp) {
        winrt::com_ptr<ID2D1CommandList> mask;
        if (FAILED(d2d_->CreateCommandList(mask.put())))
            return;
        winrt::com_ptr<ID2D1Image> target;
        D2D1_MATRIX_3X2_F transform;
        d2d_->GetTarget(target.put());
        d2d_->GetTransform(&transform);
        d2d_->SetTarget(mask.get());
        d2d_->SetTransform(D2D1::Matrix3x2F::Identity());
        if (ID2D1SolidColorBrush* maskBrush = Brush(D2D1::ColorF(1, 1, 1, 1)))
            FillContinuousRect(d2d_, p, rp, maskBrush);
        d2d_->SetTarget(target.get());
        d2d_->SetTransform(transform);
        if (FAILED(mask->Close()))
            return;
        s_.roundedMask_ = std::move(mask);
        s_.roundedMaskRect_ = p;
        s_.roundedMaskRadius_ = rp;
    }
    d2d_->DrawImage(s_.roundedMask_.get(), nullptr, nullptr, D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR, D2D1_COMPOSITE_MODE_DESTINATION_IN);
}

void Canvas::Continue() { s_.frameWanted_ = true; }

// Opacity multiplies into every colour drawn inside the group instead of a
// D2D layer: layers allocate intermediate surfaces, which WARP keeps cached
// (tens of MB with a fading tile per row). Overlapping shapes in a group fade
// individually, which these groups never notice.
void Canvas::BeginGroup(float opacity, float k, float cx, float cy, float dx, float dy, float turn)
{
    D2D1_MATRIX_3X2_F current;
    d2d_->GetTransform(&current);
    groups_.emplace_back(current, alpha_);
    const D2D1_POINT_2F pivot = D2D1::Point2F(cx * scale, cy * scale);
    D2D1_MATRIX_3X2_F local = D2D1::Matrix3x2F::Scale(k, k, pivot) * D2D1::Matrix3x2F::Translation(dx * scale, dy * scale);
    if (turn != 0)
        local = D2D1::Matrix3x2F::Rotation(turn * 180.f / std::numbers::pi_v<float>, pivot) * local;
    d2d_->SetTransform(local * current);
    alpha_ *= std::clamp(opacity, 0.f, 1.f);
}

void Canvas::BeginLayer(float opacity)
{
    d2d_->PushLayer(D2D1::LayerParameters1(D2D1::InfiniteRect(), nullptr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE, D2D1::IdentityMatrix(),
                                           std::clamp(opacity, 0.f, 1.f), nullptr, D2D1_LAYER_OPTIONS1_NONE),
                    nullptr);
}

void Canvas::EndLayer() { d2d_->PopLayer(); }

void Canvas::EndGroup()
{
    if (groups_.empty())
        return;
    d2d_->SetTransform(groups_.back().first);
    alpha_ = groups_.back().second;
    groups_.pop_back();
}

} // namespace wuyou
