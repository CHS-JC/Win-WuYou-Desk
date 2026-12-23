// Dates in the interface's language. Chinese and English have layouts of their own where they are painted; every
// other language gets its order of day and month, and its names, from Windows.
#pragma once

#include <string>

namespace wuyou {

// Neither English nor Chinese.
bool LanguageHasOwnDates();
// "December 23", "23. Dezember"; `weekday` is a date picture in front of it (L"ddd, "), or empty.
std::wstring MonthDayText(int year, int month, int day, const wchar_t* weekday = L"", bool shortMonth = false);
// The head of a calendar's column, 0 = Monday: "M", "Mo".
std::wstring WeekdayInitial(int weekday);

} // namespace wuyou
