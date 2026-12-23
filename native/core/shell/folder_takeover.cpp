#include "shell/folder_takeover.h"

#include "log.h"
#include "shell/files_program.h"
#include "shell/shell_taskbar.h"
#include "shell/stage_veil.h"

#include <objbase.h> // before exdisp.h, which does not bring `interface` along

#include <dwmapi.h>
#include <exdisp.h>
#include <servprov.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <winrt/base.h>

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_set>

namespace wuyou {

namespace {

constexpr wchar_t kFolderClass[] = L"CabinetWClass";
constexpr std::chrono::milliseconds kLookEvery{30};
constexpr ULONGLONG kCloseMs = 3000;   // for the window to go
constexpr DWORD kLeaveMs = 1500;       // for the worker to end

struct Takeover {
    std::mutex lock;
    std::condition_variable wake;
    bool stop = false;
    std::deque<HWND> waiting;
    std::unordered_set<HWND> taken;   // being looked at or closed
    std::unordered_set<HWND> theirs;  // Explorer's: open before, or left to it
    HWND notify = nullptr;
    UINT msg = 0;
    winrt::handle worker;

    // False: to stop.
    bool Pause()
    {
        std::unique_lock guard(lock);
        return !wake.wait_for(guard, kLookEvery, [this] { return stop; });
    }
};

std::shared_ptr<Takeover> g_takeover; // the UI thread's

struct CoFree {
    void operator()(void* p) const { CoTaskMemFree(p); }
};

struct IdFree {
    using pointer = PIDLIST_ABSOLUTE; // __unaligned, which a plain pointer to the list is not
    void operator()(pointer id) const { ILFree(id); }
};

bool Seen(HWND window)
{
    DWORD cloak = 0;
    DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloak, sizeof(cloak));
    return IsWindowVisible(window) && !cloak;
}

std::wstring PathOf(IShellItem* item)
{
    PWSTR text = nullptr;
    if (!item || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &text)))
        return {};
    const std::unique_ptr<wchar_t, CoFree> path(text);
    return path.get();
}

struct FolderShown {
    bool known = false;
    std::wstring folder, item; // empty: not an ordinary folder; nothing marked
};

FolderShown Read(IFolderView* view)
{
    FolderShown shown;
    winrt::com_ptr<IPersistFolder2> persist;
    PIDLIST_ABSOLUTE raw = nullptr;
    if (FAILED(view->GetFolder(IID_PPV_ARGS(persist.put()))) || !persist || FAILED(persist->GetCurFolder(&raw)) || !raw)
        return shown;
    const std::unique_ptr<ITEMIDLIST, IdFree> id(raw);
    shown.known = true;
    winrt::com_ptr<IShellItem> folder;
    SFGAOF kind = 0;
    constexpr SFGAOF kAsked = SFGAO_FILESYSTEM | SFGAO_FOLDER | SFGAO_STREAM; // a stream: a ZIP file shown as a folder
    if (FAILED(SHCreateItemFromIDList(id.get(), IID_PPV_ARGS(folder.put()))) || FAILED(folder->GetAttributes(kAsked, &kind)) ||
        (kind & kAsked) != (SFGAO_FILESYSTEM | SFGAO_FOLDER))
        return shown;
    shown.folder = PathOf(folder.get());
    int marked = 0;
    winrt::com_ptr<IShellItemArray> items;
    winrt::com_ptr<IShellItem> item;
    if (SUCCEEDED(view->ItemCount(SVGIO_SELECTION, &marked)) && marked > 0 && SUCCEEDED(view->Items(SVGIO_SELECTION, IID_PPV_ARGS(items.put()))) && items &&
        SUCCEEDED(items->GetItemAt(0, item.put())))
        shown.item = PathOf(item.get());
    return shown;
}

FolderShown Look(HWND window)
{
    winrt::com_ptr<IShellWindows> windows;
    long count = 0;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(windows.put()))) || !windows ||
        FAILED(windows->get_Count(&count)))
        return {};
    for (long i = count - 1; i >= 0; --i) { // the newest is one of the last
        VARIANT index{};
        index.vt = VT_I4;
        index.lVal = i;
        winrt::com_ptr<IDispatch> entry;
        if (windows->Item(index, entry.put()) != S_OK || !entry)
            continue;
        const auto browser = entry.try_as<IWebBrowserApp>();
        const auto services = entry.try_as<IServiceProvider>();
        SHANDLE_PTR handle = 0;
        if (!browser || !services || FAILED(browser->get_HWND(&handle)) || reinterpret_cast<HWND>(handle) != window)
            continue;
        winrt::com_ptr<IShellBrowser> shell;
        winrt::com_ptr<IShellView> view;
        if (FAILED(services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(shell.put()))) || !shell || FAILED(shell->QueryActiveShellView(view.put())) ||
            !view)
            return {};
        const auto folder = view.try_as<IFolderView>();
        return folder ? Read(folder.get()) : FolderShown{};
    }
    return {};
}

// True: the file manager shows it, and the window is gone.
bool TakeOver(Takeover& self, HWND window)
{
    const ULONGLONG came = GetTickCount64();
    ULONGLONG knownAt = 0;
    FolderShown shown;
    for (;;) {
        if (!IsWindow(window))
            return false;
        stage_veil::On(window);
        if (ShellResponsive(window, 150, false))
            if (FolderShown now = Look(window); now.known)
                shown = std::move(now);
        const ULONGLONG now = GetTickCount64();
        if (shown.known && !knownAt)
            knownAt = now;
        const FolderVerdict verdict = JudgeFolderWindow({.known = shown.known,
                                                         .folder = !shown.folder.empty(),
                                                         .selected = !shown.item.empty(),
                                                         .ageMs = now - came,
                                                         .knownMs = knownAt ? now - knownAt : 0});
        if (verdict == FolderVerdict::Take)
            break;
        if (verdict == FolderVerdict::Leave || !self.Pause())
            return false;
    }
    if (FilesProgram().empty())
        return false;
    if (shown.item.empty())
        OpenInFilesProgram(shown.folder);
    else
        ShowItemInFolder(shown.item);
    PostMessageW(window, WM_CLOSE, 0, 0);
    Log(L"files: a folder another program opened in File Explorer is shown in the file manager (%s)",
        shown.item.empty() ? L"no file marked" : L"with its file");
    for (const ULONGLONG until = GetTickCount64() + kCloseMs; GetTickCount64() < until && self.Pause();)
        if (!IsWindow(window) || !Seen(window))
            break;
    const bool gone = !IsWindow(window) || !Seen(window);
    if (gone && IsWindow(window))
        stage_veil::Off(window); // kept by Explorer for its next folder
    return gone;
}

void Work(const std::shared_ptr<Takeover>& self)
{
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (;;) {
        HWND window = nullptr;
        {
            std::unique_lock guard(self->lock);
            self->wake.wait(guard, [&] { return self->stop || !self->waiting.empty(); });
            if (self->waiting.empty())
                break;
            window = self->waiting.front();
            self->waiting.pop_front();
        }
        const bool gone = TakeOver(*self, window);
        if (!gone)
            stage_veil::Off(window);
        {
            const std::lock_guard guard(self->lock);
            self->taken.erase(window);
            if (!gone)
                self->theirs.insert(window);
        }
        PostMessageW(self->notify, self->msg, gone, 0);
    }
    if (SUCCEEDED(com))
        CoUninitialize();
}

bool IsFolderWindow(HWND window)
{
    wchar_t cls[32] = {};
    return GetClassNameW(window, cls, int(std::size(cls))) && wcscmp(cls, kFolderClass) == 0;
}

} // namespace

bool FolderWindowTaken(HWND window, const wchar_t* cls)
{
    const std::shared_ptr<Takeover> self = g_takeover;
    if (!self || (cls ? wcscmp(cls, kFolderClass) != 0 : !IsFolderWindow(window)))
        return false;
    const std::lock_guard guard(self->lock);
    if (self->taken.contains(window))
        return true;
    if (self->theirs.contains(window) || !Seen(window))
        return false;
    std::erase_if(self->theirs, [](HWND h) { return !IsWindow(h); });
    self->taken.insert(window);
    self->waiting.push_back(window);
    self->wake.notify_all();
    return true;
}

void SetFolderTakeover(bool on, HWND notify, UINT msg)
{
    on = on && !FilesProgram().empty();
    if (on == bool(g_takeover))
        return;
    if (on) {
        g_takeover = std::make_shared<Takeover>();
        g_takeover->notify = notify, g_takeover->msg = msg;
        EnumWindows(
            [](HWND window, LPARAM l) -> BOOL {
                if (IsFolderWindow(window) && Seen(window))
                    reinterpret_cast<Takeover*>(l)->theirs.insert(window);
                return TRUE;
            },
            reinterpret_cast<LPARAM>(g_takeover.get()));
        auto own = std::make_unique<std::shared_ptr<Takeover>>(g_takeover); // it may outlast this one (see below)
        g_takeover->worker.attach(CreateThread(
            nullptr, 0,
            [](void* of) -> DWORD {
                const std::unique_ptr<std::shared_ptr<Takeover>> state(static_cast<std::shared_ptr<Takeover>*>(of));
                Work(*state);
                return 0;
            },
            own.get(), 0, nullptr));
        if (g_takeover->worker)
            static_cast<void>(own.release()); // the thread's
        else
            g_takeover.reset();
        return;
    }
    const std::shared_ptr<Takeover> self = std::move(g_takeover);
    g_takeover.reset();
    {
        const std::lock_guard guard(self->lock);
        self->stop = true;
    }
    self->wake.notify_all();
    if (WaitForSingleObject(self->worker.get(), kLeaveMs) != WAIT_OBJECT_0)
        Log(L"files: File Explorer does not answer; its folder window is left to itself");
}

} // namespace wuyou
