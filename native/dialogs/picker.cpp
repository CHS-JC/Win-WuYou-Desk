#include "picker.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>

namespace wuyou::dialogs {

namespace {

// Registered beside this library, which lies in a folder of its own (native/core/shell/files_program.cpp).
constexpr wchar_t kProgramKey[] = L"Software\\Classes\\CLSID\\{DC1C5A9C-E88A-4DDE-A5A1-60F82A20AEF7}\\InprocServer32";
constexpr wchar_t kProgramValue[] = L"WuYouFiles";
constexpr DWORD kCloseLookMs = 100;
constexpr size_t kMaxReply = 32u << 20;

std::string Utf8(const std::wstring& text)
{
    if (text.empty())
        return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(size_t(std::max(size, 0)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}

std::wstring Wide(const std::string& text)
{
    if (text.empty())
        return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0);
    std::wstring out(size_t(std::max(size, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), out.data(), size);
    return out;
}

class Handle {
public:
    Handle() = default;
    explicit Handle(HANDLE h) : h_(h) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { Close(); }
    void Close()
    {
        if (h_)
            CloseHandle(h_);
        h_ = nullptr;
    }
    HANDLE get() const { return h_; }
    HANDLE* put() { return &h_; }

private:
    HANDLE h_ = nullptr;
};

// The pipes are written and read on a thread of their own, for the program's window must live meanwhile. The thread keeps
// this until it ends.
struct Talk {
    Handle request, reply;
    std::string text, answer;
};

bool Complete(const std::string& answer) { return answer.size() >= 2 && answer.compare(answer.size() - 2, 2, "\0\0", 2) == 0; }

DWORD WINAPI TalkThread(void* data)
{
    const std::unique_ptr<std::shared_ptr<Talk>> held(static_cast<std::shared_ptr<Talk>*>(data));
    Talk& talk = **held;
    try {
        DWORD done = 0;
        if (!WriteFile(talk.request.get(), talk.text.data(), DWORD(talk.text.size()), &done, nullptr))
            return 1;
        talk.request.Close();
        char part[4096];
        while (!Complete(talk.answer) && talk.answer.size() < kMaxReply && ReadFile(talk.reply.get(), part, sizeof(part), &done, nullptr) && done)
            talk.answer.append(part, done);
    } catch (...) {
        return 1;
    }
    return 0;
}

// The two ends for the file manager alone are inherited, by it and nothing else.
bool Pipe(Handle& read, Handle& write, bool childReads)
{
    if (!CreatePipe(read.put(), write.put(), nullptr, 1u << 16))
        return false;
    return SetHandleInformation(childReads ? read.get() : write.get(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT) != 0;
}

bool Start(const std::wstring& program, HANDLE in, HANDLE out, Handle& process)
{
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<BYTE> storage(size);
    const auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(list, 1, 0, &size))
        return false;
    HANDLE inherited[] = {in, out};
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = in;
    si.StartupInfo.hStdOutput = out;
    si.lpAttributeList = list;
    PROCESS_INFORMATION pi{};
    std::wstring command = L"\"" + program + L"\" --pick";
    const std::wstring folder = program.substr(0, program.find_last_of(L'\\'));
    const bool ok =
        UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof(inherited), nullptr, nullptr) &&
        CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT, nullptr, folder.c_str(), &si.StartupInfo, &pi);
    DeleteProcThreadAttributeList(list);
    if (!ok)
        return false;
    AllowSetForegroundWindow(pi.dwProcessId);
    CloseHandle(pi.hThread);
    *process.put() = pi.hProcess;
    return true;
}

// The window the dialog belongs to. Some programs name none, or one nobody sees: then it is the one in front, if that is
// the program's. A dialog beside its program's window is taken for another program, and gets lost behind the others.
HWND OwnerFor(HWND given)
{
    if (const HWND root = given ? GetAncestor(given, GA_ROOT) : nullptr; root && IsWindowVisible(root))
        return given;
    const HWND front = GetForegroundWindow(), root = front ? GetAncestor(front, GA_ROOTOWNER) : nullptr;
    DWORD pid = 0;
    if (!root || !GetWindowThreadProcessId(root, &pid) || pid != GetCurrentProcessId() || !IsWindowVisible(root) || IsIconic(root) || !IsWindowEnabled(root))
        return given;
    // Not one that is about to go itself (a menu, a panel): the dialog would go with it.
    const bool window = (GetWindowLongPtrW(root, GWL_STYLE) & (WS_THICKFRAME | WS_MINIMIZEBOX)) && !(GetWindowLongPtrW(root, GWL_EXSTYLE) & WS_EX_TOOLWINDOW);
    return window ? root : given;
}

} // namespace

std::string Encode(const Request& r)
{
    std::string out;
    const auto add = [&](const char* key, const std::string& value) {
        out += key;
        out += '=';
        out.append(value, 0, value.find('\0')); // nothing may end the item early
        out += '\0';
    };
    add("mode", r.save ? "save" : "open");
    add("owner", std::to_string(reinterpret_cast<uintptr_t>(r.owner)));
    add("pid", std::to_string(r.process));
    add("options", std::to_string(r.options));
    add("title", Utf8(r.title));
    add("ok", Utf8(r.okLabel));
    add("label", Utf8(r.nameLabel));
    add("name", Utf8(r.name));
    add("ext", Utf8(r.extension));
    add("folder", Utf8(r.folder));
    add("default", Utf8(r.defaultFolder));
    add("app", Utf8(r.app));
    for (const auto& [name, patterns] : r.types) {
        add("type", Utf8(name));
        add("patterns", Utf8(patterns));
    }
    add("index", std::to_string(r.type));
    out += '\0';
    return out;
}

Reply Decode(const std::string& text)
{
    Reply reply;
    if (!Complete(text))
        return reply;
    for (size_t at = 0; at < text.size();) {
        const size_t end = text.find('\0', at);
        if (end == at || end == std::string::npos)
            break;
        const std::string item = text.substr(at, end - at);
        at = end + 1;
        if (item == "cancel")
            reply.answered = true;
        else if (item.starts_with("path="))
            reply.paths.push_back(Wide(item.substr(5)));
        else if (item.starts_with("type="))
            reply.type = UINT(strtoul(item.c_str() + 5, nullptr, 10));
    }
    reply.chosen = !reply.paths.empty();
    reply.answered |= reply.chosen;
    return reply;
}

std::wstring ProgramPath()
{
    wchar_t path[1024] = {};
    DWORD size = sizeof(path);
    if (RegGetValueW(HKEY_CURRENT_USER, kProgramKey, kProgramValue, RRF_RT_REG_SZ, nullptr, path, &size) != ERROR_SUCCESS)
        return {};
    const DWORD attributes = GetFileAttributesW(path);
    return attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY) ? std::wstring{} : std::wstring(path);
}

Reply Ask(const std::wstring& program, const Request& request, const std::atomic<bool>& closing)
{
    auto talk = std::make_shared<Talk>();
    Request sent = request;
    sent.owner = OwnerFor(request.owner);
    sent.process = GetCurrentProcessId();
    talk->text = Encode(sent);
    Handle theirIn, theirOut, process;
    if (!Pipe(theirIn, talk->request, true) || !Pipe(talk->reply, theirOut, false) || !Start(program, theirIn.get(), theirOut.get(), process))
        return {};
    theirIn.Close(), theirOut.Close();

    auto held = std::make_unique<std::shared_ptr<Talk>>(talk);
    Handle thread(CreateThread(nullptr, 0, TalkThread, held.get(), 0, nullptr));
    if (!thread.get()) {
        TerminateProcess(process.get(), 1);
        return {};
    }
    held.release();

    // As a dialog does: the program's window takes no input meanwhile, but goes on painting.
    const HWND owner = request.owner ? GetAncestor(request.owner, GA_ROOT) : nullptr;
    const bool disabled = owner && IsWindowEnabled(owner) && (EnableWindow(owner, FALSE), true);
    bool quit = false;
    WPARAM quitCode = 0;
    for (;;) {
        const HANDLE waits[] = {thread.get(), process.get()};
        const DWORD got = MsgWaitForMultipleObjectsEx(2, waits, kCloseLookMs, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (got == WAIT_OBJECT_0 || got == WAIT_OBJECT_0 + 1 || got == WAIT_FAILED || closing.load())
            break;
        MSG msg;
        while (!quit && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                quit = true, quitCode = msg.wParam;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (quit)
            break;
    }
    if (disabled)
        EnableWindow(owner, TRUE); // before the file manager's window goes, or a third program's comes to the front
    if (quit || closing.load())
        TerminateProcess(process.get(), 1);
    // What it wrote before it ended is still to be read; a pipe end some other program inherited must not hold this up.
    const bool read = WaitForSingleObject(thread.get(), 1000) == WAIT_OBJECT_0;
    if (!read)
        CancelSynchronousIo(thread.get());
    if (quit)
        PostQuitMessage(int(quitCode)); // for the program's own loop
    if (quit || closing.load()) {
        Reply cancelled;
        cancelled.answered = true;
        return cancelled;
    }
    if (!read && WaitForSingleObject(thread.get(), 1000) != WAIT_OBJECT_0)
        return {};
    return Decode(talk->answer);
}

} // namespace wuyou::dialogs
