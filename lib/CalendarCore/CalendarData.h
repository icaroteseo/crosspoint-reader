#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace calendar {

constexpr int16_t MINUTES_PER_DAY = 24 * 60;

struct Event {
  int32_t startDay = 0;
  int32_t endDay = 0;  // last day the event touches, inclusive
  int16_t startMin = 0;
  int16_t endMin = 0;  // minute on endDay; MINUTES_PER_DAY means "until midnight"
  bool allDay = false;
  std::string title;
  std::string location;
  std::string description;
  std::string calendar;

  bool touchesDay(int32_t day) const { return day >= startDay && day <= endDay; }
  // True when the event fills `day` from midnight to midnight.
  bool coversWholeDay(int32_t day) const;
};

// One synced snapshot of an account: the server's fetch window and its events,
// kept sorted by start.
struct CalendarData {
  int64_t generated = 0;  // epoch seconds when the server built the snapshot
  int32_t fromDay = 0;
  int32_t toDay = 0;
  std::string tz;
  std::vector<Event> events;

  void clear();
  bool hasEventsOnDay(int32_t day) const;
  // Fills `out` with indices into `events`: whole-day events first, then by start time.
  void eventsOnDay(int32_t day, std::vector<uint16_t>& out) const;
};

enum class ParseResult { OK, INVALID_JSON, WRONG_VERSION, SERVER_ERROR, OUT_OF_MEMORY };

// Parses the v1 snapshot format produced by tools/apps-script/Code.gs.
// `out` is cleared first and stays empty unless the result is OK.
ParseResult parseCalendarJson(const char* json, size_t length, CalendarData& out);

}  // namespace calendar
