#include "shell/touchpad_input.h"

#include "clock.h"
#include "log.h"

#include <winternl.h> // NTSTATUS, which the HID parser's declarations use
#include <hidusage.h>
#include <hidpi.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <unordered_map>

namespace atrium {

namespace {

// A precision touchpad's collection (the digitizer page's touch pad), and the usages its fingers are read by.
constexpr USAGE kDigitizerPage = 0x0D, kTouchPad = 0x05, kTipSwitch = 0x42, kConfidence = 0x47, kContactId = 0x51, kContactCount = 0x54;
constexpr USAGE kDesktopPage = 0x01, kX = 0x30, kY = 0x31;
constexpr UINT_PTR kIdleTimer = 1;
constexpr UINT kIdleMs = 50;
constexpr wchar_t kClass[] = L"AtriumTouchpad";

// mm a coordinate's physical range spans (its units a length: cm or inches, times ten to its exponent); 0 unknown.
float SpanMm(const HIDP_VALUE_CAPS& c)
{
    if (c.PhysicalMax <= c.PhysicalMin)
        return 0;
    int exponent = int(c.UnitsExp & 0xF);
    if (exponent > 7)
        exponent -= 16;
    const ULONG system = c.Units & 0xF, length = (c.Units >> 4) & 0xF;
    const double unitMm = length != 1 ? 0 : system == 1 ? 10 : system == 3 ? 25.4 : 0;
    return float(double(c.PhysicalMax - c.PhysicalMin) * unitMm * std::pow(10.0, exponent));
}

LONG LogicalSpan(const HIDP_VALUE_CAPS& c)
{
    if (c.LogicalMax > c.LogicalMin)
        return c.LogicalMax - c.LogicalMin;
    return c.BitSize > 0 && c.BitSize < 31 ? LONG((1UL << c.BitSize) - 1) : 0; // read unsigned
}

// One touchpad: where in its reports each finger is, and the pad's size.
struct Pad {
    struct Slot {
        USHORT link = 0;  // the finger's link collection
        bool id = false;  // it has a contact id (else its place in the report is its id)
        bool sure = false; // it has a confidence bit (a palm is not a finger)
    };
    std::vector<BYTE> preparsed;
    std::vector<Slot> slots;
    bool counted = false; // its reports say how many fingers (one frame may take several reports)
    USHORT countLink = 0;
    LONG minX = 0, minY = 0;
    float mmX = 0, mmY = 0; // mm a logical unit
    float widthMm = 100, heightMm = 65;
    int pending = 0; // fingers of this frame still to come
    std::vector<PadContact> frame;
    bool ok = false;

    PHIDP_PREPARSED_DATA Data() { return reinterpret_cast<PHIDP_PREPARSED_DATA>(preparsed.data()); }

    bool Load(HANDLE device)
    {
        UINT size = 0;
        if (GetRawInputDeviceInfoW(device, RIDI_PREPARSEDDATA, nullptr, &size) != 0 || size == 0)
            return false;
        preparsed.resize(size);
        if (GetRawInputDeviceInfoW(device, RIDI_PREPARSEDDATA, preparsed.data(), &size) == UINT(-1))
            return false;
        HIDP_CAPS caps{};
        if (HidP_GetCaps(Data(), &caps) != HIDP_STATUS_SUCCESS || caps.UsagePage != kDigitizerPage || caps.Usage != kTouchPad)
            return false;
        USHORT valueCount = caps.NumberInputValueCaps;
        std::vector<HIDP_VALUE_CAPS> values(valueCount);
        if (valueCount == 0 || HidP_GetValueCaps(HidP_Input, values.data(), &valueCount, Data()) != HIDP_STATUS_SUCCESS)
            return false;
        USHORT buttonCount = caps.NumberInputButtonCaps;
        std::vector<HIDP_BUTTON_CAPS> buttons(buttonCount);
        if (buttonCount > 0 && HidP_GetButtonCaps(HidP_Input, buttons.data(), &buttonCount, Data()) != HIDP_STATUS_SUCCESS)
            buttonCount = 0;
        struct Axes {
            const HIDP_VALUE_CAPS* x = nullptr;
            const HIDP_VALUE_CAPS* y = nullptr;
            bool id = false;
        };
        std::map<USHORT, Axes> links; // in the order the fingers come in a report
        for (USHORT i = 0; i < valueCount; ++i) {
            const HIDP_VALUE_CAPS& c = values[i];
            const USAGE usage = c.IsRange ? c.Range.UsageMin : c.NotRange.Usage;
            if (c.UsagePage == kDigitizerPage && usage == kContactCount) {
                counted = true;
                countLink = c.LinkCollection;
            } else if (c.UsagePage == kDigitizerPage && usage == kContactId) {
                links[c.LinkCollection].id = true;
            } else if (c.UsagePage == kDesktopPage && usage == kX) {
                links[c.LinkCollection].x = &c;
            } else if (c.UsagePage == kDesktopPage && usage == kY) {
                links[c.LinkCollection].y = &c;
            }
        }
        for (const auto& [link, axes] : links) {
            if (!axes.x || !axes.y)
                continue;
            Slot slot;
            slot.link = link;
            slot.id = axes.id;
            for (USHORT i = 0; i < buttonCount; ++i) {
                const HIDP_BUTTON_CAPS& b = buttons[i];
                const USAGE lo = b.IsRange ? b.Range.UsageMin : b.NotRange.Usage, hi = b.IsRange ? b.Range.UsageMax : lo;
                if (b.UsagePage == kDigitizerPage && b.LinkCollection == link && kConfidence >= lo && kConfidence <= hi)
                    slot.sure = true;
            }
            if (slots.empty()) {
                // Every finger has the same ranges: the pad's size from the first. Its physical size where it
                // says (most do, in hundredths of a cm); else as wide as most, its logical units square.
                const LONG spanX = LogicalSpan(*axes.x), spanY = LogicalSpan(*axes.y);
                if (spanX <= 0 || spanY <= 0)
                    continue;
                minX = axes.x->LogicalMin;
                minY = axes.y->LogicalMin;
                float w = SpanMm(*axes.x), h = SpanMm(*axes.y);
                if (w < 25 || w > 400)
                    w = 0;
                if (h < 15 || h > 300)
                    h = 0;
                if (w == 0 && h == 0)
                    w = 105;
                if (w == 0)
                    w = h * float(spanX) / float(spanY);
                if (h == 0)
                    h = w * float(spanY) / float(spanX);
                widthMm = w;
                heightMm = h;
                mmX = w / float(spanX);
                mmY = h / float(spanY);
            }
            slots.push_back(slot);
        }
        ok = !slots.empty();
        return ok;
    }

    // One report: true once it completes a frame (`frame` then holds every finger on the pad).
    bool Report(BYTE* report, ULONG length)
    {
        const PCHAR r = reinterpret_cast<PCHAR>(report);
        if (counted) {
            ULONG count = 0;
            if (HidP_GetUsageValue(HidP_Input, kDigitizerPage, countLink, kContactCount, &count, Data(), r, length) != HIDP_STATUS_SUCCESS)
                return false; // another of the pad's reports, not its fingers'
            if (count > 0) {
                pending = int(std::min<ULONG>(count, 16)); // a new frame: this many, over this report and the next
                frame.clear();
            } else if (pending <= 0) {
                frame.clear(); // none on the pad
                return true;
            }
        } else {
            pending = int(slots.size());
            frame.clear();
        }
        for (size_t i = 0; i < slots.size() && pending > 0; ++i) {
            const Slot& slot = slots[i];
            --pending; // one counted, its tip down or (as it lifts) up
            USAGE on[16]{};
            ULONG onCount = ULONG(std::size(on));
            bool tip = false, sure = !slot.sure;
            if (HidP_GetUsages(HidP_Input, kDigitizerPage, slot.link, on, &onCount, Data(), r, length) == HIDP_STATUS_SUCCESS)
                for (ULONG k = 0; k < onCount; ++k) {
                    tip = tip || on[k] == kTipSwitch;
                    sure = sure || on[k] == kConfidence;
                }
            ULONG id = ULONG(i), x = 0, y = 0;
            if (!tip || !sure || HidP_GetUsageValue(HidP_Input, kDesktopPage, slot.link, kX, &x, Data(), r, length) != HIDP_STATUS_SUCCESS ||
                HidP_GetUsageValue(HidP_Input, kDesktopPage, slot.link, kY, &y, Data(), r, length) != HIDP_STATUS_SUCCESS)
                continue;
            if (slot.id)
                HidP_GetUsageValue(HidP_Input, kDigitizerPage, slot.link, kContactId, &id, Data(), r, length);
            frame.push_back({int(id), float(LONG(x) - minX) * mmX, float(LONG(y) - minY) * mmY});
        }
        return pending <= 0;
    }
};

// The reader thread's own: its touchpads, the swipe they make, its message-only window.
struct Reader {
    std::function<void(const PadGesture&)> push;
    std::unordered_map<HANDLE, Pad> pads;
    PadRecognizer recognizer;
    std::vector<uint64_t> buffer; // a RAWINPUT, aligned
    HWND window = nullptr;
    bool timer = false;

    Pad& PadOf(HANDLE device)
    {
        auto [it, fresh] = pads.try_emplace(device);
        if (fresh && it->second.Load(device))
            Log(L"touchpad: %zu finger(s) at once, %.0f x %.0f mm%s", it->second.slots.size(), it->second.widthMm, it->second.heightMm,
                it->second.counted ? L"" : L", no contact count");
        return it->second;
    }

    void Input(HRAWINPUT handle)
    {
        UINT size = 0;
        if (GetRawInputData(handle, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) != 0 || size == 0)
            return;
        buffer.resize((size + 7) / 8);
        if (GetRawInputData(handle, RID_INPUT, buffer.data(), &size, sizeof(RAWINPUTHEADER)) == UINT(-1))
            return;
        auto* in = reinterpret_cast<RAWINPUT*>(buffer.data());
        if (in->header.dwType != RIM_TYPEHID || in->data.hid.dwSizeHid == 0)
            return;
        Pad& pad = PadOf(in->header.hDevice);
        if (!pad.ok)
            return;
        BYTE* report = in->data.hid.bRawData;
        for (DWORD i = 0; i < in->data.hid.dwCount; ++i, report += in->data.hid.dwSizeHid)
            if (pad.Report(report, in->data.hid.dwSizeHid))
                Frame(pad);
    }

    void Frame(const Pad& pad)
    {
        recognizer.SetPad(pad.widthMm, pad.heightMm);
        const PadGesture g = recognizer.Frame(pad.frame, ClockMs());
        if (g.kind != PadGesture::Kind::None)
            push(g);
        // While fingers are on: should the pad's last report (all lifted) go missing, the swipe still ends.
        Watch(!pad.frame.empty());
    }

    void Idle()
    {
        const PadGesture g = recognizer.Idle(ClockMs());
        if (g.kind != PadGesture::Kind::None)
            push(g);
        if (!recognizer.Tracking())
            Watch(false);
    }

    void Watch(bool on)
    {
        if (on == timer)
            return;
        timer = on;
        if (on)
            SetTimer(window, kIdleTimer, kIdleMs, nullptr);
        else
            KillTimer(window, kIdleTimer);
    }

    void Device(WPARAM change, HANDLE device)
    {
        if (change == GIDC_REMOVAL) {
            pads.erase(device);
            return;
        }
        if (change == GIDC_ARRIVAL && PadOf(device).ok)
            TakeWindowsSwipes(true); // one came (or was there as reading began): Windows' own swipes off
    }
};

std::optional<DWORD> ReadDword(const wchar_t* key, const wchar_t* name)
{
    DWORD value = 0, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_DWORD, nullptr, &value, &size) != ERROR_SUCCESS)
        return std::nullopt;
    return value;
}

bool WriteDword(const wchar_t* key, const wchar_t* name, DWORD value)
{
    return RegSetKeyValueW(HKEY_CURRENT_USER, key, name, REG_DWORD, &value, sizeof(value)) == ERROR_SUCCESS;
}

} // namespace

TouchpadInput::TouchpadInput(HWND notify, UINT msg) : notify_(notify), msg_(msg)
{
    std::promise<void> ready;
    std::future<void> started = ready.get_future();
    thread_ = std::thread([this, &ready] { Run(&ready); });
    started.wait();
}

TouchpadInput::~TouchpadInput()
{
    if (const HWND h = window_.load())
        PostMessageW(h, WM_CLOSE, 0, 0);
    if (thread_.joinable())
        thread_.join();
    TakeWindowsSwipes(false);
}

void TouchpadInput::Run(std::promise<void>* ready)
{
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.lpfnWndProc = Proc;
    wc.hInstance = instance;
    wc.lpszClassName = kClass;
    RegisterClassW(&wc); // a later TouchpadInput finds it there
    Reader reader;
    reader.push = [this](const PadGesture& g) { Push(g); };
    const HWND h = CreateWindowExW(0, kClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, &reader);
    reader.window = h;
    if (h) {
        // Whichever window is in front (INPUTSINK); a touchpad that comes or goes is told (DEVNOTIFY).
        RAWINPUTDEVICE device{kDigitizerPage, kTouchPad, RIDEV_INPUTSINK | RIDEV_DEVNOTIFY, h};
        if (!RegisterRawInputDevices(&device, 1, sizeof(device))) {
            Log(L"touchpad: cannot read the touchpad (%lu)", GetLastError());
            DestroyWindow(h);
            ready->set_value();
            return;
        }
        if (HasPrecisionTouchpad())
            TakeWindowsSwipes(true);
        else
            Log(L"touchpad: no precision touchpad (yet): its swipes once one comes");
    } else {
        Log(L"touchpad: no window to read it with (%lu)", GetLastError());
    }
    window_ = h;
    ready->set_value();
    if (!h)
        return;
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0)
        DispatchMessageW(&m);
    RAWINPUTDEVICE off{kDigitizerPage, kTouchPad, RIDEV_REMOVE, nullptr};
    RegisterRawInputDevices(&off, 1, sizeof(off));
    window_ = nullptr;
    DestroyWindow(h);
}

LRESULT CALLBACK TouchpadInput::Proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_NCCREATE) {
        SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams));
        return DefWindowProcW(h, m, w, l);
    }
    auto* reader = reinterpret_cast<Reader*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    switch (m) {
    case WM_INPUT:
        if (reader)
            reader->Input(reinterpret_cast<HRAWINPUT>(l));
        break; // on to DefWindowProc: Windows' own cleanup of the input
    case WM_INPUT_DEVICE_CHANGE:
        if (reader)
            reader->Device(w, reinterpret_cast<HANDLE>(l));
        return 0;
    case WM_TIMER:
        if (reader && w == kIdleTimer)
            reader->Idle();
        return 0;
    case WM_CLOSE: PostQuitMessage(0); return 0;
    default: break;
    }
    return DefWindowProcW(h, m, w, l);
}

void TouchpadInput::Push(const PadGesture& g)
{
    {
        std::lock_guard lock(mutex_);
        if (g.kind == PadGesture::Kind::Move && !queue_.empty() && queue_.back().kind == PadGesture::Kind::Move)
            queue_.back() = g; // only the latest of moves in a row matters
        else
            queue_.push_back(g);
    }
    if (!posted_.exchange(true))
        PostMessageW(notify_, msg_, 0, 0);
}

std::vector<PadGesture> TouchpadInput::Take()
{
    posted_ = false;
    std::vector<PadGesture> out;
    std::lock_guard lock(mutex_);
    out.swap(queue_);
    return out;
}

bool HasPrecisionTouchpad()
{
    UINT count = 0;
    if (GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST)) != 0 || count == 0)
        return false;
    std::vector<RAWINPUTDEVICELIST> list(count);
    count = GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST));
    if (count == UINT(-1))
        return false;
    for (UINT i = 0; i < count; ++i) {
        if (list[i].dwType != RIM_TYPEHID)
            continue;
        RID_DEVICE_INFO info{};
        info.cbSize = sizeof(info);
        UINT size = sizeof(info);
        if (GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICEINFO, &info, &size) != UINT(-1) && info.hid.usUsagePage == kDigitizerPage &&
            info.hid.usUsage == kTouchPad)
            return true;
    }
    return false;
}

void TakeWindowsSwipes(bool take)
{
    // Windows' touchpad settings (Settings, Bluetooth & devices, Touchpad, three- and four-finger gestures,
    // Swipes): 0 nothing, else its own actions. What they were is kept in WuYou's key, a value that was not
    // there as kMissing.
    constexpr wchar_t kPadKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\PrecisionTouchPad";
    constexpr wchar_t kKeptKey[] = L"Software\\Atrium\\TouchpadSwipes";
    constexpr const wchar_t* kValues[] = {L"ThreeFingerSlideEnabled", L"FourFingerSlideEnabled"};
    constexpr DWORD kMissing = 0xFFFFFFFF;
    static std::mutex mutex;
    std::lock_guard lock(mutex);
    bool changed = false;
    for (const wchar_t* name : kValues) {
        const std::optional<DWORD> kept = ReadDword(kKeptKey, name), now = ReadDword(kPadKey, name);
        if (take) {
            if (!kept)
                WriteDword(kKeptKey, name, now ? *now : kMissing);
            if ((!now || *now != 0) && WriteDword(kPadKey, name, 0))
                changed = true;
        } else if (kept) {
            if (now && *now == 0) { // as WuYou left it: back as it was (one changed meanwhile stays)
                if (*kept == kMissing)
                    RegDeleteKeyValueW(HKEY_CURRENT_USER, kPadKey, name);
                else
                    WriteDword(kPadKey, name, *kept);
                changed = true;
            }
            RegDeleteKeyValueW(HKEY_CURRENT_USER, kKeptKey, name);
        }
    }
    if (!changed)
        return;
    Log(L"touchpad: Windows' own three- and four-finger swipes %s", take ? L"off (WuYou's now)" : L"back as they were");
    // Told as Settings tells it; should Windows read them only as one signs in, its own swipes act too until then.
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"PrecisionTouchPad"), SMTO_ABORTIFHUNG, 200, nullptr);
}

} // namespace atrium
