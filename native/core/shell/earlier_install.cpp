#include "shell/earlier_install.h"

#include "log.h"
#include "settings.h"
#include "shell/logon_task.h"
#include "win32_path.h"

#include <windows.h>
#include <shlobj.h>

#include <winrt/base.h>

#include <string>
#include <system_error>
#include <vector>

namespace wuyou {

namespace {

namespace fs = std::filesystem;

constexpr wchar_t kOldName[] = L"Atrium";
constexpr wchar_t kOldRegistration[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Atrium";
constexpr wchar_t kOldHostClass[] = L"AtriumCoreHost";
constexpr wchar_t kOldInstanceMutex[] = L"Local\\Atrium.Core";
constexpr wchar_t kRun[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kApproved[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
constexpr DWORD kQuitMs = 25000;

std::wstring RegString(const wchar_t* key, const wchar_t* name)
{
    std::vector<wchar_t> value(32768);
    DWORD bytes = DWORD(value.size() * sizeof(wchar_t));
    return RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, nullptr, value.data(), &bytes) == ERROR_SUCCESS ? std::wstring(value.data()) :
                                                                                                                       std::wstring();
}

bool OldInstanceRuns()
{
    const HANDLE mutex = OpenMutexW(SYNCHRONIZE, FALSE, kOldInstanceMutex);
    if (mutex)
        CloseHandle(mutex);
    return mutex || GetLastError() == ERROR_ACCESS_DENIED;
}

// Asked to go through its own command line, it puts Windows back as it found it (taskbar, banners) before it ends.
bool QuitOldInstance(const std::wstring& directory)
{
    if (!OldInstanceRuns())
        return true;
    std::wstring exe = directory + L"\\Atrium.exe";
    DWORD pid = 0;
    if (const HWND host = FindWindowW(kOldHostClass, nullptr))
        GetWindowThreadProcessId(host, &pid);
    const HANDLE running = pid ? OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid) : nullptr;
    if (const std::wstring path = running ? ProcessImagePath(running) : std::wstring(); !path.empty())
        exe = path;
    std::wstring command = L"\"" + exe + L"\" --exit";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, kQuitMs);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        if (running)
            WaitForSingleObject(running, kQuitMs);
    } else {
        Log(L"rename: could not ask %s to quit (%lu)", exe.c_str(), GetLastError());
    }
    if (running)
        CloseHandle(running);
    return !OldInstanceRuns();
}

fs::path OldDataDirectory()
{
    PWSTR base = nullptr;
    const HRESULT hr = SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &base);
    fs::path folder = SUCCEEDED(hr) && base ? fs::path(base) / kOldName : fs::path();
    CoTaskMemFree(base);
    return folder;
}

// What it keeps of Windows' own settings while they are changed (touchpad swipes, energy saver).
void MoveKeptValues()
{
    HKEY from = nullptr, to = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Atrium", 0, KEY_READ, &from) != ERROR_SUCCESS)
        return;
    LSTATUS copied = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\WuYou", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &to, nullptr);
    if (copied == ERROR_SUCCESS) {
        copied = RegCopyTreeW(from, nullptr, to);
        RegCloseKey(to);
    }
    RegCloseKey(from);
    if (copied == ERROR_SUCCESS)
        RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Atrium");
}

// The Start menu's shortcut to the old program (RegisterApplication makes today's).
void RemoveOldShortcut(const std::wstring& program)
{
    PWSTR programs = nullptr;
    const HRESULT hr = SHGetKnownFolderPath(FOLDERID_Programs, 0, nullptr, &programs);
    const std::wstring shortcut = SUCCEEDED(hr) && programs ? std::wstring(programs) + L"\\WuYou.lnk" : std::wstring();
    CoTaskMemFree(programs);
    winrt::com_ptr<IShellLinkW> link;
    if (shortcut.empty() || FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()))))
        return;
    wchar_t target[MAX_PATH]{};
    if (FAILED(link.as<IPersistFile>()->Load(shortcut.c_str(), STGM_READ)) || FAILED(link->GetPath(target, MAX_PATH, nullptr, SLGP_RAWPATH)))
        return;
    link = nullptr;
    if (_wcsicmp(target, program.c_str()) == 0 && DeleteFileW(shortcut.c_str()))
        SHChangeNotify(SHCNE_DELETE, SHCNF_PATHW, shortcut.c_str(), nullptr);
}

void RemoveOldEntries(const std::wstring& directory)
{
    BYTE state[12]{};
    DWORD size = sizeof(state);
    // Turned off in Task Manager's Startup page: it stays off under the new name.
    if (RegGetValueW(HKEY_CURRENT_USER, kApproved, kOldName, RRF_RT_REG_BINARY, nullptr, state, &size) == ERROR_SUCCESS) {
        RegSetKeyValueW(HKEY_CURRENT_USER, kApproved, L"WuYou", REG_BINARY, state, size);
        RegDeleteKeyValueW(HKEY_CURRENT_USER, kApproved, kOldName);
    }
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kRun, kOldName);
    RemoveEarlierLogonTask(directory + L"\\Atrium.exe");
    RemoveOldShortcut(directory + L"\\Atrium.exe");
    RegDeleteTreeW(HKEY_CURRENT_USER, kOldRegistration);
}

} // namespace

void MoveMissing(const fs::path& from, const fs::path& to)
{
    std::error_code ec;
    fs::create_directories(to, ec);
    std::vector<fs::path> entries;
    for (fs::directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec))
        entries.push_back(it->path());
    for (const fs::path& entry : entries) {
        const fs::path target = to / entry.filename();
        std::error_code one;
        if (!fs::exists(target, one))
            fs::rename(entry, target, one);
        else if (fs::is_directory(entry, one) && fs::is_directory(target, one))
            MoveMissing(entry, target);
    }
    fs::remove(from, ec); // only if nothing is left in it
}

bool TakeOverEarlierInstall()
{
    if (IsDevelopmentBuild() || RegString(kOldRegistration, L"DisplayName") != L"WuYou")
        return true;
    const std::wstring directory = RegString(kOldRegistration, L"InstallLocation");
    if (!QuitOldInstance(directory))
        return false;
    const fs::path old = OldDataDirectory();
    std::error_code ec;
    if (!old.empty() && fs::is_directory(old, ec)) {
        MoveMissing(old, DataDirectory());
        fs::remove_all(old / L"logs", ec);
        fs::remove(old, ec);
    }
    MoveKeptValues();
    RemoveOldEntries(directory);
    Log(L"rename: took over the install named Atrium in %s", directory.c_str());
    return true;
}

} // namespace wuyou
