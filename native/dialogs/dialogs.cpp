// Windows' own classes for the open and save dialogs, for the programs of this user while WuYou runs: a program that asks
// for one gets WuYou's file manager. Everything it sets goes to the genuine dialog as well, which is what shows whenever
// something is asked for that ours cannot do, or ours fails. This library runs inside other programs, so it keeps to that.
#include "picker.h"

#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <new>

namespace {

using namespace wuyou::dialogs;

std::atomic<long> g_alive{0}; // objects and locks: until none is left, this library stays loaded

template<class T> void Drop(T*& p)
{
    if (T* was = std::exchange(p, nullptr))
        was->Release();
}

template<class T> void Keep(T*& to, T* from)
{
    if (from)
        from->AddRef();
    Drop(to);
    to = from;
}

HRESULT CopyText(const std::wstring& text, LPWSTR* out)
{
    if (!out)
        return E_POINTER;
    *out = static_cast<LPWSTR>(CoTaskMemAlloc((text.size() + 1) * sizeof(wchar_t)));
    if (!*out)
        return E_OUTOFMEMORY;
    memcpy(*out, text.c_str(), (text.size() + 1) * sizeof(wchar_t));
    return S_OK;
}

std::wstring PathOf(IShellItem* item)
{
    std::wstring path;
    if (LPWSTR text = nullptr; item && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &text)) && text) {
        path = text;
        CoTaskMemFree(text);
    }
    return path;
}

// Tells the shell about a file that is not there yet, so that it need not look.
class NewFile final : public IFileSystemBindData {
public:
    IFACEMETHODIMP QueryInterface(REFIID id, void** out) override
    {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        if (id != IID_IUnknown && id != __uuidof(IFileSystemBindData))
            return E_NOINTERFACE;
        *out = static_cast<IFileSystemBindData*>(this);
        AddRef();
        return S_OK;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return ULONG(++refs_); }
    IFACEMETHODIMP_(ULONG) Release() override
    {
        const long left = --refs_;
        if (!left)
            delete this;
        return ULONG(left);
    }
    IFACEMETHODIMP SetFindData(const WIN32_FIND_DATAW* data) override
    {
        data_ = *data;
        return S_OK;
    }
    IFACEMETHODIMP GetFindData(WIN32_FIND_DATAW* data) override
    {
        *data = data_;
        return S_OK;
    }

private:
    ~NewFile() = default;
    std::atomic<long> refs_{1};
    WIN32_FIND_DATAW data_ = [] {
        WIN32_FIND_DATAW data{};
        data.dwFileAttributes = FILE_ATTRIBUTE_NORMAL;
        return data;
    }();
};

IShellItem* ItemOf(const std::wstring& path)
{
    IShellItem* item = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))))
        return item;
    IBindCtx* context = nullptr;
    if (FAILED(CreateBindCtx(0, &context)))
        return nullptr;
    if (auto* file = new (std::nothrow) NewFile) {
        BIND_OPTS options{sizeof(options), 0, STGM_CREATE, 0};
        context->SetBindOptions(&options);
        wchar_t name[] = STR_FILE_SYS_BIND_DATA;
        if (SUCCEEDED(context->RegisterObjectParam(name, file)) && FAILED(SHCreateItemFromParsingName(path.c_str(), context, IID_PPV_ARGS(&item))))
            item = nullptr;
        file->Release();
    }
    context->Release();
    return item;
}

// The class as Windows has it for everybody, from its own library.
HRESULT GenuineClass(REFCLSID clsid, REFIID id, void** out)
{
    using GetClassObject = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**);
    wchar_t guid[64] = {}, path[MAX_PATH] = {};
    StringFromGUID2(clsid, guid, ARRAYSIZE(guid));
    DWORD size = sizeof(path);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, (std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + guid + L"\\InprocServer32").c_str(), nullptr, RRF_RT_REG_SZ, nullptr,
                     path, &size) != ERROR_SUCCESS ||
        !wcschr(path, L'\\')) {
        const UINT length = GetSystemDirectoryW(path, ARRAYSIZE(path));
        if (!length || wcscat_s(path, L"\\comdlg32.dll") != 0)
            return CLASS_E_CLASSNOTAVAILABLE;
    }
    const HMODULE library = LoadLibraryExW(path, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH); // stays: the dialog lives in it
    const auto get = library ? reinterpret_cast<GetClassObject>(reinterpret_cast<void*>(GetProcAddress(library, "DllGetClassObject"))) : nullptr;
    return get ? get(clsid, id, out) : CLASS_E_CLASSNOTAVAILABLE;
}

std::wstring HostName()
{
    wchar_t path[1024] = {};
    GetModuleFileNameW(nullptr, path, ARRAYSIZE(path) - 1);
    const std::wstring_view whole(path);
    return std::wstring(whole.substr(whole.find_last_of(L'\\') + 1));
}

// Both dialogs in one: the interface of the other kind is not given out.
class Dialog final : public IFileOpenDialog, public IFileSaveDialog {
public:
    Dialog(IFileDialog* genuine, bool save) : genuine_(genuine), save_(save)
    {
        ++g_alive;
        genuine_->AddRef();
        if (save_)
            genuine_->QueryInterface(IID_PPV_ARGS(&genuineSave_));
        else
            genuine_->QueryInterface(IID_PPV_ARGS(&genuineOpen_));
    }

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID id, void** out) override
    {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        if (id == IID_IUnknown || id == __uuidof(IModalWindow) || id == __uuidof(IFileDialog))
            *out = Self();
        else if (!save_ && id == __uuidof(IFileOpenDialog))
            *out = static_cast<IFileOpenDialog*>(this);
        else if (save_ && id == __uuidof(IFileSaveDialog))
            *out = static_cast<IFileSaveDialog*>(this);
        else if (id == __uuidof(IFileDialogCustomize) || id == __uuidof(IFileDialog2)) {
            // Buttons and boxes of the program's own: from here on it deals with Windows' dialog, which knows all that was set.
            const HRESULT hr = genuine_->QueryInterface(id, out);
            native_ |= SUCCEEDED(hr);
            return hr;
        } else
            return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return ULONG(++refs_); }
    IFACEMETHODIMP_(ULONG) Release() override
    {
        const long left = --refs_;
        if (!left)
            delete this;
        return ULONG(left);
    }

    // IModalWindow
    IFACEMETHODIMP Show(HWND owner) override
    {
        try {
            return ShowOurs(owner);
        } catch (...) {
            return ShowGenuine(owner);
        }
    }

    // IFileDialog
    IFACEMETHODIMP SetFileTypes(UINT count, const COMDLG_FILTERSPEC* types) override
    {
        const HRESULT hr = genuine_->SetFileTypes(count, types);
        if (FAILED(hr))
            return hr;
        return Remember([&] {
            types_.clear();
            for (UINT i = 0; i < count; ++i)
                types_.emplace_back(types[i].pszName ? types[i].pszName : L"", types[i].pszSpec ? types[i].pszSpec : L"*.*");
        });
    }
    IFACEMETHODIMP SetFileTypeIndex(UINT index) override
    {
        type_ = index;
        return genuine_->SetFileTypeIndex(index);
    }
    IFACEMETHODIMP GetFileTypeIndex(UINT* index) override
    {
        if (!ours_)
            return genuine_->GetFileTypeIndex(index);
        if (!index)
            return E_POINTER;
        *index = type_;
        return S_OK;
    }
    IFACEMETHODIMP Advise(IFileDialogEvents* events, DWORD* cookie) override
    {
        const HRESULT hr = genuine_->Advise(events, cookie);
        if (FAILED(hr) || !events || !cookie)
            return hr;
        return Remember([&] {
            events_.emplace_back(*cookie, events);
            events->AddRef();
        });
    }
    IFACEMETHODIMP Unadvise(DWORD cookie) override
    {
        for (auto it = events_.begin(); it != events_.end(); ++it) {
            if (it->first == cookie) {
                IFileDialogEvents* events = it->second;
                events_.erase(it);
                events->Release();
                break;
            }
        }
        return genuine_->Unadvise(cookie);
    }
    IFACEMETHODIMP SetOptions(FILEOPENDIALOGOPTIONS options) override { return genuine_->SetOptions(options); }
    IFACEMETHODIMP GetOptions(FILEOPENDIALOGOPTIONS* options) override { return genuine_->GetOptions(options); }
    IFACEMETHODIMP SetDefaultFolder(IShellItem* item) override
    {
        const HRESULT hr = genuine_->SetDefaultFolder(item);
        return FAILED(hr) ? hr : Remember([&] { defaultFolder_ = PathOf(item); });
    }
    IFACEMETHODIMP SetFolder(IShellItem* item) override
    {
        const HRESULT hr = genuine_->SetFolder(item);
        return FAILED(hr) ? hr : Remember([&] { folder_ = PathOf(item); });
    }
    IFACEMETHODIMP GetFolder(IShellItem** item) override
    {
        if (!ours_ || results_.empty())
            return genuine_->GetFolder(item);
        return item ? results_.front()->GetParent(item) : E_POINTER;
    }
    IFACEMETHODIMP GetCurrentSelection(IShellItem** item) override { return ours_ ? GetResult(item) : genuine_->GetCurrentSelection(item); }
    IFACEMETHODIMP SetFileName(LPCWSTR name) override
    {
        const HRESULT hr = genuine_->SetFileName(name);
        return FAILED(hr) ? hr : Remember([&] { name_ = name ? name : L""; });
    }
    IFACEMETHODIMP GetFileName(LPWSTR* name) override { return ours_ ? CopyText(resultName_, name) : genuine_->GetFileName(name); }
    IFACEMETHODIMP SetTitle(LPCWSTR title) override
    {
        const HRESULT hr = genuine_->SetTitle(title);
        return FAILED(hr) ? hr : Remember([&] { title_ = title ? title : L""; });
    }
    IFACEMETHODIMP SetOkButtonLabel(LPCWSTR text) override
    {
        const HRESULT hr = genuine_->SetOkButtonLabel(text);
        return FAILED(hr) ? hr : Remember([&] { okLabel_ = text ? text : L""; });
    }
    IFACEMETHODIMP SetFileNameLabel(LPCWSTR text) override
    {
        const HRESULT hr = genuine_->SetFileNameLabel(text);
        return FAILED(hr) ? hr : Remember([&] { nameLabel_ = text ? text : L""; });
    }
    IFACEMETHODIMP GetResult(IShellItem** item) override
    {
        if (!ours_)
            return genuine_->GetResult(item);
        if (!item)
            return E_POINTER;
        *item = nullptr;
        if (results_.size() != 1) // with several, or none, Windows' own has no single answer either
            return E_UNEXPECTED;
        *item = results_.front();
        (*item)->AddRef();
        return S_OK;
    }
    IFACEMETHODIMP AddPlace(IShellItem* item, FDAP where) override { return genuine_->AddPlace(item, where); }
    IFACEMETHODIMP SetDefaultExtension(LPCWSTR extension) override
    {
        const HRESULT hr = genuine_->SetDefaultExtension(extension);
        return FAILED(hr) ? hr : Remember([&] { extension_ = extension ? extension : L""; });
    }
    IFACEMETHODIMP Close(HRESULT hr) override
    {
        if (!asking_)
            return genuine_->Close(hr);
        closeResult_ = hr;
        closing_ = true;
        return S_OK;
    }
    IFACEMETHODIMP SetClientGuid(REFGUID guid) override
    {
        client_ = guid;
        return genuine_->SetClientGuid(guid);
    }
    IFACEMETHODIMP ClearClientData() override { return genuine_->ClearClientData(); }
    IFACEMETHODIMP SetFilter(IShellItemFilter* filter) override
    {
        native_ |= filter != nullptr; // the program itself decides on each file
        return genuine_->SetFilter(filter);
    }

    // IFileOpenDialog
    IFACEMETHODIMP GetResults(IShellItemArray** items) override
    {
        if (!ours_)
            return genuineOpen_ ? genuineOpen_->GetResults(items) : E_NOTIMPL;
        if (!items)
            return E_POINTER;
        *items = nullptr;
        if (results_.empty())
            return E_UNEXPECTED;
        try {
            std::vector<PIDLIST_ABSOLUTE> ids;
            ids.reserve(results_.size());
            HRESULT hr = S_OK;
            for (IShellItem* item : results_) {
                PIDLIST_ABSOLUTE id = nullptr;
                if (hr = SHGetIDListFromObject(item, &id); FAILED(hr))
                    break;
                ids.push_back(id);
            }
            if (SUCCEEDED(hr))
                hr = SHCreateShellItemArrayFromIDLists(UINT(ids.size()), const_cast<PCIDLIST_ABSOLUTE*>(ids.data()), items);
            for (PIDLIST_ABSOLUTE id : ids)
                CoTaskMemFree(id);
            return hr;
        } catch (...) {
            return E_OUTOFMEMORY;
        }
    }
    IFACEMETHODIMP GetSelectedItems(IShellItemArray** items) override
    {
        if (ours_)
            return GetResults(items);
        return genuineOpen_ ? genuineOpen_->GetSelectedItems(items) : E_NOTIMPL;
    }

    // IFileSaveDialog: a file's properties are asked for by Office and its like, in Windows' dialog.
    IFACEMETHODIMP SetSaveAsItem(IShellItem* item) override
    {
        native_ = true;
        return genuineSave_ ? genuineSave_->SetSaveAsItem(item) : E_NOTIMPL;
    }
    IFACEMETHODIMP SetProperties(IPropertyStore* store) override
    {
        native_ = true;
        return genuineSave_ ? genuineSave_->SetProperties(store) : E_NOTIMPL;
    }
    IFACEMETHODIMP SetCollectedProperties(IPropertyDescriptionList* list, BOOL append) override
    {
        native_ = true;
        return genuineSave_ ? genuineSave_->SetCollectedProperties(list, append) : E_NOTIMPL;
    }
    IFACEMETHODIMP GetProperties(IPropertyStore** store) override { return genuineSave_ ? genuineSave_->GetProperties(store) : E_NOTIMPL; }
    IFACEMETHODIMP ApplyProperties(IShellItem* item, IPropertyStore* store, HWND window, IFileOperationProgressSink* sink) override
    {
        return genuineSave_ ? genuineSave_->ApplyProperties(item, store, window, sink) : E_NOTIMPL;
    }

private:
    ~Dialog()
    {
        ClearResults();
        for (auto& [cookie, events] : events_)
            events->Release();
        Drop(genuineOpen_), Drop(genuineSave_), Drop(genuine_);
        --g_alive;
    }

    IFileDialog* Self() { return save_ ? static_cast<IFileDialog*>(static_cast<IFileSaveDialog*>(this)) : static_cast<IFileOpenDialog*>(this); }

    // What the genuine dialog took but cannot be remembered here is for the genuine dialog alone.
    template<class F> HRESULT Remember(F&& f)
    {
        try {
            f();
        } catch (...) {
            native_ = true;
        }
        return S_OK;
    }

    void ClearResults()
    {
        for (IShellItem*& item : results_)
            Drop(item);
        results_.clear();
    }

    HRESULT ShowGenuine(HWND owner)
    {
        ours_ = false;
        ClearResults();
        return genuine_->Show(owner);
    }

    HRESULT ShowOurs(HWND owner)
    {
        FILEOPENDIALOGOPTIONS options = 0;
        const std::wstring program = native_ ? std::wstring{} : ProgramPath();
        if (program.empty() || FAILED(genuine_->GetOptions(&options)) || (options & FOS_ALLNONSTORAGEITEMS))
            return ShowGenuine(owner);
        Request request;
        request.owner = owner, request.save = save_, request.options = options;
        request.title = title_, request.okLabel = okLabel_, request.nameLabel = nameLabel_;
        request.name = name_, request.extension = extension_;
        request.folder = folder_, request.defaultFolder = defaultFolder_;
        request.types = types_, request.type = std::max(type_, 1u);
        wchar_t guid[64] = {};
        if (client_ != GUID_NULL)
            StringFromGUID2(client_, guid, ARRAYSIZE(guid));
        request.app = HostName() + guid;
        closing_ = false;
        AddRef(); // a program may let go of the dialog from within its events
        const HRESULT hr = Run(owner, program, request);
        Release();
        return hr;
    }

    HRESULT Run(HWND owner, const std::wstring& program, Request& request)
    {
        for (;;) {
            asking_ = true;
            Reply reply;
            try {
                reply = Ask(program, request, closing_);
            } catch (...) {
            }
            asking_ = false;
            if (closing_)
                return ours_ = false, closeResult_;
            if (!reply.answered)
                return ShowGenuine(owner);
            ClearResults();
            ours_ = true;
            if (!reply.chosen)
                return HRESULT_FROM_WIN32(ERROR_CANCELLED);
            results_.reserve(reply.paths.size());
            for (const std::wstring& path : reply.paths) {
                IShellItem* item = ItemOf(path);
                if (!item)
                    return ShowGenuine(owner);
                results_.push_back(item);
            }
            const std::wstring& first = reply.paths.front();
            const size_t slash = first.find_last_of(L'\\');
            resultName_ = slash == std::wstring::npos ? first : first.substr(slash + 1);
            if (reply.type)
                type_ = reply.type;
            closing_ = false;
            asking_ = true; // Close() from within the events
            const bool accepted = Announce();
            asking_ = false;
            if (closing_)
                return closeResult_;
            if (accepted)
                return S_OK;
            // The program would not have it, and has said why: once more, where the user was.
            request.name = resultName_, request.type = std::max(type_, 1u);
            request.folder = slash == std::wstring::npos ? request.folder : first.substr(0, first[slash - 1] == L':' ? slash + 1 : slash);
        }
    }

    // What the program would have heard from Windows' dialog. False: it refuses the choice.
    bool Announce()
    {
        auto listeners = events_;
        for (auto& [cookie, events] : listeners)
            events->AddRef();
        bool accepted = true;
        for (auto& [cookie, events] : listeners) {
            events->OnFolderChange(Self());
            events->OnSelectionChange(Self());
            if (!types_.empty())
                events->OnTypeChange(Self());
            accepted &= events->OnFileOk(Self()) != S_FALSE;
        }
        for (auto& [cookie, events] : listeners)
            events->Release();
        return accepted;
    }

    std::atomic<long> refs_{1};
    IFileDialog* genuine_ = nullptr;
    IFileOpenDialog* genuineOpen_ = nullptr;
    IFileSaveDialog* genuineSave_ = nullptr;
    const bool save_;
    bool native_ = false; // asked for something only Windows' dialog can do
    bool ours_ = false;   // the last answer came from the file manager
    std::atomic<bool> asking_{false}, closing_{false};
    HRESULT closeResult_ = S_OK;
    std::wstring title_, okLabel_, nameLabel_, name_, extension_, folder_, defaultFolder_, resultName_;
    std::vector<std::pair<std::wstring, std::wstring>> types_;
    UINT type_ = 1;
    GUID client_{};
    std::vector<std::pair<DWORD, IFileDialogEvents*>> events_;
    std::vector<IShellItem*> results_;
};

class Factory final : public IClassFactory {
public:
    Factory(REFCLSID clsid, bool save) : clsid_(clsid), save_(save) { ++g_alive; }

    IFACEMETHODIMP QueryInterface(REFIID id, void** out) override
    {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        if (id != IID_IUnknown && id != IID_IClassFactory)
            return E_NOINTERFACE;
        *out = static_cast<IClassFactory*>(this);
        AddRef();
        return S_OK;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return ULONG(++refs_); }
    IFACEMETHODIMP_(ULONG) Release() override
    {
        const long left = --refs_;
        if (!left)
            delete this;
        return ULONG(left);
    }
    IFACEMETHODIMP CreateInstance(IUnknown* outer, REFIID id, void** out) override
    {
        if (!out)
            return E_POINTER;
        *out = nullptr;
        IClassFactory* genuine = nullptr;
        HRESULT hr = E_FAIL;
        try {
            hr = GenuineClass(clsid_, IID_PPV_ARGS(&genuine));
        } catch (...) {
        }
        if (FAILED(hr))
            return hr;
        IFileDialog* dialog = nullptr;
        // Part of another object: nothing of ours can stand in between.
        hr = outer ? genuine->CreateInstance(outer, id, out) : genuine->CreateInstance(nullptr, IID_PPV_ARGS(&dialog));
        genuine->Release();
        if (outer || FAILED(hr))
            return hr;
        if (auto* ours = new (std::nothrow) Dialog(dialog, save_)) {
            hr = ours->QueryInterface(id, out);
            ours->Release();
        } else
            hr = E_OUTOFMEMORY;
        if (hr != S_OK)
            hr = dialog->QueryInterface(id, out); // an interface ours has not: Windows' dialog as it is
        dialog->Release();
        return hr;
    }
    IFACEMETHODIMP LockServer(BOOL lock) override
    {
        g_alive += lock ? 1 : -1;
        return S_OK;
    }

private:
    ~Factory() { --g_alive; }
    std::atomic<long> refs_{1};
    const CLSID clsid_;
    const bool save_;
};

// The file manager's own dialogs would ask the file manager; PickerHost shows Store apps' dialogs its own way.
bool LeftAlone()
{
    const std::wstring host = HostName();
    return _wcsicmp(host.c_str(), L"WuYouFiles.exe") == 0 || _wcsicmp(host.c_str(), L"PickerHost.exe") == 0;
}

} // namespace

STDAPI DllGetClassObject(REFCLSID clsid, REFIID id, void** out)
{
    if (!out)
        return E_POINTER;
    *out = nullptr;
    const bool save = clsid == CLSID_FileSaveDialog;
    if (!save && clsid != CLSID_FileOpenDialog)
        return CLASS_E_CLASSNOTAVAILABLE;
    try {
        if (LeftAlone())
            return GenuineClass(clsid, id, out);
    } catch (...) {
        return E_OUTOFMEMORY;
    }
    auto* factory = new (std::nothrow) Factory(clsid, save);
    if (!factory)
        return E_OUTOFMEMORY;
    const HRESULT hr = factory->QueryInterface(id, out);
    factory->Release();
    return hr;
}

STDAPI DllCanUnloadNow() { return g_alive.load() == 0 ? S_OK : S_FALSE; }

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, void*)
{
    if (reason == DLL_PROCESS_ATTACH)
        DisableThreadLibraryCalls(module);
    return TRUE;
}
