#include "shell/desk_data.h"

#include "win32_path.h"

#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>

#include <algorithm>
#include <array>
#include <cwctype>
#include <filesystem>
#include <fstream>

namespace wuyou {

namespace {

constexpr UINT kMostFiles = 200;
constexpr uint64_t kMostBytes = 512ULL << 20; // of what has no file yet and is taken over in memory

UINT Format(const wchar_t* name) { return RegisterClipboardFormatW(name); }
UINT Descriptor() { return Format(CFSTR_FILEDESCRIPTORW); }
UINT Contents() { return Format(CFSTR_FILECONTENTS); }
UINT Png() { return Format(L"PNG"); }
UINT Ours() { return Format(L"WuYou.WorkDesk"); }

FORMATETC Of(UINT format, DWORD tymed = TYMED_HGLOBAL, LONG index = -1) { return {CLIPFORMAT(format), nullptr, DVASPECT_CONTENT, index, tymed}; }

std::vector<uint8_t> Bytes(HGLOBAL h)
{
    std::vector<uint8_t> out;
    if (const auto* p = static_cast<const uint8_t*>(h ? GlobalLock(h) : nullptr)) {
        out.assign(p, p + GlobalSize(h));
        GlobalUnlock(h);
    }
    return out;
}

std::wstring TextIn(HGLOBAL h)
{
    std::wstring out;
    if (const auto* p = static_cast<const wchar_t*>(h ? GlobalLock(h) : nullptr)) {
        out.assign(p, wcsnlen(p, GlobalSize(h) / sizeof(wchar_t)));
        GlobalUnlock(h);
    }
    return out;
}

std::vector<std::wstring> PathsIn(HGLOBAL h)
{
    std::vector<std::wstring> out;
    if (auto* drop = static_cast<HDROP>(h ? GlobalLock(h) : nullptr)) {
        const UINT n = std::min(DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0), kMostFiles);
        for (UINT i = 0; i < n; ++i) {
            std::wstring p(DragQueryFileW(drop, i, nullptr, 0) + 1, L'\0');
            p.resize(DragQueryFileW(drop, i, p.data(), UINT(p.size())));
            if (!p.empty())
                out.push_back(std::move(p));
        }
        GlobalUnlock(h);
    }
    return out;
}

bool Get(IDataObject* data, FORMATETC f, STGMEDIUM& m) { return data && SUCCEEDED(data->GetData(&f, &m)); }

std::vector<uint8_t> ReadStream(IStream* s)
{
    std::vector<uint8_t> out;
    std::array<uint8_t, 65536> part{};
    for (ULONG n = 0; SUCCEEDED(s->Read(part.data(), ULONG(part.size()), &n)) && n && out.size() < kMostBytes; n = 0)
        out.insert(out.end(), part.begin(), part.begin() + n);
    return out;
}

// What Explorer shows but is no file on a drive: in a phone at the cable, in a zip. Windows copies those itself, by name.
std::vector<std::wstring> ShellPaths(IDataObject* data)
{
    std::vector<std::wstring> out;
    winrt::com_ptr<IShellItemArray> items;
    DWORD n = 0;
    FORMATETC f = Of(Format(CFSTR_SHELLIDLIST));
    if (!data || data->QueryGetData(&f) != S_OK || FAILED(SHCreateShellItemArrayFromDataObject(data, IID_PPV_ARGS(items.put()))) || FAILED(items->GetCount(&n)))
        return out;
    for (DWORD i = 0; i < std::min<DWORD>(n, kMostFiles); ++i) {
        winrt::com_ptr<IShellItem> item, again;
        PWSTR name = nullptr;
        if (FAILED(items->GetItemAt(i, item.put())) || FAILED(item->GetDisplayName(SIGDN_DESKTOPABSOLUTEPARSING, &name)))
            continue;
        if (SUCCEEDED(SHCreateItemFromParsingName(name, nullptr, IID_PPV_ARGS(again.put()))))
            out.emplace_back(name);
        CoTaskMemFree(name);
    }
    return out;
}

// Files that exist only inside a program so far. Their names are only names here, never paths.
std::vector<DeskCargo::File> VirtualFiles(IDataObject* data)
{
    std::vector<DeskCargo::File> out;
    STGMEDIUM m{};
    if (!Get(data, Of(Descriptor()), m))
        return out;
    const std::vector<uint8_t> raw = Bytes(m.hGlobal);
    ReleaseStgMedium(&m);
    if (raw.size() < sizeof(FILEGROUPDESCRIPTORW))
        return out;
    const auto* group = reinterpret_cast<const FILEGROUPDESCRIPTORW*>(raw.data());
    const size_t most = (raw.size() - offsetof(FILEGROUPDESCRIPTORW, fgd)) / sizeof(FILEDESCRIPTORW);
    const UINT n = std::min({group->cItems, kMostFiles, UINT(most)});
    uint64_t sum = 0;
    for (UINT i = 0; i < n && sum < kMostBytes; ++i) {
        const FILEDESCRIPTORW& d = group->fgd[i];
        if ((d.dwFlags & FD_ATTRIBUTES) && (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            continue;
        const std::wstring full(d.cFileName, wcsnlen(d.cFileName, MAX_PATH));
        STGMEDIUM c{};
        if (!Get(data, Of(Contents(), TYMED_ISTREAM | TYMED_HGLOBAL, LONG(i)), c))
            continue;
        DeskCargo::File f{.name = full.substr(full.find_last_of(L"\\/:") + 1), .bytes = {}};
        f.bytes = c.tymed == TYMED_ISTREAM && c.pstm ? ReadStream(c.pstm) : Bytes(c.hGlobal);
        ReleaseStgMedium(&c);
        if ((d.dwFlags & FD_FILESIZE) && !d.nFileSizeHigh && d.nFileSizeLow < f.bytes.size())
            f.bytes.resize(d.nFileSizeLow); // a block of memory is often larger than what is in it
        std::erase_if(f.name, [](wchar_t ch) { return ch < 32 || std::wstring_view(L"<>\"/\\|?*").find(ch) != std::wstring_view::npos; });
        sum += f.bytes.size();
        if (!f.name.empty() && !f.bytes.empty())
            out.push_back(std::move(f));
    }
    return out;
}

HGLOBAL Global(const void* data, size_t size)
{
    const HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, size);
    if (void* p = h ? GlobalLock(h) : nullptr) {
        memcpy(p, data, size);
        GlobalUnlock(h);
    }
    return h;
}

HGLOBAL TextData(const std::wstring& text) { return Global(text.c_str(), (text.size() + 1) * sizeof(wchar_t)); }

HGLOBAL DropData(const std::wstring& path)
{
    std::vector<uint8_t> raw(sizeof(DROPFILES) + (path.size() + 2) * sizeof(wchar_t), 0);
    DROPFILES d{};
    d.pFiles = sizeof d;
    d.fWide = TRUE;
    memcpy(raw.data(), &d, sizeof d);
    memcpy(raw.data() + sizeof d, path.c_str(), path.size() * sizeof(wchar_t));
    return Global(raw.data(), raw.size());
}

// The picture as CF_DIB, for programs that take no files. Turned as its camera held it.
HGLOBAL PictureData(const std::wstring& path)
{
    winrt::com_ptr<IWICImagingFactory> wic;
    winrt::com_ptr<IWICBitmapDecoder> decoder;
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    winrt::com_ptr<IWICFormatConverter> plain;
    winrt::com_ptr<IWICBitmapFlipRotator> turned;
    winrt::com_ptr<IWICMetadataQueryReader> facts;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put()))) ||
        FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, decoder.put())) ||
        FAILED(decoder->GetFrame(0, frame.put())) || FAILED(wic->CreateFormatConverter(plain.put())) ||
        FAILED(plain->Initialize(frame.get(), GUID_WICPixelFormat32bppBGR, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
        return nullptr;
    WICBitmapTransformOptions turn = WICBitmapTransformRotate0;
    if (SUCCEEDED(frame->GetMetadataQueryReader(facts.put()))) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(facts->GetMetadataByName(L"/app1/ifd/{ushort=274}", &v)) && v.vt == VT_UI2)
            turn = v.uiVal == 3 ? WICBitmapTransformRotate180 : v.uiVal == 6 ? WICBitmapTransformRotate90 : v.uiVal == 8 ? WICBitmapTransformRotate270 : turn;
        PropVariantClear(&v);
    }
    UINT w = 0, h = 0;
    if (FAILED(wic->CreateBitmapFlipRotator(turned.put())) || FAILED(turned->Initialize(plain.get(), turn)) || FAILED(turned->GetSize(&w, &h)) || !w || !h ||
        uint64_t(w) * h > 120'000'000)
        return nullptr;
    const UINT row = w * 4;
    std::vector<uint8_t> px(size_t(row) * h);
    if (FAILED(turned->CopyPixels(nullptr, row, UINT(px.size()), px.data())))
        return nullptr;
    const HGLOBAL out = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + px.size());
    auto* p = static_cast<uint8_t*>(out ? GlobalLock(out) : nullptr);
    if (!p)
        return nullptr;
    BITMAPINFOHEADER b{};
    b.biSize = sizeof b;
    b.biWidth = LONG(w);
    b.biHeight = LONG(h);
    b.biPlanes = 1;
    b.biBitCount = 32;
    b.biSizeImage = DWORD(px.size());
    memcpy(p, &b, sizeof b);
    for (UINT y = 0; y < h; ++y) // from the bottom up, as every program reads it
        memcpy(p + sizeof b + size_t(row) * (h - 1 - y), px.data() + size_t(row) * y, row);
    GlobalUnlock(out);
    return out;
}

std::wstring WholeText(const std::wstring& path)
{
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    std::string bytes{std::istreambuf_iterator<char>(in), {}};
    if (bytes.starts_with("\xEF\xBB\xBF"))
        bytes.erase(0, 3);
    std::wstring out(bytes.size(), L'\0');
    out.resize(size_t(std::max(MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(bytes.size()), out.data(), int(out.size())), 0)));
    return out;
}

bool Open(HWND owner)
{
    for (int i = 0; i < 6; ++i) { // another program may have it open just now
        if (OpenClipboard(owner))
            return true;
        WaitForSingleObject(GetCurrentProcess(), 8);
    }
    return false;
}

// Windows owns it once the clipboard took it.
void Set(UINT format, HGLOBAL h)
{
    if (h && !SetClipboardData(format, h))
        GlobalFree(h);
}

void MarkOurs()
{
    const DWORD one = 1;
    Set(Ours(), Global(&one, sizeof one));
    Set(Format(CFSTR_PREFERREDDROPEFFECT), Global(&one, sizeof one)); // DROPEFFECT_COPY
}

} // namespace

bool CanTake(IDataObject* data)
{
    for (const UINT f : {UINT(CF_HDROP), Descriptor(), UINT(CF_UNICODETEXT), Png(), UINT(CF_DIB)}) {
        FORMATETC fe = Of(f);
        if (data && data->QueryGetData(&fe) == S_OK)
            return true;
    }
    return false;
}

DeskCargo Take(IDataObject* data)
{
    DeskCargo c;
    STGMEDIUM m{};
    if (Get(data, Of(CF_HDROP), m)) {
        c.paths = PathsIn(m.hGlobal);
        ReleaseStgMedium(&m);
    }
    if (c.Empty())
        c.paths = ShellPaths(data);
    if (c.Empty())
        c.files = VirtualFiles(data);
    if (c.Empty() && Get(data, Of(Png()), m)) {
        c.files.push_back({L"", Bytes(m.hGlobal)});
        ReleaseStgMedium(&m);
    }
    if (c.Empty() && Get(data, Of(CF_UNICODETEXT), m)) {
        c.text = TextIn(m.hGlobal);
        ReleaseStgMedium(&m);
    }
    if (c.Empty() && Get(data, Of(CF_DIB), m)) {
        c.dib = Bytes(m.hGlobal);
        ReleaseStgMedium(&m);
    }
    return c;
}

bool Put(WorkDesk& desk, DeskCargo cargo, const std::wstring& picture)
{
    if (cargo.Empty())
        return false;
    if (!cargo.paths.empty())
        desk.AddFiles(std::move(cargo.paths));
    for (auto& f : cargo.files)
        desk.AddBytes(f.name.empty() ? picture + L".png" : std::move(f.name), std::move(f.bytes));
    if (!cargo.dib.empty())
        desk.AddBitmap(picture + L".png", std::move(cargo.dib));
    if (!cargo.text.empty())
        desk.AddText(std::move(cargo.text));
    return true;
}

bool TakeClipboard(HWND owner, DeskCargo& cargo, bool picture)
{
    if (!Open(owner))
        return false;
    const auto image = [&] {
        if (const HANDLE h = GetClipboardData(Png()))
            cargo.files.push_back({L"", Bytes(h)});
        else if (const HANDLE d = GetClipboardData(CF_DIB))
            cargo.dib = Bytes(d);
    };
    if (picture)
        image();
    if (cargo.Empty()) {
        if (const HANDLE h = GetClipboardData(CF_HDROP))
            cargo.paths = PathsIn(h);
    }
    if (cargo.Empty()) {
        if (const HANDLE h = GetClipboardData(CF_UNICODETEXT))
            cargo.text = TextIn(h);
    }
    if (cargo.Empty())
        image();
    CloseClipboard();
    return true;
}

bool CopyTextToClipboard(HWND owner, const std::wstring& text)
{
    if (!Open(owner))
        return false;
    EmptyClipboard();
    Set(CF_UNICODETEXT, TextData(text));
    MarkOurs();
    CloseClipboard();
    return true;
}

bool CopyToClipboard(HWND owner, const DeskItem& item)
{
    if (item.kind == DeskKind::Text)
        return CopyTextToClipboard(owner, WholeText(item.path));
    const HGLOBAL picture = item.kind == DeskKind::Picture ? PictureData(item.path) : nullptr; // before it is opened: this takes a moment
    if (!Open(owner)) {
        GlobalFree(picture);
        return false;
    }
    EmptyClipboard();
    Set(CF_HDROP, DropData(item.path));
    Set(CF_DIB, picture);
    MarkOurs();
    CloseClipboard();
    return true;
}

winrt::com_ptr<IDataObject> DragOf(const DeskItem& item)
{
    winrt::com_ptr<IShellItem> shell;
    winrt::com_ptr<IDataObject> data;
    if (FAILED(SHCreateItemFromParsingName(item.path.c_str(), nullptr, IID_PPV_ARGS(shell.put()))) ||
        FAILED(shell->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(data.put()))))
        return nullptr;
    if (item.kind == DeskKind::Text) {
        FORMATETC f = Of(CF_UNICODETEXT);
        STGMEDIUM m{.tymed = TYMED_HGLOBAL, .hGlobal = TextData(WholeText(item.path)), .pUnkForRelease = nullptr};
        if (FAILED(data->SetData(&f, &m, TRUE)))
            ReleaseStgMedium(&m);
    }
    return data;
}

ClipboardTrace LookAtClipboard()
{
    ClipboardTrace t;
    const auto has = [](UINT f) { return IsClipboardFormatAvailable(f) != FALSE; };
    t.picture = has(CF_DIB) || has(CF_BITMAP) || has(Png());
    t.files = has(CF_HDROP) || has(Descriptor());
    t.text = has(CF_UNICODETEXT);
    t.page = has(Format(L"HTML Format")) || has(Format(L"Rich Text Format"));
    t.shy = has(Format(L"ExcludeClipboardContentFromMonitorProcessing")) || has(Format(L"Clipboard Viewer Ignore"));
    t.here = t.shy || has(Format(L"CanUploadToCloudClipboard")) || has(Format(L"CanIncludeInClipboardHistory")); // put there to say no
    t.ours = has(Ours());
    if (const HWND h = GetClipboardOwner()) {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        const std::wstring path = pid ? BestEffortProcessImagePath(pid) : std::wstring{};
        t.program = path.substr(path.find_last_of(L'\\') + 1);
    }
    return t;
}

bool IsScreenshot(const ClipboardTrace& t)
{
    if (!t.picture || t.shy || t.ours)
        return false;
    // those that do nothing else may add the file they saved
    static constexpr std::array<std::wstring_view, 8> kTools{L"snippingtool.exe", L"screenclippinghost.exe", L"screensketch.exe", L"sharex.exe",
                                                             L"greenshot.exe",    L"lightshot.exe",          L"flameshot.exe",    L"picpick.exe"};
    static constexpr std::array<std::wstring_view, 4> kOthers{L"", L"explorer.exe", L"csrss.exe", L"winlogon.exe"};
    std::wstring p = t.program;
    std::ranges::transform(p, p.begin(), [](wchar_t c) { return wchar_t(towlower(c)); });
    return std::ranges::find(kTools, p) != kTools.end() || (!t.files && !t.text && !t.page && std::ranges::find(kOthers, p) != kOthers.end());
}

} // namespace wuyou
