// WorkDesk as the bar has it: what lies there (shell/work_desk.h), its panel (ui/work_desk_panel.h), and the clipboard, from
// which screenshots are picked up; and a phone that is connected (shell/phone_link.h). Only while the setting is on is
// anything of it running, and what has to do with a phone only while there is one.
#pragma once

#include "shell/phone_link.h"
#include "shell/work_desk.h"
#include "ui/work_desk_panel.h"

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace wuyou {

class WorkDeskHost {
public:
    struct Options {
        bool on = true, screenshots = true;
        bool onlyHere = false; // Windows' own file of a screenshot goes
        bool cable = true;     // a phone on the cable hands over what its camera adds
        bool operator==(const Options&) const = default;
    };
    explicit WorkDeskHost(HINSTANCE instance);
    ~WorkDeskHost();
    WorkDeskHost(const WorkDeskHost&) = delete;
    WorkDeskHost& operator=(const WorkDeskHost&) = delete;

    void Apply(const Options& options, float radius);
    bool On() const { return desk_ != nullptr; }
    bool Full() const { return full_; }
    void Open(RECT entry, RECT bar, bool dragging = false);
    void Drop(IDataObject* data);
    void Drop(std::vector<std::wstring> files);
    void Close(bool pinnedToo); // pinned, it stays while other windows are used
    bool Visible() const { return panel_ && panel_->Visible(); }
    bool Holds() const { return Visible() && !panel_->Pinned(); } // the bar stays for it
    ULONGLONG LastClosed() const { return panel_ ? panel_->LastClosed() : 0; }
    void SetMenu(GlassMenu* menu);
    bool Copy(const std::wstring& path); // one that lies there, into the clipboard

    std::function<void(bool full)> onFull; // the first thing came, or the last went
    std::function<void()> onClosed;
    std::function<void(std::wstring title, std::wstring body, std::wstring path)> onCame; // from a phone; path: the file, empty for a text

private:
    static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l);
    WorkDeskPanel& Panel();
    void Changed();
    void Listen();
    void Screenshot();
    void TellPhone(); // what was just copied here
    void ConnectPhone(bool on);
    void Hear(const std::vector<std::wstring>& line);
    void ShowPhone();
    void Gone(); // something was deleted: it can be brought back for a moment

    HINSTANCE instance_;
    HWND host_ = nullptr;
    std::unique_ptr<WorkDesk> desk_;
    std::unique_ptr<WorkDeskPanel> panel_;
    GlassMenu* menu_ = nullptr;
    float radius_ = 24;
    Options options_{.on = false};
    bool full_ = false, listening_ = false;
    std::unique_ptr<PhoneLink> link_;
    DeskPhoneView phone_;        // by Wi-Fi
    std::wstring cable_;         // the phone on the cable, empty: none
    bool cableLocked_ = false, cableAsked_ = false;
    ULONGLONG asked_ = 0; // when the link was last asked for something: it may just have been ending
    HDEVNOTIFY plugs_ = nullptr;
    FILETIME shotAt_{};
    uint64_t lastShot_ = 0; // of the last one's px: some programs hand over the same one twice
};

} // namespace wuyou
