#include "CalendarText.h"

#include <CalendarDate.h>
#include <I18n.h>

#include <cstdio>
#include <cstring>

namespace calendartext {

namespace {

// Truncates `text` in place after `count` UTF-8 code points.
void keepCodepoints(char* text, int count) {
  char* cursor = text;
  while (*cursor) {
    if ((static_cast<unsigned char>(*cursor) & 0xC0) != 0x80) {
      if (count == 0) break;
      --count;
    }
    ++cursor;
  }
  *cursor = '\0';
}

void shortMonth(const int month, char* out, const size_t outSize) {
  listItem(tr(STR_CALENDAR_MONTHS), month - 1, out, outSize);
  keepCodepoints(out, 3);
}

}  // namespace

void listItem(const char* list, int index, char* out, const size_t outSize) {
  if (outSize == 0) return;
  out[0] = '\0';
  if (!list || index < 0) return;

  const char* start = list;
  while (index > 0) {
    start = strchr(start, '|');
    if (!start) return;
    ++start;
    --index;
  }
  const char* end = strchr(start, '|');
  const size_t length = end ? static_cast<size_t>(end - start) : strlen(start);
  const size_t copied = length < outSize - 1 ? length : outSize - 1;
  memcpy(out, start, copied);
  out[copied] = '\0';
}

void formatDate(const int32_t day, const char* pattern, char* out, const size_t outSize) {
  if (outSize == 0) return;
  out[0] = '\0';
  if (!pattern) return;

  const calendar::Date date = calendar::civilFromDays(day);
  char weekday[32];
  char month[32];
  listItem(tr(STR_CALENDAR_WEEKDAYS), calendar::weekdayFromMonday(day), weekday, sizeof(weekday));
  listItem(tr(STR_CALENDAR_MONTHS), date.month - 1, month, sizeof(month));

  size_t used = 0;
  for (const char* cursor = pattern; *cursor && used + 1 < outSize; ++cursor) {
    if (*cursor != '%' || cursor[1] == '\0') {
      out[used++] = *cursor;
      out[used] = '\0';
      continue;
    }
    ++cursor;
    int written = 0;
    switch (*cursor) {
      case 'W':
        written = snprintf(out + used, outSize - used, "%s", weekday);
        break;
      case 'M':
        written = snprintf(out + used, outSize - used, "%s", month);
        break;
      case 'D':
        written = snprintf(out + used, outSize - used, "%d", date.day);
        break;
      case 'Y':
        written = snprintf(out + used, outSize - used, "%d", date.year);
        break;
      default:
        break;
    }
    if (written < 0) break;
    used += static_cast<size_t>(written);
    if (used >= outSize) used = outSize - 1;
  }
}

void formatMonthYear(const int year, const int month, char* out, const size_t outSize) {
  char name[32];
  listItem(tr(STR_CALENDAR_MONTHS), month - 1, name, sizeof(name));
  snprintf(out, outSize, "%s %d", name, year);
}

void formatWeekRange(const int32_t firstDay, char* out, const size_t outSize) {
  const calendar::Date first = calendar::civilFromDays(firstDay);
  const calendar::Date last = calendar::civilFromDays(firstDay + 6);
  char firstMonth[16];
  char lastMonth[16];
  shortMonth(first.month, firstMonth, sizeof(firstMonth));
  shortMonth(last.month, lastMonth, sizeof(lastMonth));
  if (first.month == last.month) {
    snprintf(out, outSize, "%d - %d %s %d", first.day, last.day, lastMonth, last.year);
  } else {
    snprintf(out, outSize, "%d %s - %d %s %d", first.day, firstMonth, last.day, lastMonth, last.year);
  }
}

void formatShortDate(const int32_t day, char* out, const size_t outSize) {
  const calendar::Date date = calendar::civilFromDays(day);
  char month[16];
  shortMonth(date.month, month, sizeof(month));
  snprintf(out, outSize, "%d %s", date.day, month);
}

void shortWeekday(const int32_t day, char* out, const size_t outSize) {
  listItem(tr(STR_CALENDAR_WEEKDAYS_SHORT), calendar::weekdayFromMonday(day), out, outSize);
}

void formatTime(const int minuteOfDay, const bool use12Hour, char* out, const size_t outSize) {
  const int hour = (minuteOfDay / 60) % 24;
  const int minute = minuteOfDay % 60;
  if (!use12Hour) {
    snprintf(out, outSize, "%02d:%02d", hour, minute);
    return;
  }
  const int hour12 = hour % 12 == 0 ? 12 : hour % 12;
  snprintf(out, outSize, "%d:%02d%c", hour12, minute, hour < 12 ? 'a' : 'p');
}

}  // namespace calendartext
