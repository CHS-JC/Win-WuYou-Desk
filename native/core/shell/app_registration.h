// WuYou's Installed apps registry entry and Start menu shortcut.
#pragma once

#include <string>

namespace wuyou {

inline constexpr wchar_t kAppId[] = L"WuYou.Desktop";

bool IsRegisteredApplication(const std::wstring& directory);
// Development builds never register, including complete development packages.
void RegisterApplication(const std::wstring& directory);

} // namespace wuyou
