#include "shell/file_dialogs.h"

#include "log.h"
#include "settings.h"
#include "shell/files_program.h"
#include "win32_path.h"

#include <windows.h>
#include <shlwapi.h>

#include <format>
#include <string>

namespace wuyou {

namespace {

constexpr wchar_t kLibrary[] = L"WuYouDialogs";
constexpr const wchar_t* kClasses[] = {
    L"Software\\Classes\\CLSID\\{DC1C5A9C-E88A-4DDE-A5A1-60F82A20AEF7}", // FileOpenDialog
    L"Software\\Classes\\CLSID\\{C0B4E2F3-BA21-4773-8DBA-335EC946EB8B}", // FileSaveDialog
};

std::wstring ServerKey(const wchar_t* classKey) { return std::wstring(classKey) + L"\\InprocServer32"; }

std::wstring Server(const wchar_t* classKey)
{
    wchar_t text[1024] = {};
    DWORD size = sizeof(text);
    RegGetValueW(HKEY_CURRENT_USER, ServerKey(classKey).c_str(), nullptr, RRF_RT_REG_SZ, nullptr, text, &size);
    return text;
}

bool Ours(const std::wstring& server) { return StrStrIW(server.c_str(), kLibrary) != nullptr; }

std::wstring CopiesFolder() { return DataDirectory() + L"\\dialogs"; }

// Copies no program holds any more, except `keep`.
void DropCopies(const std::wstring& keep)
{
    WIN32_FIND_DATAW found{};
    const HANDLE find = FindFirstFileW((CopiesFolder() + L"\\" + kLibrary + L"-*.dll").c_str(), &found);
    if (find == INVALID_HANDLE_VALUE)
        return;
    do {
        const std::wstring copy = CopiesFolder() + L"\\" + found.cFileName;
        if (_wcsicmp(copy.c_str(), keep.c_str()) != 0)
            DeleteFileW(copy.c_str()); // refused while in use: the next time then
    } while (FindNextFileW(find, &found));
    FindClose(find);
}

// The library stays loaded in every program that has asked for a file, so a copy is registered: WuYou's own folder must
// not be held by them when it is updated or removed. Each version has a copy of its own name. Empty: none could be made.
std::wstring Copy()
{
    const std::wstring exe = ModulePath();
    const std::wstring source = exe.substr(0, exe.find_last_of(L'\\') + 1) + kLibrary + L".dll";
    WIN32_FILE_ATTRIBUTE_DATA data{}, there{};
    if (!GetFileAttributesExW(source.c_str(), GetFileExInfoStandard, &data))
        return {};
    const std::wstring copy = std::format(L"{}\\{}-{:x}{:08x}-{:x}.dll", CopiesFolder(), kLibrary, data.ftLastWriteTime.dwHighDateTime,
                                          data.ftLastWriteTime.dwLowDateTime, data.nFileSizeLow);
    if (GetFileAttributesExW(copy.c_str(), GetFileExInfoStandard, &there) && there.nFileSizeLow == data.nFileSizeLow)
        return copy;
    CreateDirectoryW(CopiesFolder().c_str(), nullptr);
    const std::wstring part = copy + L".new"; // never half a library under its name
    if (CopyFileW(source.c_str(), part.c_str(), FALSE) && MoveFileExW(part.c_str(), copy.c_str(), MOVEFILE_REPLACE_EXISTING))
        return copy;
    Log(L"file dialogs: %s could not be copied (%lu)", source.c_str(), GetLastError());
    DeleteFileW(part.c_str());
    return {};
}

bool SetText(HKEY key, const wchar_t* name, const std::wstring& text)
{
    return RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(text.c_str()), DWORD((text.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

bool Register(const wchar_t* classKey, const std::wstring& library, const std::wstring& program)
{
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Classes\\CLSID", 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    RegCloseKey(key);
    if (RegCreateKeyExW(HKEY_CURRENT_USER, ServerKey(classKey).c_str(), 0, nullptr, REG_OPTION_VOLATILE, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    // The library's own path last: a program that looks meanwhile finds Windows' class or a whole one. WuYouFiles: read by
    // native/dialogs/picker.cpp.
    const bool ok = SetText(key, L"ThreadingModel", L"Apartment") && SetText(key, L"WuYouFiles", program) && SetText(key, nullptr, library);
    RegCloseKey(key);
    return ok;
}

void Unregister(const wchar_t* classKey)
{
    RegDeleteKeyW(HKEY_CURRENT_USER, ServerKey(classKey).c_str());
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, classKey, 0, KEY_READ, &key) != ERROR_SUCCESS)
        return;
    DWORD keys = 0, values = 0;
    const bool empty =
        RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, &keys, nullptr, nullptr, &values, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS && !keys &&
        !values;
    RegCloseKey(key);
    if (empty)
        RegDeleteKeyW(HKEY_CURRENT_USER, classKey);
}

} // namespace

void SetFileDialogs(bool on)
{
    const std::wstring program = on ? FilesProgram() : std::wstring{};
    const std::wstring library = program.empty() ? std::wstring{} : Copy();
    bool changed = false;
    for (const wchar_t* classKey : kClasses) {
        const std::wstring now = Server(classKey);
        if (library.empty()) {
            if (Ours(now))
                changed = true, Unregister(classKey);
            continue;
        }
        if (!now.empty() && !Ours(now)) {
            Log(L"file dialogs: %s shows them already, left as it is", now.c_str());
            continue;
        }
        if (now == library)
            continue;
        changed = true;
        if (!Register(classKey, library, program)) {
            Log(L"file dialogs: could not be taken (%s)", classKey);
            Unregister(classKey);
        }
    }
    DropCopies(library);
    if (changed)
        Log(L"file dialogs: other programs' are %s", library.empty() ? L"Windows' own again" : L"shown by the file manager");
}

} // namespace wuyou
