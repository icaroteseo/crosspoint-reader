#include "CalendarData.h"

#include <ArduinoJson.h>

#include <algorithm>

#include "CalendarDate.h"

namespace calendar {

namespace {

constexpr int FORMAT_VERSION = 1;
// Event indices are uint16_t; a two-month window stays far below this.
constexpr size_t MAX_EVENTS = 2000;

// Minute at which the event begins on `day`, for ordering within that day.
int startMinuteOn(const Event& event, const int32_t day) { return event.startDay < day ? 0 : event.startMin; }

bool readEvent(JsonObjectConst source, Event& event) {
  if (!parseLocalDateTime(source["s"] | static_cast<const char*>(nullptr), event.startDay, event.startMin)) {
    return false;
  }
  event.allDay = (source["a"] | 0) != 0;

  if (!parseLocalDateTime(source["e"] | static_cast<const char*>(nullptr), event.endDay, event.endMin) ||
      event.endDay < event.startDay || (event.endDay == event.startDay && event.endMin < event.startMin)) {
    event.endDay = event.startDay;
    event.endMin = event.startMin;
  }

  if (event.allDay) {
    // Google reports an exclusive end date for all-day events.
    event.startMin = 0;
    if (event.endDay > event.startDay) --event.endDay;
    event.endMin = MINUTES_PER_DAY;
  } else if (event.endMin == 0 && event.endDay > event.startDay) {
    // Ending exactly at midnight belongs to the previous day.
    --event.endDay;
    event.endMin = MINUTES_PER_DAY;
  }

  event.title = source["t"] | "";
  event.location = source["l"] | "";
  event.description = source["d"] | "";
  event.calendar = source["c"] | "";
  return true;
}

}  // namespace

bool Event::coversWholeDay(const int32_t day) const {
  if (!touchesDay(day)) return false;
  if (allDay) return true;
  const bool startsBefore = startDay < day || startMin == 0;
  const bool endsAfter = endDay > day || endMin == MINUTES_PER_DAY;
  return startsBefore && endsAfter;
}

void CalendarData::clear() {
  generated = 0;
  fromDay = 0;
  toDay = 0;
  tz.clear();
  events.clear();
}

bool CalendarData::hasEventsOnDay(const int32_t day) const {
  for (const Event& event : events) {
    if (event.startDay > day) break;
    if (event.touchesDay(day)) return true;
  }
  return false;
}

void CalendarData::eventsOnDay(const int32_t day, std::vector<uint16_t>& out) const {
  out.clear();
  for (size_t i = 0; i < events.size(); ++i) {
    if (events[i].startDay > day) break;
    if (events[i].touchesDay(day)) out.push_back(static_cast<uint16_t>(i));
  }
  std::stable_sort(out.begin(), out.end(), [this, day](const uint16_t a, const uint16_t b) {
    const Event& left = events[a];
    const Event& right = events[b];
    const bool leftWhole = left.coversWholeDay(day);
    const bool rightWhole = right.coversWholeDay(day);
    if (leftWhole != rightWhole) return leftWhole;
    return startMinuteOn(left, day) < startMinuteOn(right, day);
  });
}

ParseResult parseCalendarJson(const char* json, const size_t length, CalendarData& out) {
  out.clear();
  if (!json || length == 0) return ParseResult::INVALID_JSON;

  JsonDocument doc;
  const DeserializationError error = deserializeJson(doc, json, length);
  if (error == DeserializationError::NoMemory) return ParseResult::OUT_OF_MEMORY;
  if (error || !doc.is<JsonObjectConst>()) return ParseResult::INVALID_JSON;

  if ((doc["v"] | 0) != FORMAT_VERSION) return ParseResult::WRONG_VERSION;
  if (!doc["error"].isNull()) return ParseResult::SERVER_ERROR;

  out.generated = doc["gen"] | static_cast<int64_t>(0);
  out.tz = doc["tz"] | "";
  int16_t unusedMinute = 0;
  parseLocalDateTime(doc["from"] | static_cast<const char*>(nullptr), out.fromDay, unusedMinute);
  parseLocalDateTime(doc["to"] | static_cast<const char*>(nullptr), out.toDay, unusedMinute);

  const JsonArrayConst source = doc["ev"];
  out.events.reserve(std::min(source.size(), MAX_EVENTS));
  for (const JsonObjectConst item : source) {
    if (out.events.size() >= MAX_EVENTS) break;
    Event event;
    if (readEvent(item, event)) out.events.push_back(std::move(event));
  }

  std::stable_sort(out.events.begin(), out.events.end(), [](const Event& left, const Event& right) {
    if (left.startDay != right.startDay) return left.startDay < right.startDay;
    return left.startMin < right.startMin;
  });
  return ParseResult::OK;
}

}  // namespace calendar
