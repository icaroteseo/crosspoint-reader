#include "WeatherCache.h"

#include <HalClock.h>
#include <HalStorage.h>
#include <Logging.h>
#include <TrustedTime.h>

#include <ctime>
#include <string>

#include "WeatherConfigStore.h"

namespace weathercache {

namespace {

// A forecast reply is about 10 KB; anything much larger is not one.
constexpr size_t MAX_CACHE_BYTES = 64 * 1024;

}  // namespace

bool readFile(const char* path, weather::WeatherData& out) {
  std::string json;
  if (!Storage.readFileToString("WX", path, MAX_CACHE_BYTES, json)) {
    LOG_ERR("WX", "Could not read %s", path);
    return false;
  }
  const weather::ParseResult result = weather::parseWeatherJson(json.c_str(), json.size(), out);
  if (result != weather::ParseResult::OK) {
    LOG_ERR("WX", "Forecast rejected (%d), %u bytes", static_cast<int>(result), static_cast<unsigned>(json.size()));
    return false;
  }
  return true;
}

LoadResult loadActive(weather::WeatherData& out) {
  out.clear();
  // A missing config file is normal before the first setup.
  if (Storage.exists(WeatherConfigStore::getFilePath())) WEATHER_CONFIG.loadFromFile();
  const WeatherPlace* place = WEATHER_CONFIG.getActive();
  if (!place) return LoadResult::NO_PLACE;

  const std::string path = WeatherConfigStore::cachePath(WEATHER_CONFIG.getActiveIndex());
  if (!Storage.exists(path.c_str())) return LoadResult::MISSING;
  if (!readFile(path.c_str(), out)) return LoadResult::UNREADABLE;
  // The file belongs to a list position; an edited list may have moved the places.
  if (!weather::matchesPlace(out, static_cast<float>(place->latitude), static_cast<float>(place->longitude))) {
    out.clear();
    return LoadResult::MISSING;
  }
  return LoadResult::READY;
}

int64_t nowEpoch() {
  struct tm local{};
  if (halClock.localTime(local)) {
    local.tm_isdst = -1;
    return static_cast<int64_t>(mktime(&local));
  }
  // Boards without an RTC keep time in the system clock, trusted only after an NTP sync.
  return trustedtime::trustedNow();
}

}  // namespace weathercache
