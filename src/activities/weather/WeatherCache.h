#pragma once

#include <WeatherData.h>

#include <cstdint>

// Reads the forecast saved by WeatherSyncActivity. Shared by the Weather
// screen and the Home summary.
namespace weathercache {

enum class LoadResult : uint8_t { NO_PLACE, MISSING, UNREADABLE, READY };

// Reads and parses one forecast file.
bool readFile(const char* path, weather::WeatherData& out);

// Loads the config file when present, then the active place's forecast.
// A forecast downloaded for other coordinates counts as MISSING.
LoadResult loadActive(weather::WeatherData& out);

// Epoch seconds from the RTC or the NTP-trusted system clock; 0 when unknown.
int64_t nowEpoch();

}  // namespace weathercache
