#pragma once

#include <cstddef>
#include <cstdint>

// Forecast model and parser for the Weather screen. No device headers, so the
// same code builds in the host tests.
namespace weather {

constexpr int MAX_HOURS = 48;
constexpr int MAX_DAYS = 7;
constexpr int SECONDS_PER_HOUR = 3600;
constexpr int SECONDS_PER_DAY = 86400;
// Room for buildForecastUrl's longest request (imperial units).
constexpr size_t FORECAST_URL_SIZE = 768;

// Order matches the '|'-separated STR_WEATHER_CONDITIONS translation.
enum class Condition : uint8_t {
  CLEAR,
  MOSTLY_CLEAR,
  PARTLY_CLOUDY,
  OVERCAST,
  FOG,
  DRIZZLE,
  FREEZING_RAIN,
  RAIN,
  HEAVY_RAIN,
  SNOW,
  SHOWERS,
  SNOW_SHOWERS,
  THUNDERSTORM,
  HAIL_STORM,
  UNKNOWN
};

enum class IconKind : uint8_t { SUN, MOON, PARTLY_DAY, PARTLY_NIGHT, CLOUD, FOG, DRIZZLE, RAIN, SNOW, STORM };

// Conditions at one time: the moment of the sync, or one forecast hour.
// Temperatures and wind are rounded to whole units of the reply's unit system.
struct Sample {
  int64_t time = 0;  // epoch seconds (UTC)
  float precip = 0;  // mm or inches in that hour
  float uv = 0;
  int16_t temp = 0;
  int16_t feelsLike = 0;
  int16_t wind = 0;
  int16_t windDir = 0;     // degrees the wind comes from
  uint8_t humidity = 0;    // percent
  uint8_t rainChance = 0;  // percent; 0 when the reply has none
  uint8_t code = 0;        // WMO weather code
  bool isDay = true;
};

struct Day {
  int64_t time = 0;  // local midnight, epoch seconds (UTC)
  int64_t sunrise = 0;
  int64_t sunset = 0;
  float precipSum = 0;
  float uvMax = 0;
  int16_t tempMax = 0;
  int16_t tempMin = 0;
  uint8_t rainChance = 0;
  uint8_t code = 0;
};

struct WeatherData {
  Sample current;
  Sample hours[MAX_HOURS];
  Day days[MAX_DAYS];
  float latitude = 0;
  float longitude = 0;
  int32_t utcOffset = 0;  // seconds east of UTC at the place
  uint8_t hourCount = 0;
  uint8_t dayCount = 0;
  bool imperial = false;  // degrees F, mph and inches instead of C, km/h and mm

  void clear();
};

enum class ParseResult : uint8_t { OK, INVALID_JSON, SERVER_ERROR, NO_DATA, OUT_OF_MEMORY };

// Parses an Open-Meteo forecast reply (see buildForecastUrl). `out` is cleared first.
ParseResult parseWeatherJson(const char* json, size_t length, WeatherData& out);

// Request for current conditions, 48 hourly slots and 7 days at the given
// coordinates. False when `out` is too small.
bool buildForecastUrl(float latitude, float longitude, bool imperial, char* out, size_t outSize);

// Index of the hourly slot that contains `nowEpoch`, or -1 when the data does not cover it.
int hourIndexAt(const WeatherData& data, int64_t nowEpoch);
// Index of the day that contains `nowEpoch`, or -1.
int dayIndexAt(const WeatherData& data, int64_t nowEpoch);

// The sync-time reading while it is under an hour old, else the forecast hour
// for `nowEpoch`. nullptr when the data does not cover `nowEpoch`.
const Sample* sampleAt(const WeatherData& data, int64_t nowEpoch);

// The reply is snapped to the forecast grid, so the match is loose.
bool matchesPlace(const WeatherData& data, float latitude, float longitude);

Condition conditionFromCode(int wmoCode);
IconKind iconFor(Condition condition, bool isDay);

// 0 = N, 1 = NE ... 7 = NW, the order of STR_WEATHER_COMPASS.
int compassPoint(int degrees);
// 0 = low, 1 = moderate, 2 = high, 3 = very high, 4 = extreme (WHO bands).
int uvBand(float uvIndex);

// Wall-clock values at the place for an epoch time.
int localMinuteOfDay(int64_t epoch, int32_t utcOffset);
// Days since 1970-01-01, the scale CalendarDate uses.
int32_t localDay(int64_t epoch, int32_t utcOffset);

}  // namespace weather
