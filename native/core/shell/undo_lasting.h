// What WuYou may have left with Windows beyond its own end (`WuYou.exe --restore`, guard_process.h): all for this user, all
// noted when it was done, and only where Windows still has it as WuYou set it. What the user chose in the control centre
// and could choose in Windows' own Settings (dark mode, night light, the wallpaper) is theirs and stays.
#pragma once

#include <string>
#include <string_view>

namespace wuyou {

// The swipes of the touchpad, the battery saver's threshold and the desktop's icons.
void UndoLastingChanges();
// What Windows keeps for this program file: that it prefers the power-saving graphics card, and that it starts at the
// sign-in. False: the start could not be undone.
bool ForgetProgram(const std::wstring& exe);
// The value WuYou writes for the graphics card, and no other a user may have chosen there.
bool IsOurGpuPreference(std::wstring_view value);
// The keys WuYou made for its notes and for the folders' "open", once nothing is in them any more.
void DropEmptyKeys();

} // namespace wuyou
