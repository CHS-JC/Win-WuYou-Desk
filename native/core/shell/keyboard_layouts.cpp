#include "shell/keyboard_layouts.h"

#include "log.h"

#include <msctf.h>
#include <shlwapi.h>
#include <winrt/base.h>

#include <algorithm>
#include <format>
#include <iterator>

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

constexpr GUID kProfiles{0x33C53A50, 0xF456, 0x4884, {0xB0, 0x49, 0x85, 0xFD, 0x64, 0x3E, 0xCF, 0xED}}; // CLSID_TF_InputProcessorProfiles
constexpr GUID kKeyboards{0x34745C63, 0xB2F0, 0x4784, {0x8B, 0x67, 0x5E, 0x12, 0xC8, 0x70, 0x1A, 0x31}}; // GUID_TFCAT_TIP_KEYBOARD

winrt::com_ptr<ITfInputProcessorProfileMgr> InputMethods()
{
    winrt::com_ptr<ITfInputProcessorProfileMgr> methods;
    CoCreateInstance(kProfiles, nullptr, CLSCTX_INPROC_SERVER, __uuidof(ITfInputProcessorProfileMgr), methods.put_void());
    return methods;
}

bool UsesInputMethods(DWORD layout)
{
    const int language = PRIMARYLANGID(LOWORD(layout));
    return language == LANG_CHINESE || language == LANG_JAPANESE || language == LANG_KOREAN;
}

bool IsMethod(const TF_INPUTPROCESSORPROFILE& p, LANGID language)
{
    return p.langid == language && p.dwProfileType == TF_PROFILETYPE_INPUTPROCESSOR && IsEqualGUID(p.catid, kKeyboards);
}

// The input methods switched on for the language of `base`, each as a copy of it.
std::vector<KeyboardLayoutName> MethodsOf(ITfInputProcessorProfileMgr& methods, const KeyboardLayoutName& base)
{
    const LANGID language = LOWORD(base.layout);
    std::vector<KeyboardLayoutName> found;
    winrt::com_ptr<IEnumTfInputProcessorProfiles> all;
    winrt::com_ptr<ITfInputProcessorProfiles> names;
    if (FAILED(methods.EnumProfiles(language, all.put())) || !all)
        return found;
    methods.QueryInterface(__uuidof(ITfInputProcessorProfiles), names.put_void());
    TF_INPUTPROCESSORPROFILE p{};
    for (ULONG n = 0; all->Next(1, &p, &n) == S_OK && n == 1;) {
        if (!(p.dwFlags & TF_IPP_FLAG_ENABLED) || !IsMethod(p, language))
            continue;
        KeyboardLayoutName name = base;
        name.method = true, name.service = p.clsid, name.profile = p.guidProfile;
        BSTR text = nullptr;
        if (names && SUCCEEDED(names->GetLanguageProfileDescription(p.clsid, language, p.guidProfile, &text)) && text)
            name.keyboard = text;
        SysFreeString(text);
        found.push_back(std::move(name));
    }
    return found;
}

DWORD LayoutOf(DWORD thread) { return DWORD(reinterpret_cast<uintptr_t>(GetKeyboardLayout(thread)) & 0xffffffff); }

// Where the next key goes: the focus can be in another thread than the window in front.
HWND TypingWindow(HWND front)
{
    GUITHREADINFO info{sizeof(info)};
    return GetGUIThreadInfo(0, &info) && info.hwndFocus ? info.hwndFocus : front;
}

void Ask(HWND window, DWORD layout)
{
    const HKL handle = reinterpret_cast<HKL>(LONG_PTR(LONG(layout)));
    if (GetWindowThreadProcessId(window, nullptr) == GetCurrentThreadId())
        ActivateKeyboardLayout(handle, 0);
    else if (!PostMessageW(window, WM_INPUTLANGCHANGEREQUEST, 0, reinterpret_cast<LPARAM>(handle)))
        Log(L"layouts: the window in front cannot be asked (%lu)", GetLastError()); // one with administrator rights
}

} // namespace

size_t CurrentKeyboardLayout(const std::vector<KeyboardLayoutName>& all, DWORD layout)
{
    const size_t first = size_t(std::ranges::find(all, layout, &KeyboardLayoutName::layout) - all.begin());
    if (first == all.size() || !all[first].method)
        return first;
    TF_INPUTPROCESSORPROFILE on{};
    if (const auto methods = InputMethods(); methods && methods->GetActiveProfile(kKeyboards, &on) == S_OK && IsMethod(on, LOWORD(layout)))
        for (size_t i = first; i < all.size(); ++i)
            if (all[i].layout == layout && IsEqualGUID(all[i].service, on.clsid) && IsEqualGUID(all[i].profile, on.guidProfile))
                return i;
    return first;
}

size_t NextKeyboardLayout(size_t current, size_t count, bool back)
{
    if (current >= count)
        return 0;
    return (current + (back ? count - 1 : 1)) % count;
}

std::optional<KeyboardLayoutChoice> LayoutSwitch::Next(bool back)
{
    const HWND front = GetForegroundWindow();
    KeyboardLayoutChoice choice{InstalledKeyboardLayouts()};
    if (!front || choice.all.size() < 2)
        return std::nullopt;
    const HWND typing = TypingWindow(front);
    const DWORD now = LayoutOf(GetWindowThreadProcessId(typing, nullptr));
    size_t from = choice.all.size();
    if (window_ == front) // pressed again before the window has taken the last one: on from that
        from = size_t(std::ranges::find_if(choice.all,
                                           [&](const KeyboardLayoutName& n) {
                                               return n.layout == wanted_.layout && IsEqualGUID(n.service, wanted_.service) &&
                                                      IsEqualGUID(n.profile, wanted_.profile);
                                           }) -
                      choice.all.begin());
    if (from == choice.all.size())
        from = CurrentKeyboardLayout(choice.all, now);
    choice.before = from;
    choice.current = NextKeyboardLayout(from, choice.all.size(), back);
    window_ = front, wanted_ = choice.all[choice.current], again_ = false;
    if (wanted_.method)
        if (const auto methods = InputMethods()) {
            const HRESULT set = methods->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, LOWORD(wanted_.layout), wanted_.service, wanted_.profile, nullptr,
                                                         TF_IPPMF_FORSESSION | TF_IPPMF_DONTCARECURRENTINPUTLANGUAGE);
            if (FAILED(set))
                Log(L"layouts: the input method could not be chosen (%08lX)", set);
        }
    // The input method alone does not change the language in every app.
    if (LayoutOf(GetWindowThreadProcessId(typing, nullptr)) != wanted_.layout)
        Ask(typing, wanted_.layout);
    Log(L"layouts: Win+Space, %08lX to %08lX", now, wanted_.layout);
    return choice;
}

LayoutSwitch::Outcome LayoutSwitch::Settle()
{
    const HWND front = GetForegroundWindow();
    if (!window_ || front != window_) { // another window by now: it was not asked
        window_ = nullptr;
        return Outcome::Done;
    }
    const DWORD now = LayoutOf(GetWindowThreadProcessId(TypingWindow(front), nullptr));
    if (now == wanted_.layout) {
        window_ = nullptr;
        return Outcome::Done;
    }
    if (!again_) {
        again_ = true;
        Ask(front, wanted_.layout); // some listen in their main window only
        return Outcome::Again;
    }
    window_ = nullptr;
    wchar_t cls[128] = {};
    GetClassNameW(front, cls, ARRAYSIZE(cls));
    Log(L"layouts: a window of the class %s keeps %08lX instead of %08lX", cls, now, wanted_.layout);
    return Outcome::Kept;
}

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
    const auto methods = InputMethods();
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
        if (methods && UsesInputMethods(name.layout) &&
            std::count_if(handles, handles + n, [&](HKL h) { return LOWORD(reinterpret_cast<uintptr_t>(h)) == LOWORD(name.layout); }) == 1)
            if (std::vector<KeyboardLayoutName> own = MethodsOf(*methods, name); !own.empty()) {
                std::ranges::move(own, std::back_inserter(names));
                continue;
            }
        names.push_back(std::move(name));
    }
    return names;
}

} // namespace wuyou
