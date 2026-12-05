#include <gtest/gtest.h>

#include <cstring>
#include <string>
#include <vector>

#include "CalendarData.h"
#include "CalendarDate.h"

namespace {

using calendar::CalendarData;
using calendar::civilFromDays;
using calendar::daysFromCivil;
using calendar::ParseResult;

ParseResult parse(const std::string& json, CalendarData& out) {
  return calendar::parseCalendarJson(json.c_str(), json.size(), out);
}

std::vector<std::string> titlesOn(const CalendarData& data, int y, int m, int d) {
  std::vector<uint16_t> indices;
  data.eventsOnDay(daysFromCivil(y, m, d), indices);
  std::vector<std::string> titles;
  for (const uint16_t i : indices) titles.push_back(data.events[i].title);
  return titles;
}

TEST(CalendarDate, EpochIsDayZero) {
  EXPECT_EQ(daysFromCivil(1970, 1, 1), 0);
  EXPECT_EQ(daysFromCivil(1970, 1, 2), 1);
  EXPECT_EQ(daysFromCivil(1969, 12, 31), -1);
}

TEST(CalendarDate, RoundTripsAcrossYearAndLeapBoundaries) {
  const int32_t start = daysFromCivil(2023, 12, 25);
  const int32_t end = daysFromCivil(2029, 1, 10);
  for (int32_t day = start; day <= end; ++day) {
    const calendar::Date date = civilFromDays(day);
    EXPECT_EQ(daysFromCivil(date.year, date.month, date.day), day);
  }
  EXPECT_EQ(daysFromCivil(2028, 3, 1) - daysFromCivil(2028, 2, 28), 2);
  EXPECT_EQ(daysFromCivil(2027, 3, 1) - daysFromCivil(2027, 2, 28), 1);
  EXPECT_EQ(daysFromCivil(2027, 1, 1) - daysFromCivil(2026, 12, 31), 1);
}

TEST(CalendarDate, WeekdayCountsFromMonday) {
  // 1970-01-01 was a Thursday; 2026-12-05 is a Saturday.
  EXPECT_EQ(calendar::weekdayFromMonday(daysFromCivil(1970, 1, 1)), 3);
  EXPECT_EQ(calendar::weekdayFromMonday(daysFromCivil(2026, 12, 5)), 5);
  EXPECT_EQ(calendar::weekdayFromMonday(daysFromCivil(2026, 12, 7)), 0);
  EXPECT_EQ(calendar::weekdayFromMonday(daysFromCivil(1969, 12, 28)), 6);
}

TEST(CalendarDate, DaysInMonthHandlesLeapYears) {
  EXPECT_EQ(calendar::daysInMonth(2026, 2), 28);
  EXPECT_EQ(calendar::daysInMonth(2028, 2), 29);
  EXPECT_EQ(calendar::daysInMonth(2100, 2), 28);
  EXPECT_EQ(calendar::daysInMonth(2000, 2), 29);
  EXPECT_EQ(calendar::daysInMonth(2026, 12), 31);
  EXPECT_EQ(calendar::daysInMonth(2026, 11), 30);
}

TEST(CalendarDate, ParsesDateAndDateTime) {
  int32_t day = 0;
  int16_t minute = -1;
  ASSERT_TRUE(calendar::parseLocalDateTime("2026-12-05T09:30", day, minute));
  EXPECT_EQ(day, daysFromCivil(2026, 12, 5));
  EXPECT_EQ(minute, 9 * 60 + 30);

  ASSERT_TRUE(calendar::parseLocalDateTime("2026-12-05", day, minute));
  EXPECT_EQ(minute, 0);

  ASSERT_TRUE(calendar::parseLocalDateTime("2026-12-05T23:59:58", day, minute));
  EXPECT_EQ(minute, 23 * 60 + 59);
}

TEST(CalendarDate, RejectsMalformedDateTime) {
  int32_t day = 0;
  int16_t minute = 0;
  EXPECT_FALSE(calendar::parseLocalDateTime(nullptr, day, minute));
  EXPECT_FALSE(calendar::parseLocalDateTime("", day, minute));
  EXPECT_FALSE(calendar::parseLocalDateTime("2026-13-01", day, minute));
  EXPECT_FALSE(calendar::parseLocalDateTime("2026-02-30", day, minute));
  EXPECT_FALSE(calendar::parseLocalDateTime("2026-12-05T24:00", day, minute));
  EXPECT_FALSE(calendar::parseLocalDateTime("2026-12-05T09:60", day, minute));
  EXPECT_FALSE(calendar::parseLocalDateTime("2026/12/05", day, minute));
  EXPECT_FALSE(calendar::parseLocalDateTime("2026-12-5", day, minute));
}

TEST(CalendarDate, WeekStartFollowsTheChosenFirstWeekday) {
  const int32_t saturday = daysFromCivil(2026, 12, 5);
  EXPECT_EQ(calendar::weekStartDay(saturday, 0), daysFromCivil(2026, 11, 30));
  EXPECT_EQ(calendar::weekStartDay(saturday, 6), daysFromCivil(2026, 11, 29));
  const int32_t monday = daysFromCivil(2026, 12, 7);
  EXPECT_EQ(calendar::weekStartDay(monday, 0), monday);
  EXPECT_EQ(calendar::weekStartDay(monday, 6), daysFromCivil(2026, 12, 6));
}

TEST(CalendarDate, MonthGridCoversWholeWeeks) {
  // December 2026 starts on a Tuesday and has 31 days.
  const calendar::MonthGrid monday = calendar::monthGrid(2026, 12, 0);
  EXPECT_EQ(monday.firstCellDay, daysFromCivil(2026, 11, 30));
  EXPECT_EQ(monday.firstOfMonth, daysFromCivil(2026, 12, 1));
  EXPECT_EQ(monday.dayCount, 31);
  EXPECT_EQ(monday.weeks, 5);

  const calendar::MonthGrid sunday = calendar::monthGrid(2026, 12, 6);
  EXPECT_EQ(sunday.firstCellDay, daysFromCivil(2026, 11, 29));
  EXPECT_EQ(sunday.weeks, 5);

  // February 2027 starts on a Monday: exactly four weeks.
  EXPECT_EQ(calendar::monthGrid(2027, 2, 0).weeks, 4);
  // August 2026 starts on a Saturday: six weeks from Monday.
  EXPECT_EQ(calendar::monthGrid(2026, 8, 0).weeks, 6);
}

TEST(CalendarDate, AddMonthsWrapsYears) {
  int year = 2026;
  int month = 12;
  calendar::addMonths(year, month, 1);
  EXPECT_EQ(year, 2027);
  EXPECT_EQ(month, 1);
  calendar::addMonths(year, month, -2);
  EXPECT_EQ(year, 2026);
  EXPECT_EQ(month, 11);
  calendar::addMonths(year, month, -11);
  EXPECT_EQ(year, 2025);
  EXPECT_EQ(month, 12);
}

const char* const SAMPLE = R"({
  "v": 1, "gen": 1796467200, "tz": "America/Tijuana",
  "from": "2026-12-01", "to": "2027-01-31",
  "ev": [
    {"s": "2026-12-05T16:00", "e": "2026-12-05T17:30", "a": 0, "t": "Seminario", "l": "Aula 3", "d": "Traer laptop", "c": "Trabajo"},
    {"s": "2026-12-05T09:00", "e": "2026-12-05T10:00", "a": 0, "t": "Junta"},
    {"s": "2026-12-05", "e": "2026-12-06", "a": 1, "t": "Cumple"},
    {"s": "2026-12-04", "e": "2026-12-07", "a": 1, "t": "Congreso"},
    {"s": "2026-12-06T22:00", "e": "2026-12-07T00:00", "a": 0, "t": "Cena"},
    {"s": "2026-12-31T23:00", "e": "2027-01-01T01:00", "a": 0, "t": "Fiesta"}
  ]
})";

TEST(CalendarData, ParsesHeaderAndEvents) {
  CalendarData data;
  ASSERT_EQ(parse(SAMPLE, data), ParseResult::OK);
  EXPECT_EQ(data.generated, 1796467200);
  EXPECT_EQ(data.tz, "America/Tijuana");
  EXPECT_EQ(data.fromDay, daysFromCivil(2026, 12, 1));
  EXPECT_EQ(data.toDay, daysFromCivil(2027, 1, 31));
  ASSERT_EQ(data.events.size(), 6u);

  std::vector<uint16_t> indices;
  data.eventsOnDay(daysFromCivil(2026, 12, 5), indices);
  const calendar::Event& seminar = data.events[indices.back()];
  EXPECT_EQ(seminar.title, "Seminario");
  EXPECT_EQ(seminar.location, "Aula 3");
  EXPECT_EQ(seminar.description, "Traer laptop");
  EXPECT_EQ(seminar.calendar, "Trabajo");
  EXPECT_EQ(seminar.startMin, 16 * 60);
  EXPECT_EQ(seminar.endMin, 17 * 60 + 30);
  EXPECT_FALSE(seminar.allDay);
}

TEST(CalendarData, ListsADayWithAllDayEventsFirstThenByTime) {
  CalendarData data;
  ASSERT_EQ(parse(SAMPLE, data), ParseResult::OK);
  EXPECT_EQ(titlesOn(data, 2026, 12, 5), (std::vector<std::string>{"Congreso", "Cumple", "Junta", "Seminario"}));
}

TEST(CalendarData, AllDayEndIsExclusive) {
  CalendarData data;
  ASSERT_EQ(parse(SAMPLE, data), ParseResult::OK);
  EXPECT_EQ(titlesOn(data, 2026, 12, 4), (std::vector<std::string>{"Congreso"}));
  EXPECT_EQ(titlesOn(data, 2026, 12, 6), (std::vector<std::string>{"Congreso", "Cena"}));
  EXPECT_TRUE(titlesOn(data, 2026, 12, 3).empty());
}

TEST(CalendarData, TimedEventEndingAtMidnightStaysOnItsDay) {
  CalendarData data;
  ASSERT_EQ(parse(SAMPLE, data), ParseResult::OK);
  EXPECT_TRUE(titlesOn(data, 2026, 12, 7).empty());
}

TEST(CalendarData, TimedEventCrossingMidnightShowsOnBothDays) {
  CalendarData data;
  ASSERT_EQ(parse(SAMPLE, data), ParseResult::OK);
  EXPECT_EQ(titlesOn(data, 2026, 12, 31), (std::vector<std::string>{"Fiesta"}));
  EXPECT_EQ(titlesOn(data, 2027, 1, 1), (std::vector<std::string>{"Fiesta"}));
  EXPECT_TRUE(data.hasEventsOnDay(daysFromCivil(2027, 1, 1)));
  EXPECT_FALSE(data.hasEventsOnDay(daysFromCivil(2027, 1, 2)));
}

TEST(CalendarData, SkipsEventsWithoutUsableTimes) {
  CalendarData data;
  const std::string json = R"({"v":1,"gen":1,"from":"2026-12-01","to":"2026-12-31","ev":[
    {"t":"Sin fecha"},
    {"s":"nope","e":"2026-12-05T10:00","t":"Mala"},
    {"s":"2026-12-05T11:00","e":"2026-12-05T10:00","t":"Invertida"},
    {"s":"2026-12-05T09:00","t":"Sin fin"},
    {"s":"2026-12-05T09:00","e":"2026-12-05T10:00"}
  ]})";
  ASSERT_EQ(parse(json, data), ParseResult::OK);
  ASSERT_EQ(data.events.size(), 3u);
  // A missing end or an end before the start collapses to the start time.
  EXPECT_EQ(titlesOn(data, 2026, 12, 5), (std::vector<std::string>{"Sin fin", "", "Invertida"}));
  EXPECT_EQ(data.events[0].endMin, data.events[0].startMin);
}

TEST(CalendarData, RejectsBrokenOrForeignDocuments) {
  CalendarData data;
  EXPECT_EQ(parse("<html>Sign in</html>", data), ParseResult::INVALID_JSON);
  EXPECT_EQ(parse("", data), ParseResult::INVALID_JSON);
  EXPECT_EQ(parse(R"({"v":2,"ev":[]})", data), ParseResult::WRONG_VERSION);
  EXPECT_EQ(parse(R"({"ev":[]})", data), ParseResult::WRONG_VERSION);
  EXPECT_EQ(parse(R"({"v":1,"error":"bad key"})", data), ParseResult::SERVER_ERROR);
  EXPECT_TRUE(data.events.empty());
}

TEST(CalendarData, AFailedParseLeavesNoStaleEvents) {
  CalendarData data;
  ASSERT_EQ(parse(SAMPLE, data), ParseResult::OK);
  EXPECT_EQ(parse("{", data), ParseResult::INVALID_JSON);
  EXPECT_TRUE(data.events.empty());
  EXPECT_EQ(data.generated, 0);
}

TEST(CalendarData, AcceptsAnEmptyCalendar) {
  CalendarData data;
  ASSERT_EQ(parse(R"({"v":1,"gen":5,"from":"2026-12-01","to":"2026-12-31","ev":[]})", data), ParseResult::OK);
  EXPECT_TRUE(data.events.empty());
  EXPECT_EQ(data.generated, 5);
}

}  // namespace
