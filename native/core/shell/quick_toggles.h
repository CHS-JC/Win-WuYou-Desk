// Quick system switches for the control centre: Energy saver, Dark mode and
// Mobile hotspot (Night light, no longer one of its modules, is kept readable). Every call may block (registry, powrprof,
// SendMessageTimeout, WinRT async): run them on a worker thread (MTA), never on
// the UI thread.
#pragma once

#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace wuyou {

// Pure CloudStore bluelightreductionstate record helpers (exposed for tests).
std::optional<bool> IsNightLightOn(const std::vector<uint8_t>& data);
std::vector<uint8_t> ToggleNightLightData(const std::vector<uint8_t>& data, bool on, uint64_t timestampSec);
std::optional<bool> ParseAirplaneRadioState(HRESULT isSupportedHr, uint32_t supported, HRESULT stateHr, int systemRadiosEnabled);
bool IsQuietProfileActive(const std::wstring& profile);

std::optional<bool> ReadNightLight();
bool SetNightLight(bool on);

std::optional<bool> ReadEnergySaver();
bool SetEnergySaver(bool on);
// The threshold of every power plan WuYou has raised, as it was; one changed since stays. True: there was one.
bool UndoEnergySaver();
struct NotedThreshold {
    GUID scheme{};
    bool ac = false;
};
std::optional<NotedThreshold> ParseThresholdNote(const std::wstring& name); // "{plan}_AC", as SetEnergySaver notes it

std::optional<bool> ReadDarkMode();
bool SetDarkMode(bool on);

std::optional<bool> ReadMobileHotspot();
bool SetMobileHotspot(bool on);

std::optional<bool> ReadAirplaneMode();
bool SetAirplaneMode(bool on);
bool ReadAirplaneModeFast();

// The desktop's icons hidden (Explorer's View > Show desktop icons off), as Explorer's own menu does it.
std::optional<bool> ReadDesktopIconsHidden();
bool SetDesktopIconsHidden(bool hidden);
bool UndoDesktopIconsHidden(); // shown again if they were hidden from here and still are. True: they were

} // namespace wuyou
