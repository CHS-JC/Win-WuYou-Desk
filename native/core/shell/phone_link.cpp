#include "shell/phone_link.h"

#include "log.h"
#include "settings.h"
#include "utf8_util.h"

#include <setupapi.h>
#include <dbt.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>
#include <cwctype>

namespace wuyou {

namespace {

constexpr wchar_t kProgram[] = L"WuYouLink.exe";
constexpr DWORD kEndMs = 1500;      // it ends as soon as its stdin does
constexpr size_t kMostLine = 8 << 20;
constexpr GUID kShowsFiles{0x6AC27878, 0xA6FA, 0x4155, {0xBA, 0x85, 0xF9, 0x8F, 0x49, 0x1D, 0x4F, 0x33}}; // GUID_DEVINTERFACE_WPD

std::wstring ProgramPath()
{
    std::wstring path(1024, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), DWORD(path.size())));
    const size_t slash = path.find_last_of(L'\\');
    return slash == std::wstring::npos ? std::wstring{} : path.substr(0, slash + 1) + kProgram;
}

void Close(HANDLE& h)
{
    if (h)
        CloseHandle(h);
    h = nullptr;
}

// WuYou's own, and where its data is if that is not the usual place.
std::wstring Environment()
{
    std::wstring all;
    if (DataDirectoryArgs().empty())
        return all;
    if (wchar_t* own = GetEnvironmentStringsW()) {
        wchar_t* end = own;
        while (*end)
            end += wcslen(end) + 1;
        all.assign(own, end);
        FreeEnvironmentStringsW(own);
    }
    all += L"WUYOU_DATA_DIR=" + DataDirectory();
    all.append(2, L'\0');
    return all;
}

} // namespace

std::string LinkLine(std::string_view word, std::wstring_view value)
{
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string line(word);
    if (!value.empty())
        line += '\t';
    for (const char c : WideToUtf8(value)) {
        const auto b = static_cast<unsigned char>(c);
        if (b > 0x20 && b < 0x7F && c != '%')
            line += c;
        else
            (line += '%') += {kHex[b >> 4], kHex[b & 15]};
    }
    return line + '\n';
}

std::vector<std::wstring> ReadLinkLine(std::string_view line)
{
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    std::vector<std::wstring> out;
    std::string word;
    for (size_t i = 0; i <= line.size(); ++i) {
        if (i == line.size() || line[i] == '\t') {
            out.push_back(Utf8ToWide(word));
            word.clear();
        } else if (line[i] == '%' && i + 2 < line.size() && digit(line[i + 1]) >= 0 && digit(line[i + 2]) >= 0) {
            word += char(digit(line[i + 1]) * 16 + digit(line[i + 2]));
            i += 2;
        } else if (line[i] != '\r') {
            word += line[i];
        }
    }
    return out;
}

bool IsPhoneDevice(std::wstring_view id)
{
    std::wstring s(id);
    std::ranges::transform(s, s.begin(), [](wchar_t c) { return wchar_t(towlower(c)); });
    return !s.empty() && s.find(L"wpdbusenum") == std::wstring::npos; // a stick, a card: a drive already
}

bool PhonePluggedIn()
{
    const HDEVINFO all = SetupDiGetClassDevsW(&kShowsFiles, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (all == INVALID_HANDLE_VALUE)
        return false;
    bool found = false;
    SP_DEVICE_INTERFACE_DATA at{.cbSize = sizeof(at)};
    for (DWORD i = 0; !found && SetupDiEnumDeviceInterfaces(all, nullptr, &kShowsFiles, i, &at); ++i) {
        alignas(SP_DEVICE_INTERFACE_DETAIL_DATA_W) std::array<std::byte, 2048> room{};
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(room.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        found = SetupDiGetDeviceInterfaceDetailW(all, &at, detail, DWORD(room.size()), nullptr, nullptr) && IsPhoneDevice(detail->DevicePath);
    }
    SetupDiDestroyDeviceInfoList(all);
    return found;
}

HDEVNOTIFY WatchPhones(HWND window)
{
    DEV_BROADCAST_DEVICEINTERFACE_W of{};
    of.dbcc_size = sizeof(of);
    of.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
    of.dbcc_classguid = kShowsFiles;
    return RegisterDeviceNotificationW(window, &of, DEVICE_NOTIFY_WINDOW_HANDLE);
}

bool PhoneLink::Start()
{
    Stop();
    const std::wstring program = ProgramPath();
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE theirIn = nullptr, theirOut = nullptr;
    if (!CreatePipe(&theirIn, &in_, &inherit, 1 << 16) || !CreatePipe(&out_, &theirOut, &inherit, 1 << 16)) {
        Close(theirIn), Close(in_), Close(theirOut), Close(out_);
        return false;
    }
    SetHandleInformation(in_, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out_, HANDLE_FLAG_INHERIT, 0);
    // only these two go to it, whatever else of WuYou may be inherited just now
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<std::byte> room(size);
    auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
    std::array<HANDLE, 2> handles{theirIn, theirOut};
    BOOL ok = size && InitializeProcThreadAttributeList(list, 1, 0, &size);
    PROCESS_INFORMATION pi{};
    if (ok) {
        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof(si);
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = theirIn;
        si.StartupInfo.hStdOutput = theirOut;
        si.lpAttributeList = list;
        std::wstring command = L"\"" + program + L"\"", environment = Environment();
        ok = UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles.data(), sizeof(handles), nullptr, nullptr) &&
             CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE,
                            CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT, environment.empty() ? nullptr : environment.data(),
                            nullptr, &si.StartupInfo, &pi);
        if (!ok)
            Log(L"phone: %s does not start (%lu)", kProgram, GetLastError());
        DeleteProcThreadAttributeList(list);
    }
    Close(theirIn), Close(theirOut);
    if (!ok) {
        Close(in_), Close(out_);
        return false;
    }
    CloseHandle(pi.hThread);
    process_ = pi.hProcess;
    said_ = std::make_shared<Said>();
    reader_ = std::thread([out = out_, said = said_, notify = notify_, msg = msg_] {
        const auto tell = [&](std::vector<std::wstring> line) {
            {
                const std::scoped_lock lock(said->mutex);
                said->lines.push_back(std::move(line));
            }
            PostMessageW(notify, msg, 0, 0);
        };
        std::string line;
        std::array<char, 8192> part{};
        for (DWORD n = 0; ReadFile(out, part.data(), DWORD(part.size()), &n, nullptr) && n;) {
            for (DWORD i = 0; i < n; ++i) {
                if (part[i] != '\n') {
                    if (line.size() < kMostLine)
                        line += part[i];
                    continue;
                }
                tell(ReadLinkLine(line));
                line.clear();
            }
        }
        tell({L"ended"});
    });
    return true;
}

bool PhoneLink::Ask(std::string_view word, std::wstring_view value)
{
    if (process_ && WaitForSingleObject(process_, 0) == WAIT_OBJECT_0)
        Stop();
    if (!process_ && !Start())
        return false;
    Tell(word, value);
    return true;
}

void PhoneLink::Tell(std::string_view word, std::wstring_view value)
{
    if (!in_)
        return;
    const std::string line = LinkLine(word, value);
    DWORD n = 0;
    WriteFile(in_, line.data(), DWORD(line.size()), &n, nullptr);
}

std::vector<std::vector<std::wstring>> PhoneLink::Take()
{
    const std::scoped_lock lock(said_->mutex);
    return std::exchange(said_->lines, {});
}

void PhoneLink::Stop()
{
    Close(in_);
    if (process_ && WaitForSingleObject(process_, kEndMs) != WAIT_OBJECT_0)
        TerminateProcess(process_, 0);
    Close(process_);
    if (reader_.joinable())
        reader_.join();
    Close(out_);
}

} // namespace wuyou
