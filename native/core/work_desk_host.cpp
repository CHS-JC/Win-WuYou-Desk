#include "work_desk_host.h"

#include "localization.h"
#include "log.h"
#include "shell/desk_data.h"
#include "shell/files_program.h"
#include "shell/shell_launch.h"
#include "ui/glass_menu.h"

#include <dbt.h>

#include <cwctype>
#include <format>
#include <utility>

namespace wuyou {

namespace {

constexpr UINT WM_DESK = WM_APP + 1, WM_PHONE = WM_APP + 2;
constexpr UINT_PTR kUndoTimer = 1, kShotTimer = 2, kSavedTimer = 3, kLinkTimer = 4, kCableTimer = 5;
constexpr UINT kUndoMs = 8000; // that long a deleted one can be brought back
constexpr UINT kShotMs = 150;  // the clipboard is filled in several steps
constexpr UINT kSavedMs = 4000; // by then Windows has saved its own file of a screenshot
constexpr UINT kLinkMs = 12000; // the link answers in less than one second
constexpr UINT kCableMs = 3000; // after the start: what is plugged in already
constexpr ULONGLONG kEndingMs = 2000;
constexpr size_t kMostClip = 100000;

std::wstring Stamp(const wchar_t* what)
{
    SYSTEMTIME t{};
    GetLocalTime(&t);
    return std::format(L"{} {:04}-{:02}-{:02} {:02}.{:02}.{:02}", what, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
}

uint64_t Hash(const std::vector<uint8_t>& bytes)
{
    uint64_t h = 14695981039346656037ULL ^ bytes.size();
    for (size_t i = 0; i < bytes.size(); i += 61)
        h = (h ^ bytes[i]) * 1099511628211ULL;
    return h;
}

// The first words of a text, in one line.
std::wstring Beginning(const std::wstring& text)
{
    std::wstring out;
    for (const wchar_t c : text) {
        if (!iswspace(c))
            out += c;
        else if (!out.empty() && out.back() != L' ')
            out += L' ';
        if (out.size() >= 120)
            return out + L"...";
    }
    return out;
}

} // namespace

WorkDeskHost::WorkDeskHost(HINSTANCE instance) : instance_(instance)
{
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = Proc;
    wc.hInstance = instance;
    wc.lpszClassName = L"WuYouWorkDesk";
    RegisterClassExW(&wc);
    host_ = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, nullptr);
    if (host_)
        SetWindowLongPtrW(host_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
}

WorkDeskHost::~WorkDeskHost()
{
    Apply({.on = false}, radius_);
    if (host_) {
        SetWindowLongPtrW(host_, GWLP_USERDATA, 0);
        DestroyWindow(host_);
    }
}

LRESULT CALLBACK WorkDeskHost::Proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    auto* self = reinterpret_cast<WorkDeskHost*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!self || !self->desk_)
        return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_DESK: self->Changed(); return 0;
    case WM_PHONE:
        if (self->link_) {
            for (const auto& line : self->link_->Take())
                self->Hear(line);
        }
        return 0;
    case WM_DEVICECHANGE:
        if (w == DBT_DEVICEARRIVAL && self->options_.cable && l &&
            reinterpret_cast<const DEV_BROADCAST_HDR*>(l)->dbch_devicetype == DBT_DEVTYP_DEVICEINTERFACE &&
            IsPhoneDevice(reinterpret_cast<const DEV_BROADCAST_DEVICEINTERFACE_W*>(l)->dbcc_name))
            SetTimer(h, kCableTimer, 500, nullptr); // one phone comes as several
        return TRUE;
    case WM_CLIPBOARDUPDATE: SetTimer(h, kShotTimer, kShotMs, nullptr); return 0;
    case WM_TIMER:
        KillTimer(h, w);
        if (w == kShotTimer)
            self->Screenshot(), self->TellPhone();
        else if (w == kLinkTimer)
            self->Hear({L"fail", L"start"});
        else if (w == kCableTimer && !self->cableAsked_ && PhonePluggedIn()) {
            if (!self->link_)
                self->link_ = std::make_unique<PhoneLink>(h, WM_PHONE);
            self->asked_ = GetTickCount64();
            self->cableAsked_ = self->link_->Ask("usb", L"on");
        } else if (w == kSavedTimer)
            self->desk_->BinSavedShots(self->shotAt_);
        else if (w == kUndoTimer)
            self->desk_->Forget(), self->Changed();
        return 0;
    default: return DefWindowProcW(h, m, w, l);
    }
}

void WorkDeskHost::Apply(const Options& options, float radius)
{
    const bool on = options.on, cable = options.on && options.cable;
    options_ = options;
    radius_ = radius;
    if (panel_)
        panel_->SetRadius(radius);
    if (on && !desk_ && host_) {
        desk_ = std::make_unique<WorkDesk>(host_, WM_DESK);
        desk_->SetActive(true);
        Log(L"workdesk: on");
    } else if (!on && desk_) {
        KillTimer(host_, kUndoTimer);
        KillTimer(host_, kShotTimer);
        KillTimer(host_, kSavedTimer);
        KillTimer(host_, kLinkTimer);
        link_.reset();
        phone_ = {}, cable_.clear(), cableAsked_ = false;
        panel_.reset();
        desk_.reset(); // what lies there stays for when it is turned on again, until the next sign-in
        if (std::exchange(full_, false) && onFull)
            onFull(false);
        Log(L"workdesk: off");
    }
    if (cable && !plugs_ && host_) {
        plugs_ = WatchPhones(host_);
        SetTimer(host_, kCableTimer, kCableMs, nullptr);
    } else if (!cable && plugs_) {
        KillTimer(host_, kCableTimer);
        UnregisterDeviceNotification(std::exchange(plugs_, nullptr));
        if (link_)
            link_->Tell("usb", L"off");
        cableAsked_ = false, cable_.clear();
        ShowPhone();
    }
    Listen();
}

void WorkDeskHost::Listen()
{
    const bool on = desk_ && (options_.screenshots || phone_.stage == DeskPhone::Connected);
    if (on == listening_ || !host_)
        return;
    listening_ = on ? AddClipboardFormatListener(host_) != FALSE : (RemoveClipboardFormatListener(host_), false);
}

WorkDeskPanel& WorkDeskHost::Panel()
{
    if (panel_)
        return *panel_;
    panel_ = std::make_unique<WorkDeskPanel>(instance_);
    panel_->SetRadius(radius_);
    panel_->menu = menu_;
    panel_->onClosed = [this] {
        if (onClosed)
            onClosed();
    };
    panel_->onCopy = [this](const DeskItem& i) {
        if (CopyToClipboard(host_, i))
            panel_->Copied(i.path);
    };
    panel_->onOpen = [](const DeskItem& i) { ShellLaunchAsync({.target = i.path, .kind = LaunchTargetKind::Document}); };
    panel_->onShowFile = [](const DeskItem& i) { ShowItemInFolder(i.path); };
    panel_->onRemove = [this](const DeskItem& i) { desk_->Remove(i.path), Gone(); };
    panel_->onClear = [this] { desk_->Clear(), Gone(); };
    panel_->onUndo = [this] { desk_->Undo(), Changed(); };
    panel_->onPaste = [this] {
        DeskCargo cargo;
        if (TakeClipboard(host_, cargo))
            Put(*desk_, std::move(cargo), Stamp(Tr(L"Picture")));
    };
    panel_->onDrop = [this](IDataObject* data) { Drop(data); };
    panel_->onPhone = [this](bool on) { ConnectPhone(on); };
    panel_->onNewCode = [this] {
        if (link_)
            link_->Tell("renew");
    };
    ShowPhone();
    panel_->Show(desk_->Latest(), desk_->Coming(), desk_->CanUndo());
    return *panel_;
}

void WorkDeskHost::SetMenu(GlassMenu* menu)
{
    menu_ = menu;
    if (panel_)
        panel_->menu = menu;
}

void WorkDeskHost::Gone()
{
    SetTimer(host_, kUndoTimer, kUndoMs, nullptr);
    Changed();
}

void WorkDeskHost::Changed()
{
    std::vector<DeskItem> items = desk_->Latest();
    const bool full = !items.empty();
    if (link_)
        link_->Tell("changed");
    if (panel_)
        panel_->Show(std::move(items), desk_->Coming(), desk_->CanUndo());
    if (std::exchange(full_, full) != full && onFull)
        onFull(full);
}

void WorkDeskHost::Screenshot()
{
    if (!options_.screenshots || !desk_ || !IsScreenshot(LookAtClipboard()))
        return;
    DeskCargo cargo;
    if (!TakeClipboard(host_, cargo, true) || (cargo.dib.empty() && cargo.files.empty()))
        return;
    const uint64_t hash = Hash(cargo.dib.empty() ? cargo.files.front().bytes : cargo.dib);
    if (std::exchange(lastShot_, hash) == hash)
        return;
    Put(*desk_, std::move(cargo), Stamp(Tr(L"Screenshot")));
    if (options_.onlyHere) {
        GetSystemTimeAsFileTime(&shotAt_);
        SetTimer(host_, kSavedTimer, kSavedMs, nullptr);
    }
}

bool WorkDeskHost::Copy(const std::wstring& path)
{
    if (!desk_)
        return false;
    for (const DeskItem& i : desk_->Latest()) {
        if (i.path == path)
            return CopyToClipboard(host_, i) && (panel_ ? panel_->Copied(path) : void(), true);
    }
    return false;
}

void WorkDeskHost::TellPhone()
{
    if (!link_ || phone_.stage != DeskPhone::Connected)
        return;
    const ClipboardTrace t = LookAtClipboard();
    DeskCargo cargo;
    if (!t.text || t.files || t.here || t.ours || !TakeClipboard(host_, cargo) || cargo.text.empty() || cargo.text.size() > kMostClip)
        return;
    link_->Tell("clip", cargo.text);
}

void WorkDeskHost::ConnectPhone(bool on)
{
    KillTimer(host_, kLinkTimer);
    phone_ = {.stage = on ? DeskPhone::Starting : DeskPhone::Off};
    if (!on) {
        if (link_)
            link_->Tell("lan", L"off");
        Log(L"phone: disconnected");
    } else {
        if (!link_)
            link_ = std::make_unique<PhoneLink>(host_, WM_PHONE);
        asked_ = GetTickCount64();
        if (!link_->Ask("lan", L"on"))
            return Hear({L"fail", L"start"});
        SetTimer(host_, kLinkTimer, kLinkMs, nullptr);
    }
    ShowPhone();
}

// What the link says (rust/link/src/main.rs). Names and texts are not logged.
void WorkDeskHost::Hear(const std::vector<std::wstring>& line)
{
    const auto value = [&](size_t i) { return i < line.size() ? line[i] : std::wstring{}; };
    const std::wstring& word = line.front();
    if (word == L"text") {
        if (CopyTextToClipboard(host_, value(1)) && onCame)
            onCame(TrFormat(L"Text from %s", value(2).c_str()), Beginning(value(1)), {});
        desk_->AddText(value(1));
        return;
    }
    if (word == L"file") {
        const std::wstring path = value(1);
        if (onCame)
            onCame(TrFormat(L"From %s", value(2).c_str()), path.substr(path.find_last_of(L'\\') + 1), path);
        return;
    }
    const DeskPhone was = phone_.stage;
    if (word == L"ready" && was != DeskPhone::Off) {
        KillTimer(host_, kLinkTimer);
        phone_ = {.stage = DeskPhone::Waiting, .modules = _wtoi(value(2).c_str())};
        const std::wstring modules = value(3);
        if (phone_.modules < 1 || phone_.modules > 177 || modules.size() != size_t(phone_.modules) * size_t(phone_.modules))
            return Hear({L"fail", L"code"});
        for (const wchar_t c : modules)
            phone_.code.push_back(c == L'1');
        Log(L"phone: waiting for one");
    } else if ((word == L"phone" || word == L"away") && was != DeskPhone::Off) {
        phone_ = {.stage = DeskPhone::Connected, .name = value(1), .away = word == L"away"};
        if (was != DeskPhone::Connected)
            Log(L"phone: connected");
    } else if (word == L"gone") {
        phone_ = {};
    } else if (word == L"usb" || word == L"locked") {
        cable_ = value(1), cableLocked_ = word == L"locked";
        Log(word == L"usb" ? L"phone: one on the cable" : L"phone: one on the cable, locked");
    } else if (word == L"usbgone") {
        cable_.clear();
    } else if (word == L"fail") {
        KillTimer(host_, kLinkTimer);
        Log(L"phone: failed (%s)", value(1).c_str());
        phone_ = {.stage = DeskPhone::Failed,
                  .name = value(1) == L"network" ? Tr(L"This PC is in no Wi-Fi or home network.") : Tr(L"The connection could not be started.")};
    } else if (word == L"ended") {
        const bool asked = was == DeskPhone::Starting || was == DeskPhone::Waiting || was == DeskPhone::Connected;
        const bool again = GetTickCount64() - std::exchange(asked_, 0) < kEndingMs; // it was ending as it was asked, and did not hear it
        const bool cable = std::exchange(cableAsked_, false);
        cable_.clear();
        link_->Stop();
        if (again && was == DeskPhone::Starting && link_->Ask("lan", L"on"))
            return;
        if (again && cable)
            SetTimer(host_, kCableTimer, 500, nullptr);
        if (asked && was != DeskPhone::Waiting) {
            KillTimer(host_, kLinkTimer);
            phone_ = {.stage = DeskPhone::Failed, .name = Tr(L"The connection could not be started.")};
        } else if (asked) {
            phone_ = {};
        }
        Log(L"phone: the link has ended");
    } else if (word == L"log") {
        Log(L"%s", value(1).c_str());
    }
    Listen();
    ShowPhone();
}

void WorkDeskHost::ShowPhone()
{
    if (!panel_)
        return;
    if (phone_.stage == DeskPhone::Off && !cable_.empty())
        panel_->Show(DeskPhoneView{.stage = DeskPhone::Cable, .name = cable_, .away = cableLocked_});
    else
        panel_->Show(phone_);
}

void WorkDeskHost::Open(RECT entry, RECT bar, bool dragging)
{
    if (desk_ && !(dragging && Visible()))
        Panel().Open(entry, bar, dragging);
}

void WorkDeskHost::Drop(IDataObject* data)
{
    if (desk_)
        Put(*desk_, Take(data), Stamp(Tr(L"Picture")));
}

void WorkDeskHost::Drop(std::vector<std::wstring> files)
{
    if (desk_)
        desk_->AddFiles(std::move(files));
}

void WorkDeskHost::Close(bool pinnedToo)
{
    if (Visible() && (pinnedToo || !panel_->Pinned()))
        panel_->Close();
}

} // namespace wuyou
