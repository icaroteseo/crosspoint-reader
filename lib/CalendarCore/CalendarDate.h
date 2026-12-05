#pragma once

#include <cstdint>

// Calendar arithmetic on local civil dates. A "day" is a count of days since
// 1970-01-01, so day differences and weekday math need no time zone.
namespace calendar {

struct Date {
  int year;
  int month;  // 1-12
  int day;    // 1-31
};

int32_t daysFromCivil(int year, int month, int day);
Date civilFromDays(int32_t days);
int daysInMonth(int year, int month);

// 0 = Monday ... 6 = Sunday.
int weekdayFromMonday(int32_t days);

// First day of the week containing `day`; weekStart uses the weekdayFromMonday scale.
int32_t weekStartDay(int32_t day, int weekStart);

void addMonths(int& year, int& month, int delta);

// Parses "YYYY-MM-DD" or "YYYY-MM-DDTHH:MM" (trailing seconds ignored).
// A date without a time yields minute 0.
bool parseLocalDateTime(const char* text, int32_t& day, int16_t& minute);

struct MonthGrid {
  int32_t firstCellDay;  // top-left cell; may belong to the previous month
  int32_t firstOfMonth;
  int dayCount;
  int weeks;  // rows needed: 4, 5 or 6
};

MonthGrid monthGrid(int year, int month, int weekStart);

}  // namespace calendar
