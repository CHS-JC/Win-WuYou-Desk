#include "ui/local_dates.h"
#include "localization.h"

#include <windows.h>

#include <algorithm>
#include <iterator>

namespace wuyou {

bool LanguageHasOwnDates() { return LanguageIsEnglish() && LanguageTag() != L"en"; }

std::wstring MonthDayText(int year, int month, int day, const wchar_t* weekday, bool shortMonth)
{
    const std::wstring tag = LanguageHasOwnDates() ? LanguageTag() : std::wstring(L"en-US");
    wchar_t own[80]{};
    std::wstring order = GetLocaleInfoEx(tag.c_str(), LOCALE_SMONTHDAY, own, int(std::size(own))) > 1 ? own : L"MMMM d";
    if (const size_t at = order.find(L"MMMM"); shortMonth && at != std::wstring::npos)
        order.erase(at, 1);
    SYSTEMTIME date{};
    date.wYear = WORD(year), date.wMonth = WORD(month), date.wDay = WORD(day);
    wchar_t text[120]{};
    GetDateFormatEx(tag.c_str(), 0, &date, (weekday + order).c_str(), text, int(std::size(text)), nullptr);
    return text;
}

std::wstring WeekdayInitial(int weekday)
{
    static constexpr const wchar_t* kEnglish[] = {L"M", L"T", L"W", L"T", L"F", L"S", L"S"};
    const int wd = std::clamp(weekday, 0, 6);
    wchar_t own[16]{};
    if (LanguageHasOwnDates() && GetLocaleInfoEx(LanguageTag().c_str(), LCTYPE(LOCALE_SSHORTESTDAYNAME1 + wd), own, int(std::size(own))) > 1)
        return own;
    return kEnglish[wd];
}

} // namespace wuyou
