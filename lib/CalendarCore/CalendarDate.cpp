#include "CalendarDate.h"

#include <cstring>

namespace calendar {

namespace {

bool isLeapYear(const int year) { return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0; }

// Reads exactly `digits` decimal digits; returns false on any other character.
bool readNumber(const char* text, const int digits, int& value) {
  value = 0;
  for (int i = 0; i < digits; ++i) {
    if (text[i] < '0' || text[i] > '9') return false;
    value = value * 10 + (text[i] - '0');
  }
  return true;
}

}  // namespace

// Howard Hinnant's days_from_civil: exact for the proleptic Gregorian calendar.
int32_t daysFromCivil(int year, const int month, const int day) {
  year -= month <= 2;
  const int era = (year >= 0 ? year : year - 399) / 400;
  const int yearOfEra = year - era * 400;
  const int dayOfYear = (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 + day - 1;
  const int dayOfEra = yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
  return era * 146097 + dayOfEra - 719468;
}

Date civilFromDays(int32_t days) {
  days += 719468;
  const int era = (days >= 0 ? days : days - 146096) / 146097;
  const int dayOfEra = days - era * 146097;
  const int yearOfEra = (dayOfEra - dayOfEra / 1460 + dayOfEra / 36524 - dayOfEra / 146096) / 365;
  const int dayOfYear = dayOfEra - (365 * yearOfEra + yearOfEra / 4 - yearOfEra / 100);
  const int monthIndex = (5 * dayOfYear + 2) / 153;
  const int day = dayOfYear - (153 * monthIndex + 2) / 5 + 1;
  const int month = monthIndex < 10 ? monthIndex + 3 : monthIndex - 9;
  return Date{yearOfEra + era * 400 + (month <= 2), month, day};
}

int daysInMonth(const int year, const int month) {
  static const int8_t LENGTHS[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (month < 1 || month > 12) return 0;
  return month == 2 && isLeapYear(year) ? 29 : LENGTHS[month - 1];
}

int weekdayFromMonday(const int32_t days) {
  // Day 0 (1970-01-01) was a Thursday, index 3.
  const int32_t shifted = (days + 3) % 7;
  return shifted < 0 ? shifted + 7 : shifted;
}

int32_t weekStartDay(const int32_t day, const int weekStart) {
  return day - (weekdayFromMonday(day) - weekStart + 7) % 7;
}

void addMonths(int& year, int& month, const int delta) {
  int index = year * 12 + (month - 1) + delta;
  year = index >= 0 ? index / 12 : (index - 11) / 12;
  month = index - year * 12 + 1;
}

bool parseLocalDateTime(const char* text, int32_t& day, int16_t& minute) {
  if (!text) return false;
  const size_t length = strlen(text);
  if (length < 10) return false;

  int year = 0;
  int month = 0;
  int dayOfMonth = 0;
  if (!readNumber(text, 4, year) || text[4] != '-' || !readNumber(text + 5, 2, month) || text[7] != '-' ||
      !readNumber(text + 8, 2, dayOfMonth)) {
    return false;
  }
  if (month < 1 || month > 12 || dayOfMonth < 1 || dayOfMonth > daysInMonth(year, month)) return false;

  int hour = 0;
  int minuteOfHour = 0;
  if (length > 10) {
    if (length < 16 || text[10] != 'T' || !readNumber(text + 11, 2, hour) || text[13] != ':' ||
        !readNumber(text + 14, 2, minuteOfHour)) {
      return false;
    }
    if (hour > 23 || minuteOfHour > 59) return false;
  }

  day = daysFromCivil(year, month, dayOfMonth);
  minute = static_cast<int16_t>(hour * 60 + minuteOfHour);
  return true;
}

MonthGrid monthGrid(const int year, const int month, const int weekStart) {
  MonthGrid grid{};
  grid.firstOfMonth = daysFromCivil(year, month, 1);
  grid.dayCount = daysInMonth(year, month);
  grid.firstCellDay = weekStartDay(grid.firstOfMonth, weekStart);
  const int leading = grid.firstOfMonth - grid.firstCellDay;
  grid.weeks = (leading + grid.dayCount + 6) / 7;
  return grid;
}

}  // namespace calendar
