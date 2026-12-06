#pragma once

#include <cstddef>
#include <cstdint>

// Localized date wording for the calendar screens. Month and weekday names come
// from '|'-separated translation strings so each language needs one key per list.
namespace calendartext {

// Copies item `index` of a '|'-separated list into `out`; empty when out of range.
void listItem(const char* list, int index, char* out, size_t outSize);

// Expands %W (weekday), %D (day of month), %M (month name) and %Y (year) in
// `pattern`, e.g. "%W, %M %D, %Y".
void formatDate(int32_t day, const char* pattern, char* out, size_t outSize);

// "December 2026" in the active language.
void formatMonthYear(int year, int month, char* out, size_t outSize);

// "30 Nov - 6 Dec 2026": month names cut to three letters.
void formatWeekRange(int32_t firstDay, char* out, size_t outSize);

// "5 Dec": day of month and the month name cut to three letters.
void formatShortDate(int32_t day, char* out, size_t outSize);

// Short weekday name for `day` ("Mon").
void shortWeekday(int32_t day, char* out, size_t outSize);

// "09:30" or, in 12-hour mode, "9:30a". Needs at least 8 bytes.
void formatTime(int minuteOfDay, bool use12Hour, char* out, size_t outSize);

}  // namespace calendartext
