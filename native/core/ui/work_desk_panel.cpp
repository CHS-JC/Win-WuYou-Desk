#include "ui/work_desk_panel.h"

#include "bar_edge.h"
#include "clock.h"
#include "localization.h"
#include "shell/desk_data.h"
#include "ui/glass_menu.h"

#include <shellapi.h>
#include <shlobj.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace wuyou {

namespace {

constexpr UINT_PTR kLingerTimer = 0x5744;
constexpr ULONGLONG kLingerMs = 2200;
constexpr double kCopiedMs = 1100;
constexpr float kThumbRadius = 9;

bool In(const D2D1_RECT_F& r, float x, float y) { return x >= r.left && x < r.right && y >= r.top && y < r.bottom; }
bool Empty(const D2D1_RECT_F& r) { return r.right <= r.left; }
D2D1_RECT_F Cross(const D2D1_RECT_F& tile) { return D2D1::RectF(tile.right - 25, tile.top + 3, tile.right - 3, tile.top + 25); }
D2D1_COLOR_F Alpha(D2D1_COLOR_F c, float a) { return D2D1::ColorF(c.r, c.g, c.b, c.a * a); }

// What is drawn while it lives ends at the rounded rectangle.
class Rounded {
public:
    Rounded(Canvas& c, D2D1_RECT_F r, float radius) : d2d_(c.D2D())
    {
        winrt::com_ptr<ID2D1Factory> factory;
        d2d_->GetFactory(factory.put());
        winrt::com_ptr<ID2D1RoundedRectangleGeometry> shape;
        const D2D1_RECT_F px = c.Px(r);
        if (SUCCEEDED(factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(px, radius * c.scale, radius * c.scale), shape.put())))
            d2d_->PushLayer(D2D1::LayerParameters(px, shape.get()), nullptr), pushed_ = true;
    }
    ~Rounded()
    {
        if (pushed_)
            d2d_->PopLayer();
    }
    Rounded(const Rounded&) = delete;
    Rounded& operator=(const Rounded&) = delete;

private:
    ID2D1DeviceContext* d2d_;
    bool pushed_ = false;
};

struct PanelDrop : winrt::implements<PanelDrop, IDropTarget> {
    std::function<void(bool)> over;
    std::function<void(IDataObject*)> drop;
    bool can = false;
    PanelDrop(std::function<void(bool)> o, std::function<void(IDataObject*)> d) : over(std::move(o)), drop(std::move(d)) {}

    HRESULT __stdcall DragEnter(IDataObject* data, DWORD, POINTL, DWORD* effect) override
    {
        can = CanTake(data);
        *effect = can ? *effect & DROPEFFECT_COPY : DROPEFFECT_NONE;
        over(can);
        return S_OK;
    }
    HRESULT __stdcall DragOver(DWORD, POINTL, DWORD* effect) override
    {
        *effect = can ? *effect & DROPEFFECT_COPY : DROPEFFECT_NONE;
        return S_OK;
    }
    HRESULT __stdcall DragLeave() override
    {
        over(false);
        return S_OK;
    }
    HRESULT __stdcall Drop(IDataObject* data, DWORD, POINTL, DWORD* effect) override
    {
        over(false);
        *effect = can ? *effect & DROPEFFECT_COPY : DROPEFFECT_NONE;
        if (can && data)
            drop(data);
        return S_OK;
    }
};

} // namespace

WorkDeskPanel::WorkDeskPanel(HINSTANCE instance) : surface_(instance, L"WuYou WorkDesk", true)
{
    surface_.paint = [this](Canvas& c) { Paint(c); };
    surface_.message = [this](UINT m, WPARAM w, LPARAM l, LRESULT& r) { return Message(m, w, l, r); };
    surface_.onDismiss = [this] { Close(); };
}

WorkDeskPanel::~WorkDeskPanel()
{
    if (drop_)
        RevokeDragDrop(surface_.Hwnd());
}

void WorkDeskPanel::Open(RECT entry, RECT bar, bool dragging)
{
    if (!drop_) {
        drop_ = winrt::make<PanelDrop>([this](bool on) { DragOver(on); },
                                       [this](IDataObject* data) {
                                           if (!dragging_ && onDrop) // what was taken out of it is not put back in
                                               onDrop(data);
                                       });
        if (FAILED(RegisterDragDrop(surface_.Hwnd(), drop_.get())))
            drop_ = nullptr;
    }
    entry_ = entry;
    bar_ = bar;
    hover_ = pressed_ = sel_ = kNone;
    hoverAnim_.clear();
    tiles_.clear();
    scroll_.Reset();
    byDrag_ = dragging;
    seenAt_ = GetTickCount64();
    if (dragging)
        SetTimer(surface_.Hwnd(), kLingerTimer, 250, nullptr);
    Place(true, !dragging);
    scroll_.Flash(ClockMs());
}

void WorkDeskPanel::Close()
{
    if (!surface_.Visible())
        return;
    KillTimer(surface_.Hwnd(), kLingerTimer);
    pinned_ = byDrag_ = over_ = false;
    lastClosed_ = GetTickCount64();
    surface_.Hide();
    surface_.ForgetImages();
    drawn_.clear();
    if (onClosed)
        onClosed();
}

void WorkDeskPanel::Place(bool show, bool activate)
{
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromRect(&bar_, MONITOR_DEFAULTTONEAREST), &mi);
    const float scale = PopupScale(bar_), gap = kPopupGapDip * scale;
    const BarEdge edge = EdgeOf(bar_);
    const bool side = edge == BarEdge::Left || edge == BarEdge::Right;
    const float free = side                 ? float(mi.rcWork.bottom - mi.rcWork.top) :
                       edge == BarEdge::Top ? float(mi.rcWork.bottom - bar_.bottom) :
                                              float(bar_.top - mi.rcWork.top);
    room_ = std::max((free - 2 * gap) / scale, 260.f);
    const DeskLayout l = Layout();
    scroll_.Fit(l.content, l.list.bottom - l.list.top);
    const float w = kDeskW * scale, h = l.height * scale;
    const float ex = float(entry_.left + entry_.right) / 2, ey = float(entry_.top + entry_.bottom) / 2;
    const auto within = [&](float v, float low, float high) { return std::clamp(v, low + gap, std::max(low + gap, high - gap)); };
    const float left = side ? (edge == BarEdge::Left ? float(bar_.right) + gap : float(bar_.left) - gap - w) :
                              within(ex - w / 2, float(mi.rcWork.left), float(mi.rcWork.right) - w);
    const float top = side                 ? within(ey - h / 2, float(mi.rcWork.top), float(mi.rcWork.bottom) - h) :
                      edge == BarEdge::Top ? float(bar_.bottom) + gap :
                                             float(bar_.top) - gap - h;
    const RECT r{LONG(std::lround(left)), LONG(std::lround(top)), LONG(std::lround(left + w)), LONG(std::lround(top + h))};
    if (show)
        surface_.Show(r, activate, POINT{LONG(ex), LONG(ey)});
    else
        surface_.Move(r);
}

void WorkDeskPanel::Show(std::vector<DeskItem> items, int coming, bool canUndo)
{
    for (const auto& i : items_) { // a name that goes may come again with another picture
        if (std::ranges::find(items, i.path, &DeskItem::path) == items.end()) {
            surface_.ForgetImage(L"desk|" + i.path);
            drawn_.erase(i.path);
            tiles_.erase(i.path);
        }
    }
    const bool other = items.size() != items_.size() || canUndo != undo_;
    items_ = std::move(items);
    coming_ = coming;
    undo_ = canUndo;
    if (!surface_.Visible())
        return;
    if (hover_ >= 0)
        hover_ = pressed_ = kNone;
    sel_ = std::min(sel_, int(items_.size()) - 1);
    if (other)
        Place(false, false);
    surface_.Invalidate();
}

void WorkDeskPanel::Show(DeskPhoneView phone)
{
    if (phone == phone_)
        return;
    phone_ = std::move(phone);
    if (!surface_.Visible())
        return;
    Place(false, false);
    surface_.Invalidate();
}

void WorkDeskPanel::Copied(const std::wstring& path)
{
    copied_ = path;
    copiedMs_ = ClockMs();
    if (surface_.Visible())
        surface_.Invalidate();
}

float WorkDeskPanel::Hover(Canvas& c, int id, bool on)
{
    auto& f = hoverAnim_[id];
    const float v = f.Step(on, c.now);
    if (f.moving)
        c.Continue();
    return v;
}

void WorkDeskPanel::Button(Canvas& c, const D2D1_RECT_F& r, const wchar_t* glyph, int id, bool on)
{
    const float hv = Hover(c, id, hover_ == id || on);
    if (hv > 0.001f)
        c.Fill(r, (r.bottom - r.top) / 2, Alpha(pressed_ == id ? c.theme.press : c.theme.hover, hv));
    c.Glyph(glyph, r, 15, on || hv > 0.5f ? c.theme.text : c.theme.subtext);
}

void WorkDeskPanel::TextButton(Canvas& c, const D2D1_RECT_F& r, const std::wstring& text, int id)
{
    const float hv = Hover(c, id, hover_ == id);
    c.Fill(r, (r.bottom - r.top) / 2, Alpha(pressed_ == id ? c.theme.press : c.theme.hover, 0.55f + 0.45f * hv));
    c.Text(text, r, 12.5f, c.theme.text, DWRITE_FONT_WEIGHT_NORMAL, 1);
}

namespace {
D2D1_RECT_F EndButton(const D2D1_RECT_F& phone) { return D2D1::RectF(phone.right - 96, phone.top + 9, phone.right - 10, phone.top + 39); }
D2D1_RECT_F CancelButton(const D2D1_RECT_F& phone)
{
    const float x = phone.left + 2 * kDeskPad + kDeskQr;
    return D2D1::RectF(x, phone.bottom - kDeskPad - 30, x + 72, phone.bottom - kDeskPad);
}
D2D1_RECT_F NewCodeButton(const D2D1_RECT_F& phone)
{
    return D2D1::RectF(phone.right - 86, phone.bottom - kDeskPad - 30, phone.right - 8, phone.bottom - kDeskPad);
}
D2D1_RECT_F UndoButton(const D2D1_RECT_F& foot) { return D2D1::RectF(foot.right - 104, foot.top + 4, foot.right, foot.top + 32); }
} // namespace

void WorkDeskPanel::PaintHead(Canvas& c)
{
    const Theme& t = c.theme;
    c.Text(L"WorkDesk", D2D1::RectF(kDeskPad + 2, 0, 200, kDeskHead), 15, t.text, DWRITE_FONT_WEIGHT_SEMI_BOLD);
    Button(c, DeskHeadButton(0), pinned_ ? L"\uE840" : L"\uE718", kPin, pinned_); // Pinned / Pin
    Button(c, DeskHeadButton(1), L"\uE77F", kPaste);                           // Paste
    if (!items_.empty())
        Button(c, DeskHeadButton(2), L"\uE74D", kClear); // Delete
    if (onPhone)
        Button(c, DeskHeadButton(3), L"\uE8EA", kPhone, phone_.stage != DeskPhone::Off && phone_.stage != DeskPhone::Cable); // CellPhone
}

void WorkDeskPanel::PaintPhone(Canvas& c, const D2D1_RECT_F& r)
{
    const Theme& t = c.theme;
    c.Fill(r, 14, t.card);
    if (phone_.stage != DeskPhone::Waiting) {
        const bool failed = phone_.stage == DeskPhone::Failed;
        c.Glyph(failed ? L"\uE783" : L"\uE8EA", D2D1::RectF(r.left + 8, r.top, r.left + 40, r.bottom), 17, t.text);
        if (phone_.stage == DeskPhone::Cable) {
            c.Text(phone_.away ? TrFormat(L"%s: unlock it and allow access to its photos", phone_.name.c_str()) :
                                 TrFormat(L"%s: new photos come here by themselves", phone_.name.c_str()),
                   D2D1::RectF(r.left + 44, r.top + 6, r.right - 12, r.bottom - 6), 12, t.text, DWRITE_FONT_WEIGHT_NORMAL, 0, true);
            return;
        }
        const std::wstring text = phone_.stage == DeskPhone::Starting ? Tr(L"Getting ready...") :
                                  failed                              ? phone_.name :
                                  phone_.away                         ? TrFormat(L"%s: open the page again", phone_.name.c_str()) :
                                                                        TrFormat(L"%s is connected", phone_.name.c_str());
        const bool twoLines = failed || phone_.away;
        c.Text(text, D2D1::RectF(r.left + 44, r.top + 4, r.right - 106, r.bottom - 4), twoLines ? 12.f : 13.5f, t.text, DWRITE_FONT_WEIGHT_NORMAL, 0, twoLines);
        TextButton(c, EndButton(r), failed ? Tr(L"Close") : Tr(L"Disconnect"), kPhoneEnd);
        return;
    }
    const D2D1_RECT_F q = D2D1::RectF(r.left + kDeskPad, r.top + kDeskPad, r.left + kDeskPad + kDeskQr, r.top + kDeskPad + kDeskQr);
    c.Fill(q, 10, D2D1::ColorF(1, 1, 1));
    if (phone_.modules > 0) {
        // whole px for each module: a camera reads even edges best
        const float quiet = 10, px = std::floor((kDeskQr - 2 * quiet) * c.scale / float(phone_.modules)) / c.scale;
        const float side = px * float(phone_.modules), x0 = q.left + (kDeskQr - side) / 2, y0 = q.top + (kDeskQr - side) / 2;
        const auto old = c.D2D()->GetAntialiasMode();
        c.D2D()->SetAntialiasMode(D2D1_ANTIALIAS_MODE_ALIASED);
        for (int y = 0; y < phone_.modules; ++y) {
            for (int x = 0; x < phone_.modules; ++x) {
                int n = x;
                while (n < phone_.modules && phone_.code[size_t(y * phone_.modules + n)])
                    ++n;
                if (n > x)
                    c.Fill(D2D1::RectF(x0 + float(x) * px, y0 + float(y) * px, x0 + float(n) * px, y0 + float(y + 1) * px), 0, D2D1::ColorF(0, 0, 0));
                x = n;
            }
        }
        c.D2D()->SetAntialiasMode(old);
    }
    const float x = q.right + kDeskPad, right = r.right - 10;
    c.Text(Tr(L"Connect a phone"), D2D1::RectF(x, r.top + 12, right, r.top + 34), 14, t.text, DWRITE_FONT_WEIGHT_MEDIUM);
    c.Text(Tr(L"Scan this with its camera and open the page. No app is needed. Phone and PC must be in the same Wi-Fi. If Windows asks, allow the access."),
           D2D1::RectF(x, r.top + 34, right, r.bottom - 48), 12, t.subtext, DWRITE_FONT_WEIGHT_NORMAL, 0, true);
    TextButton(c, CancelButton(r), Tr(L"Cancel"), kPhoneEnd);
    TextButton(c, NewCodeButton(r), Tr(L"New code"), kNewCode);
}

void WorkDeskPanel::PaintTile(Canvas& c, const DeskItem& item, int i, const D2D1_RECT_F& r)
{
    const Theme& t = c.theme;
    const D2D1_RECT_F box = D2D1::RectF(r.left, r.top, r.right, r.top + kDeskThumb);
    const float hv = Hover(c, i, hover_ == i || hover_ == kCross + i || sel_ == i);
    const float grow = 1 + 0.025f * hv - (pressed_ == i ? 0.03f : 0);
    c.BeginGroup(1, grow, (box.left + box.right) / 2, (box.top + box.bottom) / 2);
    const bool full = item.kind == DeskKind::Picture && item.picture;
    if (item.picture && drawn_[item.path] != item.picture.get()) {
        surface_.ForgetImage(L"desk|" + item.path);
        drawn_[item.path] = item.picture.get();
    }
    if (full) {
        const Rounded rounded(c, box, kThumbRadius);
        c.ImagePart(L"desk|" + item.path, *item.picture,
                    DeskCover(float(item.picture->width), float(item.picture->height), box.right - box.left, box.bottom - box.top), box);
    } else {
        c.Fill(box, kThumbRadius, Alpha(t.card, 1));
        c.Fill(box, kThumbRadius, Alpha(t.hover, 0.5f * hv));
        const float mx = (box.left + box.right) / 2, my = (box.top + box.bottom) / 2;
        if (item.kind == DeskKind::Text)
            c.Text(item.text, D2D1::RectF(box.left + 9, box.top + 7, box.right - 9, box.bottom - 4), 11, t.text, DWRITE_FONT_WEIGHT_NORMAL, 0, true);
        else if (item.picture)
            c.Image(L"desk|" + item.path, *item.picture, D2D1::RectF(mx - 26, my - 26, mx + 26, my + 26));
        else
            c.Glyph(item.kind == DeskKind::Folder  ? L"\uE8B7" :
                    item.kind == DeskKind::Picture ? L"\uE91B" :
                                                     L"\uE7C3",
                    D2D1::RectF(mx - 20, my - 20, mx + 20, my + 20), 30, t.subtext);
    }
    if (const float gone = float((c.now - copiedMs_) / kCopiedMs); copied_ == item.path && gone < 1) {
        const float a = std::min(1.f, (1 - gone) * 3);
        c.Fill(box, kThumbRadius, D2D1::ColorF(0, 0, 0, 0.55f * a));
        const D2D1_COLOR_F white = D2D1::ColorF(1, 1, 1, a);
        const float my = (box.top + box.bottom) / 2;
        c.Glyph(L"\uE73E", D2D1::RectF(box.left, my - 24, box.right, my), 18, white); // CheckMark
        c.Text(Tr(L"Copied"), D2D1::RectF(box.left, my + 2, box.right, my + 20), 12, white, DWRITE_FONT_WEIGHT_NORMAL, 1);
        c.Continue();
    }
    if (const float cross = Hover(c, kCross + i, hover_ == i || hover_ == kCross + i); cross > 0.01f) {
        const D2D1_RECT_F x = Cross(r);
        c.Fill(x, 11, D2D1::ColorF(0, 0, 0, (hover_ == kCross + i ? 0.78f : 0.5f) * cross));
        c.Glyph(L"\uE711", x, 9.5f, D2D1::ColorF(1, 1, 1, cross)); // Cancel
    }
    c.EndGroup();
    c.Text(item.name, D2D1::RectF(r.left + 2, box.bottom + 3, r.right - 2, r.bottom), 12, hv > 0.5f ? t.text : t.subtext, DWRITE_FONT_WEIGHT_NORMAL, 1);
}

void WorkDeskPanel::PaintItems(Canvas& c, const DeskLayout& l)
{
    const Theme& t = c.theme;
    const double dt = lastPaint_ > 0 ? std::clamp(c.now - lastPaint_, 0.0, 50.0) : 16;
    if (items_.empty()) {
        const float top = l.list.top + 16;
        c.Glyph(L"\uE8C8", D2D1::RectF(0, top, kDeskW, top + 34), 26, t.subtext); // Copy
        c.Text(coming_ ? Tr(L"Copying...") : Tr(L"Drag files, pictures and texts here"), D2D1::RectF(20, top + 40, kDeskW - 20, top + 62), 13.5f, t.text,
               DWRITE_FONT_WEIGHT_NORMAL, 1);
        c.Text(Tr(L"Only for now: a restart of Windows empties it."), D2D1::RectF(20, top + 62, kDeskW - 20, top + 82), 12, t.subtext,
               DWRITE_FONT_WEIGHT_NORMAL, 1);
        return;
    }
    if (scroll_.Step(c.now))
        c.Continue();
    const std::array<D2D1_GRADIENT_STOP, 4> stops{{{0, D2D1::ColorF(0, 0, 0, scroll_.TopFade() > 0 ? 0.f : 1.f)},
                                                   {scroll_.TopFade() / (l.list.bottom - l.list.top), D2D1::ColorF(0, 0, 0, 1)},
                                                   {1 - scroll_.BottomFade() / (l.list.bottom - l.list.top), D2D1::ColorF(0, 0, 0, 1)},
                                                   {1, D2D1::ColorF(0, 0, 0, scroll_.BottomFade() > 0 ? 0.f : 1.f)}}};
    const bool fades = scroll_.Scrolls();
    // a tile under the pointer is a little larger than its place
    c.Clip(D2D1::RectF(0, l.list.top - (scroll_.Offset() > 0 ? 0.f : 4.f), kDeskW, l.list.bottom + 4));
    if (fades)
        c.BeginFade(D2D1::Point2F(0, l.list.top), D2D1::Point2F(0, l.list.bottom), stops, l.list);
    for (size_t i = 0; i < items_.size(); ++i) {
        const D2D1_RECT_F at = l.Tile(i);
        Tile& tile = tiles_[items_[i].path];
        if (!tile.placed)
            tile = {.x = at.left, .y = at.top + 10, .alpha = 0, .placed = true};
        tile.x = motion::Approach(tile.x, at.left, dt, 16);
        tile.y = motion::Approach(tile.y, at.top, dt, 16);
        tile.alpha = motion::Approach(tile.alpha, 1, dt, 14);
        if (std::abs(tile.x - at.left) + std::abs(tile.y - at.top) > 0.3f || tile.alpha < 0.99f)
            c.Continue();
        else
            tile.x = at.left, tile.y = at.top, tile.alpha = 1;
        const float y = tile.y - scroll_.Offset();
        if (y + kDeskRow < l.list.top || y > l.list.bottom)
            continue;
        const D2D1_RECT_F r = D2D1::RectF(tile.x, y, tile.x + kDeskTile, y + kDeskThumb + kDeskName);
        c.BeginGroup(tile.alpha, 1, r.left, r.top);
        PaintTile(c, items_[i], int(i), r);
        c.EndGroup();
    }
    if (fades)
        c.EndFade();
    c.Unclip();
    if (const float a = scroll_.ScrollerAlpha(c.now); a > 0) {
        const float view = l.list.bottom - l.list.top, h = std::max(24.f, view * view / l.content);
        const float y = l.list.top + (view - h) * (scroll_.Max() > 0 ? scroll_.Offset() / scroll_.Max() : 0);
        c.Fill(D2D1::RectF(kDeskW - 8, y, kDeskW - 4, y + h), 2, Alpha(t.subtext, 0.6f * a));
        c.Continue();
    }
}

void WorkDeskPanel::Paint(Canvas& c)
{
    const DeskLayout l = Layout();
    if (c.panel)
        c.Fill(D2D1::RectF(0, 0, kDeskW, l.height), radius_, c.theme.panel);
    // what is held over it may be let go: the whole panel lights up
    if (const float lit = Hover(c, 30000, over_); lit > 0.001f)
        c.Fill(D2D1::RectF(0, 0, kDeskW, l.height), radius_, Alpha(c.theme.hover, lit));
    PaintHead(c);
    if (!Empty(l.phone))
        PaintPhone(c, l.phone);
    PaintItems(c, l);
    if (!Empty(l.foot)) {
        c.Text(Tr(L"Deleted"), D2D1::RectF(l.foot.left + 2, l.foot.top, l.foot.right - 110, l.foot.top + 36), 12.5f, c.theme.subtext);
        TextButton(c, UndoButton(l.foot), Tr(L"Undo"), kUndo);
    }
    lastPaint_ = c.now;
}

int WorkDeskPanel::HitAt(POINT pt) const
{
    const float s = surface_.Scale(), x = float(pt.x) / s, y = float(pt.y) / s;
    const DeskLayout l = Layout();
    const std::array<int, 4> head{kPin, kPaste, items_.empty() ? kNone : kClear, onPhone ? kPhone : kNone};
    for (int i = 0; i < 4; ++i) {
        if (In(DeskHeadButton(i), x, y))
            return head[size_t(i)];
    }
    if (phone_.stage == DeskPhone::Waiting && In(NewCodeButton(l.phone), x, y))
        return kNewCode;
    if (!Empty(l.phone) && phone_.stage != DeskPhone::Cable && In(phone_.stage == DeskPhone::Waiting ? CancelButton(l.phone) : EndButton(l.phone), x, y))
        return kPhoneEnd;
    if (!Empty(l.foot) && In(UndoButton(l.foot), x, y))
        return kUndo;
    if (!In(l.list, x, y))
        return kNone;
    for (size_t i = 0; i < items_.size(); ++i) {
        const D2D1_RECT_F r = l.Tile(i);
        if (In(Cross(r), x, y + scroll_.Offset()))
            return kCross + int(i);
        if (In(r, x, y + scroll_.Offset()))
            return int(i);
    }
    return kNone;
}

void WorkDeskPanel::Click(int id)
{
    const auto call = [](const std::function<void()>& f) {
        if (f)
            f();
    };
    if (id == kPin)
        pinned_ = !pinned_;
    else if (id == kPaste)
        call(onPaste);
    else if (id == kClear)
        call(onClear);
    else if (id == kUndo)
        call(onUndo);
    else if (id == kNewCode)
        call(onNewCode);
    else if (id == kPhone || id == kPhoneEnd) {
        if (onPhone)
            onPhone(id == kPhone && (phone_.stage == DeskPhone::Off || phone_.stage == DeskPhone::Cable || phone_.stage == DeskPhone::Failed));
    } else if (id >= kCross && size_t(id - kCross) < items_.size()) {
        if (onRemove)
            onRemove(DeskItem(items_[size_t(id - kCross)]));
    } else if (id >= 0 && size_t(id) < items_.size()) {
        const DeskItem item = items_[size_t(id)];
        const ULONGLONG now = GetTickCount64();
        const bool twice = clicked_ == item.path && now - clickedAt_ < GetDoubleClickTime();
        clicked_ = twice ? std::wstring{} : item.path;
        clickedAt_ = now;
        if (twice ? bool(onOpen) : bool(onCopy))
            (twice ? onOpen : onCopy)(item);
    }
    surface_.Invalidate();
}

void WorkDeskPanel::Menu(int i, POINT screen)
{
    if (!menu || i < 0 || size_t(i) >= items_.size())
        return;
    const DeskItem item = items_[size_t(i)];
    dragging_ = true; // the menu takes the focus: the panel stays
    menu->Open(
        {{.text = Tr(L"Copy"), .id = 1}, {.text = Tr(L"Open"), .id = 2}, {.text = Tr(L"Show in folder"), .id = 3}, {}, {.text = Tr(L"Delete"), .id = 4}},
        screen, MenuPlace::Below,
        [this, item](int id) {
            const auto& f = id == 1 ? onCopy : id == 2 ? onOpen : id == 3 ? onShowFile : onRemove;
            if (f)
                f(item);
        },
        [this] {
            dragging_ = false;
            if (surface_.Visible() && !pinned_)
                SetForegroundWindow(surface_.Hwnd());
        });
}

void WorkDeskPanel::Drag(int i)
{
    if (i < 0 || size_t(i) >= items_.size())
        return;
    const winrt::com_ptr<IDataObject> data = DragOf(items_[size_t(i)]);
    pressed_ = hover_ = kNone;
    surface_.Invalidate();
    if (!data)
        return;
    dragging_ = true;
    DWORD effect = 0;
    SHDoDragDrop(surface_.Hwnd(), data.get(), nullptr, DROPEFFECT_COPY, &effect);
    dragging_ = false;
    if (!pinned_ && GetForegroundWindow() != surface_.Hwnd())
        Close();
}

void WorkDeskPanel::DragOver(bool on)
{
    over_ = on && !dragging_;
    seenAt_ = GetTickCount64();
    surface_.Invalidate();
}

void WorkDeskPanel::Linger()
{
    POINT p{};
    GetCursorPos(&p);
    const RECT r = surface_.Rect();
    const ULONGLONG now = GetTickCount64();
    if (over_ || dragging_ || pinned_ || PtInRect(&r, p) || PtInRect(&entry_, p))
        seenAt_ = now;
    if (!byDrag_ || GetForegroundWindow() == surface_.Hwnd()) {
        KillTimer(surface_.Hwnd(), kLingerTimer); // used like any other from here on: a click elsewhere closes it
        byDrag_ = false;
    } else if (now - seenAt_ > kLingerMs) {
        Close();
    }
}

bool WorkDeskPanel::Message(UINT m, WPARAM w, LPARAM l, LRESULT&)
{
    const POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    switch (m) {
    case WM_TIMER:
        if (w != kLingerTimer)
            return false;
        Linger();
        return true;
    case WM_ACTIVATE:
        if (LOWORD(w) == WA_INACTIVE && !pinned_ && !dragging_)
            Close();
        return false;
    case WM_MOUSEMOVE: {
        if (!tracking_) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, surface_.Hwnd(), 0};
            tracking_ = TrackMouseEvent(&tme) != FALSE;
        }
        if ((w & MK_LBUTTON) && pressed_ >= 0 && pressed_ < kCross &&
            (std::abs(pt.x - down_.x) > GetSystemMetrics(SM_CXDRAG) || std::abs(pt.y - down_.y) > GetSystemMetrics(SM_CYDRAG))) {
            Drag(pressed_);
            return true;
        }
        if (const int h = HitAt(pt); h != hover_) {
            hover_ = h;
            sel_ = kNone;
            surface_.Invalidate();
        }
        return true;
    }
    case WM_MOUSELEAVE:
        tracking_ = false;
        hover_ = kNone;
        surface_.Invalidate();
        return true;
    case WM_MOUSEWHEEL:
        if (scroll_.Wheel(GET_WHEEL_DELTA_WPARAM(w), kDeskRow, ClockMs()))
            surface_.Invalidate();
        return true;
    case WM_LBUTTONDOWN:
        pressed_ = HitAt(pt);
        down_ = pt;
        surface_.Invalidate();
        return true;
    case WM_LBUTTONUP: {
        const int was = pressed_;
        pressed_ = kNone;
        surface_.Invalidate();
        if (was != kNone && HitAt(pt) == was)
            Click(was);
        return true;
    }
    case WM_RBUTTONUP: {
        const int h = HitAt(pt);
        Menu(h >= kCross ? h - kCross : h, surface_.ContentToScreen(pt));
        return true;
    }
    case WM_KEYDOWN: return Key(w);
    default: return false;
    }
}

bool WorkDeskPanel::Key(WPARAM key)
{
    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const int n = int(items_.size()), at = sel_ >= 0 ? sel_ : hover_ >= 0 && hover_ < n ? hover_ : kNone;
    const int step = key == VK_LEFT ? -1 : key == VK_RIGHT ? 1 : key == VK_UP ? -kDeskColumns : key == VK_DOWN ? kDeskColumns : 0;
    if (key == VK_ESCAPE)
        Close();
    else if (ctrl && key == 'V')
        Click(kPaste);
    else if (ctrl && key == 'Z' && undo_)
        Click(kUndo);
    else if (step && n) {
        sel_ = sel_ < 0 ? 0 : std::clamp(sel_ + step, 0, n - 1);
        const float top = float(sel_ / kDeskColumns) * kDeskRow;
        scroll_.Reveal(top, top + kDeskRow);
    } else if (at != kNone && ((ctrl && key == 'C') || key == VK_SPACE)) {
        if (onCopy)
            onCopy(DeskItem(items_[size_t(at)]));
    } else if (at != kNone && key == VK_RETURN) {
        if (onOpen)
            onOpen(DeskItem(items_[size_t(at)]));
    } else if (at != kNone && key == VK_DELETE) {
        Click(kCross + at);
    } else {
        return false;
    }
    surface_.Invalidate();
    return true;
}

} // namespace wuyou
