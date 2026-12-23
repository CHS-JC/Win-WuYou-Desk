// Other programs' open and save dialogs, shown by the file manager (filesDialogs): for this user, WuYouDialogs.dll
// (native/dialogs) stands in for the two classes Windows has for them. 32-bit programs and those run as administrator keep
// Windows' dialog, for they do not look here.
#pragma once

namespace wuyou {

// The keys are volatile ones: Windows forgets them at the next sign-out by itself, even if WuYou never runs again. Where
// another program already stands in, it stays. On only while the file manager is in use (UseFilesProgram).
void SetFileDialogs(bool on);

} // namespace wuyou
