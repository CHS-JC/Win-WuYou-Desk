#include "shell/app_registration.h"

#include "log.h"
#include "settings.h"

#include <windows.h>
#include <shlobj.h>
#include <propkey.h>
#include <propvarutil.h>

#include <winrt/base.h>

namespace wuyou {

namespace {

std::wstring ReadRegString(HKEY key, const wchar_t* name)
{
    wchar_t value[1024]{};
    DWORD bytes = sizeof(value);
    return key && RegGetValueW(key, nullptr, name, RRF_RT_REG_SZ, nullptr, value, &bytes) == ERROR_SUCCESS ? std::wstring(value) : std::wstring();
}

std::wstring SyncUninstallRegistry(const std::wstring& directory, const std::wstring& exe)
{
    constexpr auto kRegistration = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WuYou";
    const std::pair<const wchar_t*, std::wstring> fields[] = {
        {L"DisplayName", L"WuYou"},
        {L"Publisher", L"WuYou contributors"},
        {L"InstallLocation", directory},
        {L"DisplayIcon", L"\"" + exe + L"\",0"},
        {L"UninstallString", L"\"" + exe + L"\" --uninstall"},
        {L"URLInfoAbout", L"https://github.com/CHS-JC/Win-WuYou-Desk"},
    };
    HKEY key = nullptr;
    bool changed = RegOpenKeyExW(HKEY_CURRENT_USER, kRegistration, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS;
    std::wstring previousDirectory = ReadRegString(key, L"InstallLocation");
    if (key) {
        for (const auto& [name, value] : fields)
            changed |= ReadRegString(key, name) != value;
        for (const wchar_t* name : {L"NoModify", L"NoRepair"}) {
            DWORD value = 0, bytes = sizeof(value);
            changed |= RegGetValueW(key, nullptr, name, RRF_RT_REG_DWORD, nullptr, &value, &bytes) != ERROR_SUCCESS || value != 1;
        }
        DWORD bytes = 0;
        changed |= RegQueryValueExW(key, L"DisplayVersion", nullptr, nullptr, nullptr, &bytes) == ERROR_SUCCESS;
        RegCloseKey(key);
        key = nullptr;
    }
    if (!changed)
        return previousDirectory;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegistration, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
        bool ok = true;
        for (const auto& [name, value] : fields)
            ok &= RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), DWORD((value.size() + 1) * sizeof(wchar_t))) ==
                  ERROR_SUCCESS;
        RegDeleteValueW(key, L"DisplayVersion");
        const DWORD one = 1;
        for (const wchar_t* name : {L"NoModify", L"NoRepair"})
            ok &= RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&one), sizeof(one)) == ERROR_SUCCESS;
        RegCloseKey(key);
        Log(ok ? L"app: registered WuYou in Installed apps (%s)" : L"app: could not write all application information (%s)", directory.c_str());
    } else {
        Log(L"app: could not register WuYou in Installed apps");
    }
    return previousDirectory;
}

bool ShortcutIconNeedsRepair(const wchar_t* iconPath, int iconIndex, const std::wstring& exe, const wchar_t* oldTarget, const std::wstring& previousDirectory)
{
    if (!iconPath || !*iconPath)
        return true;
    if (_wcsicmp(iconPath, exe.c_str()) == 0)
        return iconIndex != 0;
    if (oldTarget && *oldTarget && _wcsicmp(iconPath, oldTarget) == 0)
        return true;
    if (!previousDirectory.empty() && _wcsicmp(iconPath, (previousDirectory + L"\\WuYou.exe").c_str()) == 0)
        return true;
    wchar_t expanded[MAX_PATH]{};
    const DWORD n = ExpandEnvironmentStringsW(iconPath, expanded, MAX_PATH);
    const wchar_t* checkPath = (n > 0 && n <= MAX_PATH) ? expanded : iconPath;
    return GetFileAttributesW(checkPath) == INVALID_FILE_ATTRIBUTES;
}
void SyncStartMenuShortcut(const std::wstring& directory, const std::wstring& exe, const std::wstring& previousDirectory)
{
    PWSTR programs = nullptr;
    HRESULT hr = SHGetKnownFolderPath(FOLDERID_Programs, KF_FLAG_DEFAULT, nullptr, &programs);
    std::wstring shortcut = programs ? std::wstring(programs) + L"\\WuYou.lnk" : L"";
    CoTaskMemFree(programs);
    winrt::com_ptr<IShellLinkW> link;
    if (SUCCEEDED(hr))
        hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(link.put()));
    bool existing = SUCCEEDED(hr) && SUCCEEDED(link.as<IPersistFile>()->Load(shortcut.c_str(), STGM_READ));
    wchar_t oldTarget[MAX_PATH]{}, workingDirectory[MAX_PATH]{}, iconPath[MAX_PATH]{};
    int iconIndex = 0;
    if (existing) {
        link->GetPath(oldTarget, MAX_PATH, nullptr, SLGP_RAWPATH);
        if (_wcsicmp(oldTarget, exe.c_str()) == 0) {
            link->GetIconLocation(iconPath, MAX_PATH, &iconIndex);
            if (!ShortcutIconNeedsRepair(iconPath, iconIndex, exe, oldTarget, previousDirectory))
                return; // leave the user's shortcut exactly as it is
            hr = link.as<IPersistFile>()->Load(shortcut.c_str(), STGM_READWRITE);
            if (SUCCEEDED(hr))
                hr = link->SetIconLocation(exe.c_str(), 0);
            if (SUCCEEDED(hr))
                hr = link.as<IPersistFile>()->Save(shortcut.c_str(), TRUE);
            if (SUCCEEDED(hr))
                SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, shortcut.c_str(), nullptr);
            else
                Log(L"app: could not repair start menu shortcut icon (0x%08X)", unsigned(hr));
            return;
        }
        if (previousDirectory.empty() || _wcsicmp(oldTarget, (previousDirectory + L"\\WuYou.exe").c_str()) != 0)
            return; // another program's
        hr = link.as<IPersistFile>()->Load(shortcut.c_str(), STGM_READWRITE);
        link->GetWorkingDirectory(workingDirectory, MAX_PATH);
        link->GetIconLocation(iconPath, MAX_PATH, &iconIndex);
    }
    if (SUCCEEDED(hr))
        hr = link->SetPath(exe.c_str());
    if (SUCCEEDED(hr) && (!existing || !*workingDirectory || _wcsicmp(workingDirectory, previousDirectory.c_str()) == 0))
        hr = link->SetWorkingDirectory(directory.c_str());
    if (SUCCEEDED(hr) && (!existing || ShortcutIconNeedsRepair(iconPath, iconIndex, exe, oldTarget, previousDirectory)))
        hr = link->SetIconLocation(exe.c_str(), 0);
    if (SUCCEEDED(hr)) {
        auto properties = link.as<IPropertyStore>();
        PROPVARIANT id{};
        hr = InitPropVariantFromString(kAppId, &id);
        if (SUCCEEDED(hr))
            hr = properties->SetValue(PKEY_AppUserModel_ID, id);
        PropVariantClear(&id);
        if (SUCCEEDED(hr))
            hr = properties->Commit();
    }
    if (SUCCEEDED(hr))
        hr = link.as<IPersistFile>()->Save(shortcut.c_str(), TRUE);
    if (FAILED(hr)) {
        Log(L"app: could not register the start menu shortcut (0x%08X)", unsigned(hr));
        return;
    }
    SHChangeNotify(existing ? SHCNE_UPDATEITEM : SHCNE_CREATE, SHCNF_PATHW, shortcut.c_str(), nullptr);
}

} // namespace

bool IsRegisteredApplication(const std::wstring& directory)
{
    wchar_t value[32768]{};
    DWORD bytes = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WuYou", L"InstallLocation", RRF_RT_REG_SZ, nullptr, value,
                        &bytes) == ERROR_SUCCESS &&
           _wcsicmp(value, directory.c_str()) == 0;
}

void RegisterApplication(const std::wstring& directory)
{
    if (IsDevelopmentBuild())
        return;
    const std::wstring exe = directory + L"\\WuYou.exe";
    const std::wstring uninstall = directory + L"\\Uninstall.ps1";
    if (GetFileAttributesW(uninstall.c_str()) == INVALID_FILE_ATTRIBUTES ||
        GetFileAttributesW((directory + L"\\Settings\\WuYou.Settings.exe").c_str()) == INVALID_FILE_ATTRIBUTES)
        return; // a native-only development build is not an installed app

    const std::wstring previousDirectory = SyncUninstallRegistry(directory, exe);
    SyncStartMenuShortcut(directory, exe, previousDirectory);
}

} // namespace wuyou
