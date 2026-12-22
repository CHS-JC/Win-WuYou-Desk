#include "shell/keyboard_layouts.h"

#include <shlwapi.h>

#include <algorithm>
#include <format>

namespace wuyou {

namespace {

constexpr wchar_t kLayouts[] = L"SYSTEM\\CurrentControlSet\\Control\\Keyboard Layouts";

std::wstring LayoutText(const std::wstring& key, const wchar_t* value)
{
    wchar_t text[256] = {};
    DWORD size = sizeof(text);
    return RegGetValueW(HKEY_LOCAL_MACHINE, (std::wstring(kLayouts) + L"\\" + key).c_str(), value, RRF_RT_REG_SZ, nullptr, text, &size) == ERROR_SUCCESS ?
               text :
               std::wstring{};
}

std::wstring KeyWithId(DWORD id)
{
    HKEY all = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, kLayouts, 0, KEY_READ, &all) != ERROR_SUCCESS)
        return {};
    const std::wstring wanted = std::format(L"{:04x}", id);
    std::wstring found;
    wchar_t name[64];
    for (DWORD i = 0, n = ARRAYSIZE(name); found.empty() && RegEnumKeyExW(all, i, name, &n, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
         ++i, n = ARRAYSIZE(name))
        if (_wcsicmp(LayoutText(name, L"Layout Id").c_str(), wanted.c_str()) == 0)
            found = name;
    RegCloseKey(all);
    return found;
}

std::wstring KeyboardOf(DWORD layout)
{
    std::wstring key = KeyboardLayoutKey(layout);
    if (key.empty())
        key = KeyWithId(HIWORD(layout) & 0x0FFF);
    if (key.empty())
        return {};
    wchar_t shown[256] = {};
    if (const std::wstring at = LayoutText(key, L"Layout Display Name");
        !at.empty() && SUCCEEDED(SHLoadIndirectString(at.c_str(), shown, 256, nullptr)) && shown[0])
        return shown;
    return LayoutText(key, L"Layout Text");
}

std::wstring LocaleText(const wchar_t* locale, LCTYPE kind)
{
    wchar_t text[160] = {};
    return GetLocaleInfoEx(locale, kind, text, ARRAYSIZE(text)) ? text : std::wstring{};
}

} // namespace

std::wstring KeyboardLayoutKey(DWORD layout)
{
    const WORD device = HIWORD(layout);
    if ((device & 0xF000) == 0xF000)
        return {};
    return (device & 0xF000) == 0xE000 ? std::format(L"{:08x}", layout) : std::format(L"{:08x}", device);
}

std::vector<KeyboardLayoutName> InstalledKeyboardLayouts()
{
    HKL handles[64] = {};
    const int n = GetKeyboardLayoutList(ARRAYSIZE(handles), handles);
    std::vector<KeyboardLayoutName> names;
    for (int i = 0; i < n; ++i) {
        KeyboardLayoutName name;
        name.layout = DWORD(reinterpret_cast<uintptr_t>(handles[i]) & 0xffffffff);
        wchar_t locale[LOCALE_NAME_MAX_LENGTH] = {};
        LCIDToLocaleName(MAKELCID(LOWORD(name.layout), SORT_DEFAULT), locale, LOCALE_NAME_MAX_LENGTH, 0);
        switch (PRIMARYLANGID(LOWORD(name.layout))) {
        case LANG_CHINESE: name.tag = L"\u4E2D"; break;
        case LANG_JAPANESE: name.tag = L"\u3042"; break;
        case LANG_KOREAN: name.tag = L"\uAC00"; break;
        default: name.tag = LocaleText(locale, LOCALE_SISO639LANGNAME); CharUpperBuffW(name.tag.data(), DWORD(name.tag.size()));
        }
        name.language = LocaleText(locale, LOCALE_SLOCALIZEDDISPLAYNAME);
        name.keyboard = KeyboardOf(name.layout);
        names.push_back(std::move(name));
    }
    return names;
}

} // namespace wuyou
