#include "shell/files_program.h"

#include "log.h"
#include "shell/folder_stacks.h"
#include "shell/shell_launch.h"
#include "win32_path.h"

#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>

#include <atomic>

namespace atrium {

namespace {

constexpr wchar_t kProgram[] = L"AtriumFiles.exe";
constexpr wchar_t kThisPc[] = L"shell:MyComputerFolder";
constexpr wchar_t kOurDefault[] = L"AtriumDefault"; // beside the default action: Atrium set it
constexpr const wchar_t* kFolderClasses[] = {L"Software\\Classes\\Directory", L"Software\\Classes\\Drive"};

std::atomic<bool> g_on{false};

const std::wstring& ProgramPath()
{
    static const std::wstring kPath = [] {
        const std::wstring exe = ModulePath();
        const size_t slash = exe.find_last_of(L'\\');
        return slash == std::wstring::npos ? std::wstring{} : exe.substr(0, slash + 1) + kProgram;
    }();
    return kPath;
}

// What the program takes for `target`; empty: only Explorer can show it.
std::wstring FolderArgument(const std::wstring& target)
{
    if (target.empty() || _wcsicmp(target.c_str(), kThisPc) == 0)
        return kThisPc;
    if (!target.starts_with(L"shell:") && !target.starts_with(L"::{"))
        return FormatExplorerFolderArg(target);
    std::wstring folder;
    PIDLIST_ABSOLUTE id = nullptr;
    if (SUCCEEDED(SHParseDisplayName(target.c_str(), nullptr, &id, 0, nullptr)) && id) {
        wchar_t path[MAX_PATH] = {};
        if (SHGetPathFromIDListW(id, path) && PathIsDirectoryW(path))
            folder = FormatExplorerFolderArg(path);
        CoTaskMemFree(id);
    }
    return folder;
}

bool Start(std::wstring parameters)
{
    LaunchRequest req;
    req.target = FilesProgram();
    if (req.target.empty())
        return false;
    req.parameters = std::move(parameters);
    req.kind = LaunchTargetKind::Executable;
    AllowSetForegroundWindow(ASFW_ANY);
    ShellLaunchAsync(std::move(req));
    return true;
}

std::wstring VerbCommand(const std::wstring& openKey)
{
    wchar_t text[1024] = {};
    DWORD size = sizeof(text);
    RegGetValueW(HKEY_CURRENT_USER, (openKey + L"\\command").c_str(), nullptr, RRF_RT_REG_SZ, nullptr, text, &size);
    return text;
}

bool OurCommand(const std::wstring& command) { return StrStrIW(command.c_str(), kProgram) != nullptr; }

bool KeyThere(const std::wstring& path)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    RegCloseKey(key);
    return true;
}

bool WriteVerb(const std::wstring& openKey, const std::wstring& command)
{
    HKEY key = nullptr;
    // Its parents stay ordinary keys: under a volatile one no other program could keep a verb of its own.
    if (RegCreateKeyExW(HKEY_CURRENT_USER, openKey.substr(0, openKey.find_last_of(L'\\')).c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS)
        return false;
    RegCloseKey(key);
    if (RegCreateKeyExW(HKEY_CURRENT_USER, (openKey + L"\\command").c_str(), 0, nullptr, REG_OPTION_VOLATILE, KEY_WRITE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS)
        return false;
    const bool ok = RegSetValueExW(key, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()), DWORD((command.size() + 1) * sizeof(wchar_t))) ==
                        ERROR_SUCCESS &&
                    // Empty on purpose: Windows' own handler, inherited otherwise, would be asked before the command.
                    RegSetValueExW(key, L"DelegateExecute", 0, REG_SZ, reinterpret_cast<const BYTE*>(L""), sizeof(wchar_t)) == ERROR_SUCCESS;
    RegCloseKey(key);
    return ok;
}

// Windows names no default action for folders ("none"), so a plain open would pass the command by. The action's name
// lies in the class's `shell` key; left behind by a power cut, it leads to Windows' own "open".
std::wstring DefaultVerb(const std::wstring& shellKey)
{
    wchar_t text[256] = {};
    DWORD size = sizeof(text);
    RegGetValueW(HKEY_CURRENT_USER, shellKey.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, text, &size);
    return text;
}

bool OurDefaultVerb(const std::wstring& shellKey)
{
    return RegGetValueW(HKEY_CURRENT_USER, shellKey.c_str(), kOurDefault, RRF_RT_REG_DWORD, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

void SetDefaultVerb(const std::wstring& shellKey)
{
    const DWORD ours = 1;
    if (RegSetKeyValueW(HKEY_CURRENT_USER, shellKey.c_str(), kOurDefault, REG_DWORD, &ours, sizeof(ours)) == ERROR_SUCCESS)
        RegSetKeyValueW(HKEY_CURRENT_USER, shellKey.c_str(), nullptr, REG_SZ, L"open", 5 * sizeof(wchar_t));
}

bool DropDefaultVerb(const std::wstring& shellKey)
{
    if (!OurDefaultVerb(shellKey))
        return false;
    if (DefaultVerb(shellKey) == L"open") // else another program's by now
        RegDeleteKeyValueW(HKEY_CURRENT_USER, shellKey.c_str(), L"");
    RegDeleteKeyValueW(HKEY_CURRENT_USER, shellKey.c_str(), kOurDefault);
    return true;
}

} // namespace

void UseFilesProgram(bool on)
{
    if (g_on.exchange(on) != on)
        Log(L"files: folders open in %s", FilesProgram().empty() ? L"File Explorer" : kProgram);
}

std::wstring FilesProgram()
{
    return g_on.load() && !ProgramPath().empty() && GetFileAttributesW(ProgramPath().c_str()) != INVALID_FILE_ATTRIBUTES ? ProgramPath() : std::wstring{};
}

bool IsFilesProgram(const std::wstring& exe) { return !exe.empty() && _wcsicmp(exe.c_str(), ProgramPath().c_str()) == 0; }

bool IsExplorerKey(std::wstring_view key)
{
    const std::wstring name(key);
    if (_wcsicmp(name.c_str(), L"microsoft.windows.explorer") == 0)
        return true;
    wchar_t windows[MAX_PATH] = {};
    return GetWindowsDirectoryW(windows, MAX_PATH) != 0 && _wcsicmp(name.c_str(), (std::wstring(windows) + L"\\explorer.exe").c_str()) == 0;
}

bool OpenInFilesProgram(const std::wstring& target, bool reuse)
{
    if (FilesProgram().empty())
        return false;
    const std::wstring folder = FolderArgument(target);
    return !folder.empty() && Start((reuse ? L"--reuse " : L"") + folder);
}

void ShowItemInFolder(const std::wstring& item)
{
    if (item.empty() || Start(L"/select,\"" + item + L"\""))
        return;
    if (PIDLIST_ABSOLUTE id = ILCreateFromPathW(item.c_str())) {
        SHOpenFolderAndSelectItems(id, 0, nullptr, 0);
        ILFree(id);
    }
}

void SetFolderVerb(bool on)
{
    const std::wstring program = on ? FilesProgram() : std::wstring{};
    const std::wstring command = L"\"" + program + L"\" \"%1\"";
    bool changed = false;
    for (const wchar_t* folderClass : kFolderClasses) {
        const std::wstring shellKey = std::wstring(folderClass) + L"\\shell", openKey = shellKey + L"\\open";
        const std::wstring now = VerbCommand(openKey);
        if (!program.empty()) {
            if (now == command && OurDefaultVerb(shellKey))
                continue;
            if ((!OurCommand(now) && KeyThere(openKey)) || (!OurDefaultVerb(shellKey) && !DefaultVerb(shellKey).empty())) {
                Log(L"files: %s has a file manager of its own, left as it is", folderClass);
                continue;
            }
            changed = true;
            if (WriteVerb(openKey, command))
                SetDefaultVerb(shellKey);
            else
                Log(L"files: folders of other programs could not be taken (%s)", folderClass);
            continue;
        }
        changed |= DropDefaultVerb(shellKey);
        if (OurCommand(now)) {
            changed = true;
            RegDeleteTreeW(HKEY_CURRENT_USER, openKey.c_str());
            RegDeleteKeyW(HKEY_CURRENT_USER, (openKey + L"\\command").c_str());
            RegDeleteKeyW(HKEY_CURRENT_USER, openKey.c_str());
        }
    }
    if (!changed)
        return;
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    Log(L"files: folders of other programs open in %s", program.empty() ? L"File Explorer again" : kProgram);
}

} // namespace atrium
