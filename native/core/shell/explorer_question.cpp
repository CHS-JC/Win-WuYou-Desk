#include "shell/explorer_question.h"

#include "localization.h"
#include "log.h"
#include "settings.h"

#include <commctrl.h>

#include <format>

namespace wuyou {

namespace {

constexpr int kKeep = 100, kBack = 101;

std::wstring AnswerPath()
{
    const std::wstring dir = DataDirectory();
    return dir.empty() ? std::wstring{} : dir + L"\\explorer-closed-ok.txt";
}

// "26300.10253": the second number changes with each update.
std::wstring WindowsBuild()
{
    constexpr wchar_t kKey[] = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    wchar_t build[32] = {};
    DWORD size = sizeof(build), revision = 0;
    RegGetValueW(HKEY_LOCAL_MACHINE, kKey, L"CurrentBuildNumber", RRF_RT_REG_SZ, nullptr, build, &size);
    size = sizeof(revision);
    RegGetValueW(HKEY_LOCAL_MACHINE, kKey, L"UBR", RRF_RT_REG_DWORD, nullptr, &revision, &size);
    return std::format(L"{}.{}", build, revision);
}

} // namespace

struct ExplorerQuestionDialog {
    static HRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM, LONG_PTR data)
    {
        auto* self = reinterpret_cast<ExplorerQuestion*>(data);
        if (m == TDN_CREATED) {
            self->dialog_ = h;
            SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
            PostMessageW(h, TDM_SET_PROGRESS_BAR_RANGE, 0, MAKELPARAM(0, kExplorerAnswerMs / 100));
        } else if (m == TDN_TIMER) {
            PostMessageW(h, TDM_SET_PROGRESS_BAR_POS, w / 100, 0);
            if (w >= kExplorerAnswerMs || self->closed_)
                PostMessageW(h, TDM_CLICK_BUTTON, kBack, 0);
        } else if (m == TDN_DESTROYED) {
            self->dialog_ = nullptr;
        }
        return S_OK;
    }
};

bool ExplorerQuestionAnswered() { return ReadTextFile(AnswerPath()) == WindowsBuild(); }

void ExplorerQuestion::Ask(std::function<void(bool keep)> answered)
{
    Close();
    closed_ = false;
    thread_ = std::thread([this, answered = std::move(answered)] {
        // Not linked: the entry exists only in the version of the library that the manifest asks for.
        const auto show = reinterpret_cast<decltype(&TaskDialogIndirect)>(GetProcAddress(LoadLibraryW(L"comctl32.dll"), "TaskDialogIndirect"));
        const TASKDIALOG_BUTTON buttons[] = {{kKeep, Tr(L"Everything works")}, {kBack, Tr(L"Bring Explorer back")}};
        TASKDIALOGCONFIG config{sizeof(config)};
        config.dwFlags = TDF_CALLBACK_TIMER | TDF_SHOW_PROGRESS_BAR | TDF_ALLOW_DIALOG_CANCELLATION;
        config.pszWindowTitle = L"WuYou";
        config.pszMainInstruction = Tr(L"Windows Explorer is closed. Does everything work?");
        config.pszContent = Tr(L"Check the desktop, the bar and a screenshot. Without an answer Explorer comes back by itself in 30 seconds.");
        config.cButtons = ARRAYSIZE(buttons);
        config.pButtons = buttons;
        config.nDefaultButton = kBack;
        config.pfCallback = &ExplorerQuestionDialog::Proc;
        config.lpCallbackData = reinterpret_cast<LONG_PTR>(this);
        int button = kBack;
        const HRESULT hr = show ? show(&config, &button, nullptr, nullptr) : E_NOTIMPL;
        if (FAILED(hr))
            Log(L"explorer: the question could not be asked (0x%08lX)", static_cast<unsigned long>(hr));
        if (closed_)
            return;
        const bool keep = SUCCEEDED(hr) && button == kKeep;
        Log(L"explorer: %s", keep ? L"everything works, it stays closed" : L"not confirmed, it comes back");
        if (keep && !WriteTextFile(AnswerPath(), WindowsBuild()))
            Log(L"explorer: the answer could not be kept; asked again next time");
        answered(keep);
    });
}

void ExplorerQuestion::Close()
{
    closed_ = true;
    if (const HWND dialog = dialog_)
        PostMessageW(dialog, TDM_CLICK_BUTTON, kBack, 0);
    if (thread_.joinable())
        thread_.join();
}

} // namespace wuyou
