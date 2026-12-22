#include "shell/file_search.h"

#include "log.h"
#include "shell/process_integrity.h"
#include "shell/shell_launch.h"
#include "win32_path.h"

#include <aclapi.h>

#include <algorithm>
#include <cwctype>

namespace wuyou {

namespace {

std::wstring ServicePath()
{
    const std::wstring exe = ModulePath();
    const size_t slash = exe.find_last_of(L'\\');
    return slash == std::wstring::npos ? std::wstring{} : exe.substr(0, slash + 1) + L"WuYouSearch.exe";
}

std::string Narrow(const std::wstring& text)
{
    std::string out(size_t(WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), out.data(), int(out.size()), nullptr, nullptr);
    return out;
}

std::wstring Widen(std::string_view text)
{
    std::wstring out(size_t(MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), out.data(), int(out.size()));
    return out;
}

// Anyone may make a pipe of this name; only one that belongs to this user is asked.
bool OwnPipe(HANDLE pipe)
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    alignas(TOKEN_USER) BYTE user[256];
    DWORD size = 0;
    const bool known = GetTokenInformation(token, TokenUser, user, sizeof(user), &size) != FALSE;
    CloseHandle(token);
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!known || GetSecurityInfo(pipe, SE_KERNEL_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr, nullptr, nullptr, &descriptor) != ERROR_SUCCESS)
        return false;
    const bool own = EqualSid(owner, reinterpret_cast<TOKEN_USER*>(user)->User.Sid) != FALSE;
    LocalFree(descriptor);
    return own;
}

HANDLE OpenService()
{
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    const std::wstring name = L"\\\\.\\pipe\\wuyou-search-" + std::to_wstring(session);
    for (int tries = 0; tries < 40; ++tries) {
        HANDLE pipe =
            CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (pipe != INVALID_HANDLE_VALUE || GetLastError() != ERROR_PIPE_BUSY)
            return pipe;
        WaitNamedPipeW(name.c_str(), 50);
    }
    return INVALID_HANDLE_VALUE;
}

std::vector<FoundFile> AskService(const std::wstring& words, int rows)
{
    std::vector<FoundFile> found;
    HANDLE pipe = OpenService();
    if (pipe == INVALID_HANDLE_VALUE)
        return found;
    const std::string request = Narrow(words) + "\nlimit " + std::to_string(rows);
    std::string reply;
    DWORD n = 0;
    if (OwnPipe(pipe) && WriteFile(pipe, request.data(), DWORD(request.size()), &n, nullptr)) {
        char part[8192];
        while (ReadFile(pipe, part, sizeof(part), &n, nullptr) && n)
            reply.append(part, n);
    }
    CloseHandle(pipe);
    if (!file_search_detail::ParseReply(reply, found))
        found.clear();
    return found;
}

} // namespace

bool file_search_detail::ParseReply(std::string_view text, std::vector<FoundFile>& found)
{
    while (!text.empty()) {
        const size_t end = text.find('\n');
        const std::string_view line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        if (line.starts_with("# "))
            return true;
        if (line.size() > 1 && (line[0] == 'D' || line[0] == 'F'))
            found.push_back({Widen(line.substr(1)), line[0] == 'D'});
    }
    return false;
}

bool SearchService::Installed() { return GetFileAttributesW(ServicePath().c_str()) != INVALID_FILE_ATTRIBUTES; }

SearchService::SearchService() : stop_(CreateEventW(nullptr, TRUE, FALSE, nullptr)), thread_([this] { Run(); }) {}

SearchService::~SearchService()
{
    SetEvent(stop_);
    if (thread_.joinable())
        thread_.join();
    CloseHandle(stop_);
}

void SearchService::Run() const
{
    LaunchRequest req;
    req.target = ServicePath();
    req.parameters = L"--parent " + std::to_wstring(GetCurrentProcessId());
    req.kind = LaunchTargetKind::Executable;
    req.captureProcess = true;
    DWORD pause = 2000;
    do {
        // It finds what the user may see, never more. With User Account Control off, all of the user's programs have full rights.
        req.privilege = CurrentPrivilegeMode() == PrivilegeMode::ElevatedUnified ? LaunchPrivilege::ShellDefault : LaunchPrivilege::RequireMedium;
        const LaunchResult started = ShellLaunch(req);
        if (started.outcome != LaunchOutcome::Succeeded || !started.process) {
            pause = std::min<DWORD>(pause * 2, 600'000); // Explorer may not be there yet at sign-in
            Log(L"search: WuYouSearch.exe did not start (%lu), again in %lu s", started.error, pause / 1000);
            continue;
        }
        const ULONGLONG since = GetTickCount64();
        const HANDLE both[] = {stop_, started.process};
        const bool stopped = WaitForMultipleObjects(2, both, FALSE, INFINITE) == WAIT_OBJECT_0;
        if (stopped && !leave_.load())
            TerminateProcess(started.process, 0); // what it knows is on the disk; the rest it reads again
        CloseHandle(started.process);
        if (stopped)
            return;
        // One of an WuYou just replaced may still be there: this one left at once, and is wanted soon.
        pause = GetTickCount64() - since > 600'000 ? 2000 : std::min<DWORD>(pause * 2, 600'000);
        Log(L"search: WuYouSearch.exe ended, again in %lu s", pause / 1000);
    } while (WaitForSingleObject(stop_, pause) == WAIT_TIMEOUT);
}

FileFinder::~FileFinder()
{
    {
        std::lock_guard g(mutex_);
        stop_ = true;
    }
    cv_.notify_all();
    if (!thread_.joinable())
        return;
    const HANDLE thread = thread_.native_handle();
    while (WaitForSingleObject(thread, 20) == WAIT_TIMEOUT)
        CancelSynchronousIo(thread); // a service that does not answer never holds WuYou's exit
    thread_.join();
}

void FileFinder::Ask(HWND notify, UINT msg, const std::wstring& words, int rows)
{
    std::lock_guard g(mutex_);
    if (words == wanted_ && rows == rows_)
        return;
    notify_ = notify, msg_ = msg;
    wanted_ = words, rows_ = rows;
    pending_ = true;
    if (!thread_.joinable())
        thread_ = std::thread([this] { Run(); });
    cv_.notify_all();
}

bool FileFinder::Take(const std::wstring& words, std::vector<FoundFile>& found)
{
    std::lock_guard g(mutex_);
    if (pending_ || answered_ != words)
        return false;
    found = found_;
    return true;
}

void FileFinder::Run()
{
    for (std::unique_lock g(mutex_);;) {
        cv_.wait(g, [&] { return stop_ || pending_; });
        if (stop_)
            return;
        const std::wstring words = wanted_;
        const int rows = rows_;
        pending_ = false;
        answered_.clear();
        g.unlock();
        std::vector<FoundFile> found =
            std::ranges::all_of(words, [](wchar_t c) { return std::iswspace(c) != 0; }) ? std::vector<FoundFile>{} : AskService(words, rows);
        g.lock();
        if (pending_ || stop_)
            continue;
        answered_ = words;
        found_ = std::move(found);
        PostMessageW(notify_, msg_, 0, 0);
    }
}

} // namespace wuyou
