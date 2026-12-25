#include "shell/undo_lasting.h"

#include "log.h"
#include "settings.h"
#include "shell/logon_task.h"
#include "shell/quick_toggles.h"
#include "shell/touchpad_input.h"

#include <windows.h>

namespace wuyou {

namespace {

constexpr wchar_t kGpuKey[] = L"Software\\Microsoft\\DirectX\\UserGpuPreferences";
// The inner ones first.
constexpr const wchar_t* kOwnKeys[] = {
    L"Software\\WuYou\\TouchpadSwipes",     L"Software\\WuYou\\EnergySaver", L"Software\\WuYou\\Desktop",        L"Software\\WuYou",
    L"Software\\Classes\\Directory\\shell", L"Software\\Classes\\Directory", L"Software\\Classes\\Drive\\shell", L"Software\\Classes\\Drive",
};

bool Empty(const wchar_t* path)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    DWORD keys = 1, values = 1;
    const LSTATUS read = RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &keys, nullptr, nullptr, &values, nullptr, nullptr, nullptr, nullptr);
    RegCloseKey(key);
    return read == ERROR_SUCCESS && keys == 0 && values == 0;
}

} // namespace

bool IsOurGpuPreference(std::wstring_view value) { return value == L"GpuPreference=1;"; }

void UndoLastingChanges()
{
    TakeWindowsSwipes(false);
    if (UndoEnergySaver())
        Log(L"restore: the battery saver as it was");
    if (UndoDesktopIconsHidden())
        Log(L"restore: the desktop's icons are shown again");
}

bool ForgetProgram(const std::wstring& exe)
{
    wchar_t value[128]{};
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, kGpuKey, exe.c_str(), RRF_RT_REG_SZ, nullptr, value, &size) == ERROR_SUCCESS && IsOurGpuPreference(value) &&
        RegDeleteKeyValueW(HKEY_CURRENT_USER, kGpuKey, exe.c_str()) == ERROR_SUCCESS)
        Log(L"restore: the graphics preference of %s removed", exe.c_str());
    return IsDevelopmentBuild() || UpdateLogonTask(false, StartupMode::Run);
}

void DropEmptyKeys()
{
    for (const wchar_t* key : kOwnKeys)
        if (Empty(key))
            RegDeleteKeyW(HKEY_CURRENT_USER, key);
}

} // namespace wuyou
