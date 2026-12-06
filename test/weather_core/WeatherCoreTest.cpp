#include <gtest/gtest.h>

#include <string>

#include "WeatherData.h"

namespace {

using weather::Condition;
using weather::IconKind;
using weather::ParseResult;
using weather::WeatherData;

// 2026-12-06 14:00 in Madrid (UTC+1); the day starts at 2026-12-05 23:00 UTC.
constexpr int64_t FIRST_HOUR = 1796562000;
constexpr int64_t FIRST_DAY = 1796511600;
constexpr int32_t UTC_OFFSET = 3600;

std::string numbers(const int count, const double first, const double step) {
  std::string out = "[";
  for (int i = 0; i < count; ++i) {
    if (i) out += ",";
    char value[32];
    snprintf(value, sizeof(value), "%.1f", first + step * i);
    out += value;
  }
  return out + "]";
}

std::string times(const int count, const int64_t first, const int64_t step) {
  std::string out = "[";
  for (int i = 0; i < count; ++i) {
    if (i) out += ",";
    out += std::to_string(first + step * i);
  }
  return out + "]";
}

// A reply shaped like Open-Meteo's: synced at 14:20 with `hours` hourly slots from 14:00.
std::string reply(const int hours, const char* temperatureUnit = "°C") {
  std::string json = R"({"latitude":40.396,"longitude":-3.679,"utc_offset_seconds":3600,)";
  json += R"("current_units":{"temperature_2m":")";
  json += temperatureUnit;
  json += R"("},"current":{"time":)" + std::to_string(FIRST_HOUR + 1200);
  json += R"(,"temperature_2m":8.6,"relative_humidity_2m":72,"apparent_temperature":5.4,"is_day":1,)";
  json += R"("precipitation":0.3,"weather_code":61,"wind_speed_10m":11.7,"wind_direction_10m":225,"uv_index":2.4},)";
  json += R"("hourly":{"time":)" + times(hours, FIRST_HOUR, 3600);
  json += R"(,"temperature_2m":)" + numbers(hours, 8.0, 0.5);
  json += R"(,"relative_humidity_2m":)" + numbers(hours, 70, 0);
  json += R"(,"apparent_temperature":)" + numbers(hours, 6.0, 0.5);
  json += R"(,"precipitation_probability":)" + numbers(hours, 10, 5);
  json += R"(,"precipitation":)" + numbers(hours, 0.0, 0.1);
  json += R"(,"weather_code":)" + numbers(hours, 3, 0);
  json += R"(,"wind_speed_10m":)" + numbers(hours, 10, 1);
  json += R"(,"wind_direction_10m":)" + numbers(hours, 90, 0);
  json += R"(,"uv_index":)" + numbers(hours, 1.0, 0);
  json += R"(,"is_day":)" + numbers(hours, 1, 0);
  json += R"(},"daily":{"time":)" + times(3, FIRST_DAY, 86400);
  json += R"(,"weather_code":[61,3,0],"temperature_2m_max":[10.7,12.7,11.1],"temperature_2m_min":[3.5,-0.4,0.4],)";
  json += R"("sunrise":[1796541793,1796628245,1796714696],"sunset":[1796575687,1796662083,1796748482],)";
  json += R"("uv_index_max":[2.65,2.7,2.7],"precipitation_probability_max":[80,20,0],)";
  json += R"("precipitation_sum":[4.2,0.0,0.0]}})";
  return json;
}

ParseResult parse(const std::string& json, WeatherData& out) {
  return weather::parseWeatherJson(json.c_str(), json.size(), out);
}

TEST(WeatherParse, ReadsCurrentHourlyAndDaily) {
  WeatherData data;
  ASSERT_EQ(parse(reply(14), data), ParseResult::OK);

  EXPECT_EQ(data.utcOffset, UTC_OFFSET);
  EXPECT_FALSE(data.imperial);
  EXPECT_EQ(data.current.time, FIRST_HOUR + 1200);
  EXPECT_EQ(data.current.temp, 9);
  EXPECT_EQ(data.current.feelsLike, 5);
  EXPECT_EQ(data.current.humidity, 72);
  EXPECT_EQ(data.current.code, 61);
  EXPECT_EQ(data.current.wind, 12);
  EXPECT_EQ(data.current.windDir, 225);
  EXPECT_TRUE(data.current.isDay);

  ASSERT_EQ(data.hourCount, 14);
  EXPECT_EQ(data.hours[0].time, FIRST_HOUR);
  EXPECT_EQ(data.hours[2].temp, 9);
  EXPECT_EQ(data.hours[2].rainChance, 20);
  EXPECT_NEAR(data.hours[2].precip, 0.2f, 0.001f);
  EXPECT_EQ(data.hours[13].wind, 23);

  ASSERT_EQ(data.dayCount, 3);
  EXPECT_EQ(data.days[0].tempMax, 11);
  EXPECT_EQ(data.days[0].tempMin, 4);
  EXPECT_EQ(data.days[1].tempMin, 0);
  EXPECT_EQ(data.days[0].rainChance, 80);
  EXPECT_NEAR(data.days[0].precipSum, 4.2f, 0.001f);
  EXPECT_EQ(data.days[0].sunrise, 1796541793);
}

TEST(WeatherParse, DetectsImperialUnits) {
  WeatherData data;
  ASSERT_EQ(parse(reply(2, "°F"), data), ParseResult::OK);
  EXPECT_TRUE(data.imperial);
}

TEST(WeatherParse, KeepsAtMostTheSupportedHours) {
  WeatherData data;
  ASSERT_EQ(parse(reply(60), data), ParseResult::OK);
  EXPECT_EQ(data.hourCount, weather::MAX_HOURS);
}

TEST(WeatherParse, TreatsMissingRainChanceAsZero) {
  WeatherData data;
  const std::string json = R"({"current":{"time":1796563200,"temperature_2m":8.2},"hourly":{"time":[1796562000],)"
                           R"("temperature_2m":[8.2],"precipitation_probability":[null]}})";
  ASSERT_EQ(parse(json, data), ParseResult::OK);
  EXPECT_EQ(data.hours[0].rainChance, 0);
  EXPECT_EQ(data.dayCount, 0);
}

TEST(WeatherParse, RejectsBadReplies) {
  WeatherData data;
  EXPECT_EQ(parse("", data), ParseResult::INVALID_JSON);
  EXPECT_EQ(parse("<html>Sign in</html>", data), ParseResult::INVALID_JSON);
  EXPECT_EQ(parse("[1,2]", data), ParseResult::INVALID_JSON);
  EXPECT_EQ(parse(R"({"error":true,"reason":"Latitude must be in range of -90 to 90"})", data),
            ParseResult::SERVER_ERROR);
  EXPECT_EQ(parse(R"({"latitude":40.4})", data), ParseResult::NO_DATA);
  EXPECT_EQ(data.hourCount, 0);
}

TEST(WeatherTime, FindsTheHourThatContainsNow) {
  WeatherData data;
  ASSERT_EQ(parse(reply(14), data), ParseResult::OK);
  EXPECT_EQ(weather::hourIndexAt(data, FIRST_HOUR), 0);
  EXPECT_EQ(weather::hourIndexAt(data, FIRST_HOUR + 3599), 0);
  EXPECT_EQ(weather::hourIndexAt(data, FIRST_HOUR + 3600), 1);
  EXPECT_EQ(weather::hourIndexAt(data, FIRST_HOUR + 13 * 3600 + 5), 13);
  // Outside the downloaded range.
  EXPECT_EQ(weather::hourIndexAt(data, FIRST_HOUR - 1), -1);
  EXPECT_EQ(weather::hourIndexAt(data, FIRST_HOUR + 14 * 3600), -1);
}

TEST(WeatherTime, FindsTheDayThatContainsNow) {
  WeatherData data;
  ASSERT_EQ(parse(reply(14), data), ParseResult::OK);
  EXPECT_EQ(weather::dayIndexAt(data, FIRST_HOUR), 0);
  // 23:30 local is still the first day; 00:30 local is the second.
  EXPECT_EQ(weather::dayIndexAt(data, FIRST_DAY + 86400 - 1800), 0);
  EXPECT_EQ(weather::dayIndexAt(data, FIRST_DAY + 86400 + 1800), 1);
  EXPECT_EQ(weather::dayIndexAt(data, FIRST_DAY + 3 * 86400), -1);
}

TEST(WeatherTime, UsesTheSyncReadingOnlyWhileFresh) {
  WeatherData data;
  ASSERT_EQ(parse(reply(14), data), ParseResult::OK);
  EXPECT_EQ(weather::sampleAt(data, FIRST_HOUR + 1500), &data.current);
  // An hour after the sync the forecast hour takes over.
  EXPECT_EQ(weather::sampleAt(data, FIRST_HOUR + 3 * 3600 + 60), &data.hours[3]);
  // Before the sync but inside the first hour: the forecast for that hour.
  EXPECT_EQ(weather::sampleAt(data, FIRST_HOUR + 60), &data.hours[0]);
  EXPECT_EQ(weather::sampleAt(data, FIRST_HOUR + 20 * 3600), nullptr);
}

TEST(WeatherTime, ConvertsToTheClockAtThePlace) {
  EXPECT_EQ(weather::localMinuteOfDay(FIRST_HOUR, UTC_OFFSET), 14 * 60);
  EXPECT_EQ(weather::localMinuteOfDay(FIRST_DAY, UTC_OFFSET), 0);
  // Mexico City (UTC-6): the same instant is 07:00.
  EXPECT_EQ(weather::localMinuteOfDay(FIRST_HOUR, -6 * 3600), 7 * 60);
  // 2026-12-06 is 20793 days after 1970-01-01.
  EXPECT_EQ(weather::localDay(FIRST_HOUR, UTC_OFFSET), 20793);
  EXPECT_EQ(weather::localDay(FIRST_DAY - 1, UTC_OFFSET), 20792);
  // Before 1970 the day still rounds down.
  EXPECT_EQ(weather::localDay(-1, 0), -1);
  EXPECT_EQ(weather::localMinuteOfDay(-60, 0), 23 * 60 + 59);
}

TEST(WeatherPlace, MatchesTheGridSnappedCoordinates) {
  WeatherData data;
  ASSERT_EQ(parse(reply(2), data), ParseResult::OK);
  EXPECT_TRUE(weather::matchesPlace(data, 40.42f, -3.70f));
  // Mexico City must not show Madrid's cache.
  EXPECT_FALSE(weather::matchesPlace(data, 19.43f, -99.13f));
}

TEST(WeatherCodes, MapsWmoCodesToConditions) {
  EXPECT_EQ(weather::conditionFromCode(0), Condition::CLEAR);
  EXPECT_EQ(weather::conditionFromCode(2), Condition::PARTLY_CLOUDY);
  EXPECT_EQ(weather::conditionFromCode(3), Condition::OVERCAST);
  EXPECT_EQ(weather::conditionFromCode(48), Condition::FOG);
  EXPECT_EQ(weather::conditionFromCode(53), Condition::DRIZZLE);
  EXPECT_EQ(weather::conditionFromCode(67), Condition::FREEZING_RAIN);
  EXPECT_EQ(weather::conditionFromCode(63), Condition::RAIN);
  EXPECT_EQ(weather::conditionFromCode(65), Condition::HEAVY_RAIN);
  EXPECT_EQ(weather::conditionFromCode(75), Condition::SNOW);
  EXPECT_EQ(weather::conditionFromCode(81), Condition::SHOWERS);
  EXPECT_EQ(weather::conditionFromCode(86), Condition::SNOW_SHOWERS);
  EXPECT_EQ(weather::conditionFromCode(95), Condition::THUNDERSTORM);
  EXPECT_EQ(weather::conditionFromCode(99), Condition::HAIL_STORM);
  EXPECT_EQ(weather::conditionFromCode(42), Condition::UNKNOWN);
}

TEST(WeatherCodes, PicksDayAndNightIcons) {
  EXPECT_EQ(weather::iconFor(Condition::CLEAR, true), IconKind::SUN);
  EXPECT_EQ(weather::iconFor(Condition::CLEAR, false), IconKind::MOON);
  EXPECT_EQ(weather::iconFor(Condition::PARTLY_CLOUDY, true), IconKind::PARTLY_DAY);
  EXPECT_EQ(weather::iconFor(Condition::MOSTLY_CLEAR, false), IconKind::PARTLY_NIGHT);
  EXPECT_EQ(weather::iconFor(Condition::OVERCAST, false), IconKind::CLOUD);
  EXPECT_EQ(weather::iconFor(Condition::HEAVY_RAIN, true), IconKind::RAIN);
  EXPECT_EQ(weather::iconFor(Condition::SNOW_SHOWERS, true), IconKind::SNOW);
  EXPECT_EQ(weather::iconFor(Condition::HAIL_STORM, true), IconKind::STORM);
}

TEST(WeatherWind, NamesTheCompassPoint) {
  EXPECT_EQ(weather::compassPoint(0), 0);
  EXPECT_EQ(weather::compassPoint(22), 0);
  EXPECT_EQ(weather::compassPoint(23), 1);
  EXPECT_EQ(weather::compassPoint(90), 2);
  EXPECT_EQ(weather::compassPoint(225), 5);
  EXPECT_EQ(weather::compassPoint(338), 0);
  EXPECT_EQ(weather::compassPoint(360), 0);
  EXPECT_EQ(weather::compassPoint(-45), 7);
}

TEST(WeatherUv, UsesTheWhoBands) {
  EXPECT_EQ(weather::uvBand(0.0f), 0);
  EXPECT_EQ(weather::uvBand(2.4f), 0);
  EXPECT_EQ(weather::uvBand(2.6f), 1);
  EXPECT_EQ(weather::uvBand(6.0f), 2);
  EXPECT_EQ(weather::uvBand(8.2f), 3);
  EXPECT_EQ(weather::uvBand(11.0f), 4);
}

TEST(WeatherUrl, BuildsMetricAndImperialRequests) {
  char url[weather::FORECAST_URL_SIZE];
  ASSERT_TRUE(weather::buildForecastUrl(40.42f, -3.7f, false, url, sizeof(url)));
  const std::string metric = url;
  EXPECT_NE(metric.find("latitude=40.4200&longitude=-3.7000"), std::string::npos);
  EXPECT_NE(metric.find("timeformat=unixtime"), std::string::npos);
  EXPECT_NE(metric.find("forecast_hours=48"), std::string::npos);
  EXPECT_EQ(metric.find("fahrenheit"), std::string::npos);

  ASSERT_TRUE(weather::buildForecastUrl(40.42f, -3.7f, true, url, sizeof(url)));
  EXPECT_NE(std::string(url).find("temperature_unit=fahrenheit"), std::string::npos);

  char tiny[32];
  EXPECT_FALSE(weather::buildForecastUrl(40.42f, -3.7f, false, tiny, sizeof(tiny)));
}

}  // namespace
