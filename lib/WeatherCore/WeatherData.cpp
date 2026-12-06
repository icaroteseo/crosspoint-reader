#include "WeatherData.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace weather {

namespace {

// Open-Meteo grids are at most about 0.25 degrees wide.
constexpr float PLACE_TOLERANCE_DEGREES = 0.5f;

int16_t rounded(const JsonVariantConst value) { return static_cast<int16_t>(lroundf(value | 0.0f)); }

uint8_t percent(const JsonVariantConst value) {
  return static_cast<uint8_t>(std::clamp(static_cast<int>(lroundf(value | 0.0f)), 0, 100));
}

uint8_t weatherCode(const JsonVariantConst value) { return static_cast<uint8_t>(std::clamp(value | 0, 0, 255)); }

int64_t floorDiv(const int64_t value, const int64_t divisor) {
  int64_t quotient = value / divisor;
  if (value % divisor < 0) --quotient;
  return quotient;
}

}  // namespace

void WeatherData::clear() { *this = WeatherData{}; }

ParseResult parseWeatherJson(const char* json, const size_t length, WeatherData& out) {
  out.clear();
  if (!json || length == 0) return ParseResult::INVALID_JSON;

  JsonDocument doc;
  const DeserializationError error = deserializeJson(doc, json, length);
  if (error == DeserializationError::NoMemory) return ParseResult::OUT_OF_MEMORY;
  if (error || !doc.is<JsonObjectConst>()) return ParseResult::INVALID_JSON;
  // Open-Meteo reports problems as {"error": true, "reason": "..."}.
  if (doc["error"] | false) return ParseResult::SERVER_ERROR;

  out.latitude = doc["latitude"] | 0.0f;
  out.longitude = doc["longitude"] | 0.0f;
  out.utcOffset = doc["utc_offset_seconds"] | 0;
  const char* temperatureUnit = doc["current_units"]["temperature_2m"] | "";
  out.imperial = strchr(temperatureUnit, 'F') != nullptr;

  const JsonObjectConst current = doc["current"];
  out.current.time = current["time"] | static_cast<int64_t>(0);
  out.current.temp = rounded(current["temperature_2m"]);
  out.current.feelsLike = rounded(current["apparent_temperature"]);
  out.current.humidity = percent(current["relative_humidity_2m"]);
  out.current.precip = current["precipitation"] | 0.0f;
  out.current.code = weatherCode(current["weather_code"]);
  out.current.wind = rounded(current["wind_speed_10m"]);
  out.current.windDir = rounded(current["wind_direction_10m"]);
  out.current.uv = current["uv_index"] | 0.0f;
  out.current.isDay = (current["is_day"] | 1) != 0;

  const JsonObjectConst hourly = doc["hourly"];
  const JsonArrayConst hourTimes = hourly["time"];
  const size_t hourCount = std::min(hourTimes.size(), static_cast<size_t>(MAX_HOURS));
  for (size_t i = 0; i < hourCount; ++i) {
    Sample& hour = out.hours[i];
    hour.time = hourTimes[i] | static_cast<int64_t>(0);
    hour.temp = rounded(hourly["temperature_2m"][i]);
    hour.feelsLike = rounded(hourly["apparent_temperature"][i]);
    hour.humidity = percent(hourly["relative_humidity_2m"][i]);
    hour.rainChance = percent(hourly["precipitation_probability"][i]);
    hour.precip = hourly["precipitation"][i] | 0.0f;
    hour.code = weatherCode(hourly["weather_code"][i]);
    hour.wind = rounded(hourly["wind_speed_10m"][i]);
    hour.windDir = rounded(hourly["wind_direction_10m"][i]);
    hour.uv = hourly["uv_index"][i] | 0.0f;
    hour.isDay = (hourly["is_day"][i] | 1) != 0;
  }
  out.hourCount = static_cast<uint8_t>(hourCount);

  const JsonObjectConst daily = doc["daily"];
  const JsonArrayConst dayTimes = daily["time"];
  const size_t dayCount = std::min(dayTimes.size(), static_cast<size_t>(MAX_DAYS));
  for (size_t i = 0; i < dayCount; ++i) {
    Day& day = out.days[i];
    day.time = dayTimes[i] | static_cast<int64_t>(0);
    day.code = weatherCode(daily["weather_code"][i]);
    day.tempMax = rounded(daily["temperature_2m_max"][i]);
    day.tempMin = rounded(daily["temperature_2m_min"][i]);
    day.sunrise = daily["sunrise"][i] | static_cast<int64_t>(0);
    day.sunset = daily["sunset"][i] | static_cast<int64_t>(0);
    day.uvMax = daily["uv_index_max"][i] | 0.0f;
    day.rainChance = percent(daily["precipitation_probability_max"][i]);
    day.precipSum = daily["precipitation_sum"][i] | 0.0f;
  }
  out.dayCount = static_cast<uint8_t>(dayCount);

  // A reply without a time base cannot be placed on the clock.
  if (out.current.time <= 0 || out.hourCount == 0) {
    out.clear();
    return ParseResult::NO_DATA;
  }
  return ParseResult::OK;
}

bool buildForecastUrl(const float latitude, const float longitude, const bool imperial, char* out,
                      const size_t outSize) {
  const int written = snprintf(
      out, outSize,
      "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
      "&current=temperature_2m,relative_humidity_2m,apparent_temperature,is_day,precipitation,weather_code,"
      "wind_speed_10m,wind_direction_10m,uv_index"
      "&hourly=temperature_2m,relative_humidity_2m,apparent_temperature,precipitation_probability,precipitation,"
      "weather_code,wind_speed_10m,wind_direction_10m,uv_index,is_day"
      "&daily=weather_code,temperature_2m_max,temperature_2m_min,sunrise,sunset,uv_index_max,"
      "precipitation_probability_max,precipitation_sum"
      "&timeformat=unixtime&timezone=auto&forecast_days=7&forecast_hours=48%s",
      static_cast<double>(latitude), static_cast<double>(longitude),
      imperial ? "&temperature_unit=fahrenheit&wind_speed_unit=mph&precipitation_unit=inch" : "");
  return written > 0 && static_cast<size_t>(written) < outSize;
}

int hourIndexAt(const WeatherData& data, const int64_t nowEpoch) {
  for (int i = 0; i < data.hourCount; ++i) {
    const int64_t start = data.hours[i].time;
    if (nowEpoch >= start && nowEpoch < start + SECONDS_PER_HOUR) return i;
  }
  return -1;
}

int dayIndexAt(const WeatherData& data, const int64_t nowEpoch) {
  for (int i = 0; i < data.dayCount; ++i) {
    const int64_t start = data.days[i].time;
    if (nowEpoch >= start && nowEpoch < start + SECONDS_PER_DAY) return i;
  }
  return -1;
}

const Sample* sampleAt(const WeatherData& data, const int64_t nowEpoch) {
  if (nowEpoch >= data.current.time && nowEpoch < data.current.time + SECONDS_PER_HOUR) return &data.current;
  const int index = hourIndexAt(data, nowEpoch);
  return index < 0 ? nullptr : &data.hours[index];
}

bool matchesPlace(const WeatherData& data, const float latitude, const float longitude) {
  return std::fabs(data.latitude - latitude) <= PLACE_TOLERANCE_DEGREES &&
         std::fabs(data.longitude - longitude) <= PLACE_TOLERANCE_DEGREES;
}

Condition conditionFromCode(const int wmoCode) {
  switch (wmoCode) {
    case 0:
      return Condition::CLEAR;
    case 1:
      return Condition::MOSTLY_CLEAR;
    case 2:
      return Condition::PARTLY_CLOUDY;
    case 3:
      return Condition::OVERCAST;
    case 45:
    case 48:
      return Condition::FOG;
    case 51:
    case 53:
    case 55:
      return Condition::DRIZZLE;
    case 56:
    case 57:
    case 66:
    case 67:
      return Condition::FREEZING_RAIN;
    case 61:
    case 63:
      return Condition::RAIN;
    case 65:
    case 82:
      return Condition::HEAVY_RAIN;
    case 71:
    case 73:
    case 75:
    case 77:
      return Condition::SNOW;
    case 80:
    case 81:
      return Condition::SHOWERS;
    case 85:
    case 86:
      return Condition::SNOW_SHOWERS;
    case 95:
      return Condition::THUNDERSTORM;
    case 96:
    case 99:
      return Condition::HAIL_STORM;
    default:
      return Condition::UNKNOWN;
  }
}

IconKind iconFor(const Condition condition, const bool isDay) {
  switch (condition) {
    case Condition::CLEAR:
      return isDay ? IconKind::SUN : IconKind::MOON;
    case Condition::MOSTLY_CLEAR:
    case Condition::PARTLY_CLOUDY:
      return isDay ? IconKind::PARTLY_DAY : IconKind::PARTLY_NIGHT;
    case Condition::FOG:
      return IconKind::FOG;
    case Condition::DRIZZLE:
      return IconKind::DRIZZLE;
    case Condition::FREEZING_RAIN:
    case Condition::RAIN:
    case Condition::HEAVY_RAIN:
    case Condition::SHOWERS:
      return IconKind::RAIN;
    case Condition::SNOW:
    case Condition::SNOW_SHOWERS:
      return IconKind::SNOW;
    case Condition::THUNDERSTORM:
    case Condition::HAIL_STORM:
      return IconKind::STORM;
    case Condition::OVERCAST:
    case Condition::UNKNOWN:
      return IconKind::CLOUD;
  }
  return IconKind::CLOUD;
}

int compassPoint(const int degrees) {
  const int normalized = ((degrees % 360) + 360) % 360;
  return ((normalized * 2 + 45) / 90) % 8;
}

int uvBand(const float uvIndex) {
  const int value = static_cast<int>(lroundf(uvIndex));
  if (value < 3) return 0;
  if (value < 6) return 1;
  if (value < 8) return 2;
  if (value < 11) return 3;
  return 4;
}

int localMinuteOfDay(const int64_t epoch, const int32_t utcOffset) {
  const int64_t local = epoch + utcOffset;
  return static_cast<int>((local - floorDiv(local, SECONDS_PER_DAY) * SECONDS_PER_DAY) / 60);
}

int32_t localDay(const int64_t epoch, const int32_t utcOffset) {
  return static_cast<int32_t>(floorDiv(epoch + utcOffset, SECONDS_PER_DAY));
}

}  // namespace weather
