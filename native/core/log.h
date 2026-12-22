// Append-only log at %LOCALAPPDATA%\WuYou\logs\core.log, written by a thread of its own.
#pragma once

namespace wuyou {

void Log(const wchar_t* format, ...);
bool FlushLog(unsigned long timeoutMs);
void ShutdownLog();

} // namespace wuyou
