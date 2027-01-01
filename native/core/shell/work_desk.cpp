#include "shell/work_desk.h"

#include "localization.h"
#include "log.h"
#include "settings.h"
#include "shell/shell_icon.h"

#include <ntsecapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wincodec.h>
#include <winrt/base.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <set>
#include <utility>

namespace wuyou {

namespace {

namespace fs = std::filesystem;
constexpr size_t kTextSeen = 600;            // characters of a text that the panel gets
constexpr DWORD kSettleMs = 120;             // a file is written in several steps: one look for all of them
constexpr size_t kMost = 400;                // more is not looked at
constexpr size_t kPictures = 80;             // so many of the newest have their picture read and kept

int64_t Ticks(const FILETIME& t) { return (int64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime; }

// When the system started: less exact, for where Windows does not say more.
int64_t StartedAt()
{
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    return Ticks(now) - int64_t(GetTickCount64()) * 10'000;
}

// When this user signed in to Windows. A fast start of Windows is no start of the system, but always another sign-in.
int64_t SignedInAt()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return StartedAt();
    TOKEN_STATISTICS ts{};
    DWORD n = 0;
    const BOOL ok = GetTokenInformation(token, TokenStatistics, &ts, sizeof ts, &n);
    CloseHandle(token);
    PSECURITY_LOGON_SESSION_DATA data = nullptr;
    if (!ok || LsaGetLogonSessionData(&ts.AuthenticationId, &data) < 0 || !data)
        return StartedAt();
    const int64_t at = data->LogonTime.QuadPart;
    LsaFreeReturnBuffer(data);
    return at ? at : StartedAt();
}

std::wstring Lower(std::wstring_view s)
{
    std::wstring out(s);
    std::ranges::transform(out, out.begin(), [](wchar_t c) { return wchar_t(towlower(c)); });
    return out;
}

std::wstring TextOf(const std::wstring& path)
{
    std::ifstream in(fs::path(path), std::ios::binary);
    std::string bytes(kTextSeen * 4, '\0');
    in.read(bytes.data(), std::streamsize(bytes.size()));
    bytes.resize(size_t(in.gcount()));
    if (bytes.starts_with("\xEF\xBB\xBF"))
        bytes.erase(0, 3);
    std::wstring out(bytes.size(), L'\0');
    const int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(bytes.size()), out.data(), int(out.size()));
    out.resize(size_t(std::max(n, 0)));
    if (out.size() > kTextSeen)
        out.resize(kTextSeen);
    return out;
}

bool WriteAll(const std::wstring& path, const void* data, size_t size)
{
    std::ofstream out(fs::path(path), std::ios::binary | std::ios::trunc);
    out.write(static_cast<const char*>(data), std::streamsize(size));
    out.close();
    return bool(out);
}

// A packed bitmap as a file's bytes: with the header a .bmp has, any decoder reads it.
std::vector<uint8_t> AsBmp(const std::vector<uint8_t>& dib)
{
    if (dib.size() < sizeof(BITMAPINFOHEADER))
        return {};
    BITMAPINFOHEADER h{};
    memcpy(&h, dib.data(), sizeof h);
    if (h.biSize < sizeof h || h.biSize > dib.size())
        return {};
    size_t colours = h.biClrUsed;
    if (!colours && h.biBitCount <= 8)
        colours = size_t(1) << h.biBitCount;
    const size_t masks = h.biSize == sizeof h && h.biCompression == BI_BITFIELDS ? 12 : 0;
    const size_t at = h.biSize + masks + colours * 4;
    if (at >= dib.size())
        return {};
    BITMAPFILEHEADER f{};
    f.bfType = 0x4D42;
    f.bfSize = DWORD(sizeof f + dib.size());
    f.bfOffBits = DWORD(sizeof f + at);
    std::vector<uint8_t> out(sizeof f + dib.size());
    memcpy(out.data(), &f, sizeof f);
    memcpy(out.data() + sizeof f, dib.data(), dib.size());
    return out;
}

bool SaveAsPng(const std::vector<uint8_t>& dib, const std::wstring& path)
{
    std::vector<uint8_t> bmp = AsBmp(dib);
    if (bmp.empty())
        return false;
    winrt::com_ptr<IWICImagingFactory> wic;
    winrt::com_ptr<IWICStream> in, out;
    winrt::com_ptr<IWICBitmapDecoder> decoder;
    winrt::com_ptr<IWICBitmapFrameDecode> frame;
    winrt::com_ptr<IWICFormatConverter> plain;
    winrt::com_ptr<IWICBitmapEncoder> encoder;
    winrt::com_ptr<IWICBitmapFrameEncode> page;
    UINT w = 0, h = 0;
    WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR; // a screenshot has no transparent parts; its fourth byte is often empty
    return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.put()))) &&
           SUCCEEDED(wic->CreateStream(in.put())) && SUCCEEDED(in->InitializeFromMemory(bmp.data(), DWORD(bmp.size()))) &&
           SUCCEEDED(wic->CreateDecoderFromStream(in.get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.put())) &&
           SUCCEEDED(decoder->GetFrame(0, frame.put())) && SUCCEEDED(frame->GetSize(&w, &h)) && SUCCEEDED(wic->CreateFormatConverter(plain.put())) &&
           SUCCEEDED(plain->Initialize(frame.get(), format, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
           SUCCEEDED(wic->CreateStream(out.put())) && SUCCEEDED(out->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
           SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put())) &&
           SUCCEEDED(encoder->Initialize(out.get(), WICBitmapEncoderNoCache)) && SUCCEEDED(encoder->CreateNewFrame(page.put(), nullptr)) &&
           SUCCEEDED(page->Initialize(nullptr)) && SUCCEEDED(page->SetSize(w, h)) && SUCCEEDED(page->SetPixelFormat(&format)) &&
           SUCCEEDED(page->WriteSource(plain.get(), nullptr)) && SUCCEEDED(page->Commit()) && SUCCEEDED(encoder->Commit());
}

// Breaks a copy off when WuYou ends: nobody waits for the rest of a film.
struct CopyBreaker : winrt::implements<CopyBreaker, IFileOperationProgressSink> {
    const std::atomic<bool>& leaving;
    explicit CopyBreaker(const std::atomic<bool>& l) : leaving(l) {}
    HRESULT Go() const { return leaving ? HRESULT_FROM_WIN32(ERROR_CANCELLED) : S_OK; }
    HRESULT __stdcall StartOperations() override { return S_OK; }
    HRESULT __stdcall FinishOperations(HRESULT) override { return S_OK; }
    HRESULT __stdcall PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT __stdcall PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT __stdcall PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT __stdcall PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT __stdcall PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return Go(); }
    HRESULT __stdcall PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT __stdcall PreDeleteItem(DWORD, IShellItem*) override { return S_OK; }
    HRESULT __stdcall PostDeleteItem(DWORD, IShellItem*, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT __stdcall PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
    HRESULT __stdcall PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
    HRESULT __stdcall UpdateProgress(UINT, UINT) override { return Go(); }
    HRESULT __stdcall ResetTimer() override { return S_OK; }
    HRESULT __stdcall PauseTimer() override { return S_OK; }
    HRESULT __stdcall ResumeTimer() override { return S_OK; }
};

// Copies with the shell, as Explorer does: folders, and what is no file on a drive. Without a window of its own.
bool CopyInto(const std::vector<std::wstring>& paths, const std::wstring& folder, const std::atomic<bool>& leaving)
{
    winrt::com_ptr<IFileOperation> op;
    winrt::com_ptr<IShellItem> to;
    if (FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(op.put()))) ||
        FAILED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(to.put()))))
        return false;
    op->SetOperationFlags(FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOF_NOCONFIRMMKDIR | FOF_RENAMEONCOLLISION);
    bool any = false;
    DWORD sink = 0;
    for (const auto& p : paths) {
        winrt::com_ptr<IShellItem> from;
        if (SUCCEEDED(SHCreateItemFromParsingName(p.c_str(), nullptr, IID_PPV_ARGS(from.put()))))
            any |= SUCCEEDED(op->CopyItem(from.get(), to.get(), nullptr, nullptr));
    }
    BOOL stopped = FALSE;
    op->Advise(winrt::make<CopyBreaker>(leaving).get(), &sink);
    return any && SUCCEEDED(op->PerformOperations()) && SUCCEEDED(op->GetAnyOperationsAborted(&stopped)) && !stopped;
}

} // namespace

DeskKind DeskKindOf(std::wstring_view name, bool folder)
{
    if (folder)
        return DeskKind::Folder;
    const size_t dot = name.rfind(L'.');
    const std::wstring ext = dot == std::wstring_view::npos ? std::wstring{} : Lower(name.substr(dot));
    static constexpr std::array<std::wstring_view, 12> kPictures{L".png", L".jpg", L".jpeg", L".heic", L".heif", L".webp",
                                                                 L".gif", L".bmp", L".tif",  L".tiff", L".avif", L".dng"};
    if (std::ranges::find(kPictures, ext) != kPictures.end())
        return DeskKind::Picture;
    return ext == L".txt" ? DeskKind::Text : DeskKind::File;
}

std::wstring DeskTextName(std::wstring_view text)
{
    std::wstring out;
    for (const wchar_t c : text) {
        if (out.size() >= 40 || ((c == L'\n' || c == L'\r') && !out.empty()))
            break;
        if (c < 32 || std::wstring_view(L"<>:\"/\\|?*").find(c) != std::wstring_view::npos || (out.empty() && (iswspace(c) || c == L'.')))
            continue;
        out += c;
    }
    if (!out.empty() && IS_HIGH_SURROGATE(out.back()))
        out.pop_back();
    while (!out.empty() && (iswspace(out.back()) || out.back() == L'.'))
        out.pop_back();
    return out;
}

std::wstring DeskFreeName(const std::wstring& name, const std::function<bool(const std::wstring&)>& taken)
{
    const size_t dot = name.rfind(L'.');
    const std::wstring stem = name.substr(0, dot), ext = dot == std::wstring::npos ? std::wstring{} : name.substr(dot);
    std::wstring out = name;
    for (int n = 2; taken(out) && n < 10000; ++n)
        out = stem + L" (" + std::to_wstring(n) + L")" + ext;
    return out;
}

WorkDesk::WorkDesk(HWND notify, UINT msg, std::wstring folder, int picturePx)
    : notify_(notify),
      msg_(msg),
      folder_(folder.empty() ? DataDirectory() + L"\\WorkDesk" : std::move(folder)),
      picturePx_(picturePx),
      changed_(CreateEventW(nullptr, FALSE, FALSE, nullptr)),
      thread_([this] { Run(); })
{
}

WorkDesk::~WorkDesk()
{
    Forget();
    leaving_ = true;
    {
        const std::lock_guard lock(mutex_);
        stop_ = true;
    }
    SetEvent(changed_);
    thread_.join();
    CloseHandle(changed_);
}

void WorkDesk::Do(std::function<void()> job)
{
    {
        const std::lock_guard lock(mutex_);
        jobs_.push_back(std::move(job));
    }
    SetEvent(changed_);
}

void WorkDesk::Wait()
{
    std::unique_lock lock(mutex_);
    idle_.wait(lock, [this] { return jobs_.empty() && !working_; });
}

void WorkDesk::SetActive(bool on)
{
    {
        const std::lock_guard lock(mutex_);
        if (active_ == on)
            return;
        active_ = on;
    }
    Do([this, on] {
        if (!on) {
            {
                const std::lock_guard lock(mutex_);
                items_.clear();
            }
            pictures_.clear();
            return;
        }
        EmptyIfOld();
        Read();
    });
}

void WorkDesk::EmptyIfOld()
{
    const std::wstring mark = folder_ + L".since";
    int64_t then = 0;
    std::ifstream(fs::path(mark)) >> then;
    const int64_t now = SignedInAt();
    std::error_code ec;
    if (!SameSignIn(then, now)) {
        const bool had = fs::exists(folder_, ec) && !fs::is_empty(folder_, ec);
        fs::remove_all(folder_, ec);
        if (had)
            Log(L"workdesk: emptied, Windows was signed in to anew%s", ec ? L" (not all of it could be deleted)" : L"");
    }
    fs::remove_all(GoneFolder(), ec);
    fs::create_directories(folder_, ec);
    std::ofstream(fs::path(mark), std::ios::trunc) << now;
}

std::wstring WorkDesk::FreePath(const std::wstring& name) const
{
    std::error_code ec;
    fs::create_directories(folder_, ec); // someone may have deleted it
    return folder_ + L"\\" + DeskFreeName(name, [this, &ec](const std::wstring& n) { return fs::exists(fs::path(folder_ + L"\\" + n), ec); });
}

bool WorkDesk::CopyFileHere(const std::wstring& from)
{
    const std::wstring to = FreePath(fs::path(from).filename().wstring()), part = to + L".part"; // not shown until it is whole
    auto go = [](LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD, HANDLE, HANDLE, void* leaving) -> DWORD {
        return static_cast<const std::atomic<bool>*>(leaving)->load() ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
    };
    if (!CopyFileExW(from.c_str(), part.c_str(), go, &leaving_, nullptr, COPY_FILE_ALLOW_DECRYPTED_DESTINATION)) {
        const DWORD error = GetLastError();
        DeleteFileW(part.c_str());
        Log(L"workdesk: a file could not be copied (%lu)", error);
        return false;
    }
    SetFileAttributesW(part.c_str(), FILE_ATTRIBUTE_NORMAL); // a read-only one can be deleted here, too
    return MoveFileW(part.c_str(), to.c_str()) != FALSE;
}

void WorkDesk::AddFiles(std::vector<std::wstring> paths)
{
    // what is here already stays where it is: dropped back onto WorkDesk, it is not doubled
    std::erase_if(paths, [this](const std::wstring& p) { return Lower(fs::path(p).parent_path().wstring()) == Lower(folder_); });
    if (paths.empty())
        return;
    {
        const std::lock_guard lock(mutex_);
        ++coming_;
    }
    PostMessageW(notify_, msg_, 0, 0);
    Do([this, paths = std::move(paths)] {
        std::vector<std::wstring> others; // folders, and what only the shell can copy
        bool ok = true;
        for (const auto& p : paths) {
            const DWORD a = GetFileAttributesW(p.c_str());
            if (a == INVALID_FILE_ATTRIBUTES || (a & FILE_ATTRIBUTE_DIRECTORY))
                others.push_back(p);
            else
                ok &= CopyFileHere(p);
        }
        if (!others.empty()) {
            std::error_code ec;
            fs::create_directories(folder_, ec);
            ok &= CopyInto(others, folder_, leaving_);
        }
        Log(L"workdesk: %zu dropped, %s", paths.size(), ok ? L"copied" : L"not all could be copied");
        {
            const std::lock_guard lock(mutex_);
            --coming_;
        }
        Read();
    });
}

void WorkDesk::AddText(std::wstring text)
{
    if (std::ranges::all_of(text, [](wchar_t c) { return iswspace(c) != 0; }))
        return;
    std::wstring name = DeskTextName(text);
    if (name.empty())
        name = Tr(L"Text");
    std::string bytes(size_t(WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), bytes.data(), int(bytes.size()), nullptr, nullptr);
    AddBytes(name + L".txt", std::vector<uint8_t>(bytes.begin(), bytes.end()));
}

void WorkDesk::AddBytes(std::wstring name, std::vector<uint8_t> bytes)
{
    Do([this, name = std::move(name), bytes = std::move(bytes)] {
        const std::wstring path = FreePath(name);
        if (!WriteAll(path, bytes.data(), bytes.size()))
            Log(L"workdesk: a file could not be written (%lu)", GetLastError());
        Read();
    });
}

void WorkDesk::AddBitmap(std::wstring name, std::vector<uint8_t> dib)
{
    Do([this, name = std::move(name), dib = std::move(dib)] {
        const std::wstring path = FreePath(name);
        if (!SaveAsPng(dib, path)) {
            Log(L"workdesk: a picture could not be read");
            DeleteFileW(path.c_str());
        }
        Read();
    });
}

void WorkDesk::BinSavedShots(FILETIME at)
{
    Do([at] {
        PWSTR known = nullptr;
        winrt::com_ptr<IFileOperation> op;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_Screenshots, 0, nullptr, &known)))
            return;
        const std::wstring folder = known;
        CoTaskMemFree(known);
        if (FAILED(CoCreateInstance(CLSID_FileOperation, nullptr, CLSCTX_ALL, IID_PPV_ARGS(op.put()))) ||
            FAILED(op->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI)))
            return;
        WIN32_FIND_DATAW fd{};
        int n = 0;
        const HANDLE h = FindFirstFileW((folder + L"\\*.png").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE)
            return;
        do {
            winrt::com_ptr<IShellItem> item;
            if (SavedWithShot(Ticks(fd.ftCreationTime), Ticks(at)) &&
                SUCCEEDED(SHCreateItemFromParsingName((folder + L"\\" + fd.cFileName).c_str(), nullptr, IID_PPV_ARGS(item.put()))) &&
                SUCCEEDED(op->DeleteItem(item.get(), nullptr)))
                ++n;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
        if (n)
            Log(L"workdesk: %d saved screenshot(s) to the recycle bin%s", n, SUCCEEDED(op->PerformOperations()) ? L"" : L" failed");
    });
}

void WorkDesk::RemoveAll(const std::vector<std::wstring>& paths)
{
    {
        const std::lock_guard lock(mutex_);
        std::erase_if(items_, [&](const DeskItem& i) { return std::ranges::find(paths, i.path) != paths.end(); });
        undo_ = true;
    }
    PostMessageW(notify_, msg_, 0, 0);
    Do([this, paths] {
        std::error_code ec;
        fs::remove_all(GoneFolder(), ec);
        fs::create_directories(GoneFolder(), ec);
        for (const auto& p : paths) {
            fs::rename(p, fs::path(GoneFolder()) / fs::path(p).filename(), ec);
            if (ec)
                Log(L"workdesk: one could not be removed, another program has it open (%d)", ec.value());
        }
        Read();
    });
}

void WorkDesk::Remove(const std::wstring& path) { RemoveAll({path}); }

void WorkDesk::Clear()
{
    std::vector<std::wstring> all;
    for (const auto& i : Latest())
        all.push_back(i.path);
    if (!all.empty())
        RemoveAll(all);
}

void WorkDesk::Undo()
{
    {
        const std::lock_guard lock(mutex_);
        if (!undo_)
            return;
        undo_ = false;
    }
    Do([this] {
        std::error_code ec;
        std::vector<fs::path> back;
        for (const auto& e : fs::directory_iterator(GoneFolder(), ec))
            back.push_back(e.path());
        for (const auto& p : back) {
            fs::rename(p, FreePath(p.filename().wstring()), ec);
        }
        Read();
    });
}

bool WorkDesk::CanUndo() const
{
    const std::lock_guard lock(mutex_);
    return undo_;
}

void WorkDesk::Forget()
{
    {
        const std::lock_guard lock(mutex_);
        if (!undo_)
            return;
        undo_ = false;
    }
    Do([this] {
        std::error_code ec;
        fs::remove_all(GoneFolder(), ec);
    });
}

std::vector<DeskItem> WorkDesk::Latest() const
{
    const std::lock_guard lock(mutex_);
    return items_;
}

int WorkDesk::Coming() const
{
    const std::lock_guard lock(mutex_);
    return coming_;
}

// What is in the folder, the worker's. First the names, then each picture as it is read.
void WorkDesk::Read()
{
    std::vector<DeskItem> now;
    std::map<std::wstring, int64_t> written;
    WIN32_FIND_DATAW fd{};
    const HANDLE h = FindFirstFileExW((folder_ + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            const std::wstring name = fd.cFileName;
            if (name == L"." || name == L".." || name.ends_with(L".part") || (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) || now.size() >= kMost)
                continue;
            const bool folder = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            DeskItem i{.path = folder_ + L"\\" + name, .name = name, .kind = DeskKindOf(name, folder)};
            i.bytes = folder ? 0 : (uint64_t(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
            i.added = Ticks(fd.ftCreationTime);
            written[i.path] = Ticks(fd.ftLastWriteTime);
            now.push_back(std::move(i));
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::ranges::sort(now, [](const DeskItem& a, const DeskItem& b) { return a.added != b.added ? a.added > b.added : a.path < b.path; });
    std::erase_if(pictures_, [&](const auto& p) { return !written.contains(p.first) || written[p.first] != p.second.first; });
    for (auto& i : now) {
        if (i.kind == DeskKind::Text)
            i.text = TextOf(i.path);
        if (const auto it = pictures_.find(i.path); it != pictures_.end())
            i.picture = it->second.second;
    }
    bool came = false;
    {
        const std::lock_guard lock(mutex_);
        if (!active_)
            return;
        std::set<std::wstring> had;
        for (const auto& i : items_)
            had.insert(i.path);
        came = std::ranges::any_of(now, [&](const DeskItem& i) { return !had.contains(i.path); });
        items_ = now;
    }
    PostMessageW(notify_, msg_, 0, came ? 1 : 0);
    if (now.size() > kPictures)
        now.resize(kPictures);
    for (const auto& i : now) {
        if (i.picture || i.kind == DeskKind::Text)
            continue;
        IconImage image;
        if (!LoadShellPicture(i.path, picturePx_, image))
            continue;
        auto shared = std::make_shared<const IconImage>(std::move(image));
        pictures_[i.path] = {written[i.path], shared};
        {
            const std::lock_guard lock(mutex_);
            if (const auto it = std::ranges::find(items_, i.path, &DeskItem::path); it != items_.end())
                it->picture = shared;
            if (!jobs_.empty() || stop_) // something newer waits; the rest is read after it
                break;
        }
        PostMessageW(notify_, msg_, 0, 0);
    }
}

void WorkDesk::Run()
{
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
    HANDLE watch = INVALID_HANDLE_VALUE;
    for (;;) {
        std::function<void()> job;
        bool active = false;
        {
            const std::lock_guard lock(mutex_);
            if (jobs_.empty()) {
                if (stop_)
                    break;
                idle_.notify_all();
            } else {
                job = std::move(jobs_.front());
                jobs_.pop_front();
                working_ = true;
            }
            active = active_;
        }
        if (job) {
            job();
            const std::lock_guard lock(mutex_);
            working_ = false;
            continue;
        }
        if (active && watch == INVALID_HANDLE_VALUE)
            watch = FindFirstChangeNotificationW(folder_.c_str(), FALSE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE);
        else if (!active && watch != INVALID_HANDLE_VALUE)
            FindCloseChangeNotification(std::exchange(watch, INVALID_HANDLE_VALUE));
        const std::array<HANDLE, 2> on{changed_, watch};
        // an apartment's thread answers messages while it waits
        const DWORD n = watch == INVALID_HANDLE_VALUE ? 1 : 2;
        const DWORD got = MsgWaitForMultipleObjects(n, on.data(), FALSE, INFINITE, QS_ALLINPUT);
        if (got == WAIT_OBJECT_0 + 1 && n == 2) {
            WaitForSingleObject(changed_, kSettleMs);
            FindNextChangeNotification(watch);
            Read();
            SetEvent(changed_); // what was asked for meanwhile
        } else if (got == WAIT_OBJECT_0 + n) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
                DispatchMessageW(&msg);
        } else if (got == WAIT_FAILED && watch != INVALID_HANDLE_VALUE) {
            FindCloseChangeNotification(std::exchange(watch, INVALID_HANDLE_VALUE)); // the folder is gone: made anew by the next SetActive
        }
    }
    if (watch != INVALID_HANDLE_VALUE)
        FindCloseChangeNotification(watch);
    if (com)
        CoUninitialize();
}

} // namespace wuyou
