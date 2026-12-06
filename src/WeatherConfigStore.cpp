#include "WeatherConfigStore.h"

#include <Logging.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

void WeatherConfigStore::toJson(JsonDocument& doc) const {
  doc["active"] = active;
  doc["units"] = imperial ? "imperial" : "metric";
  JsonArray list = doc["places"].to<JsonArray>();
  for (const WeatherPlace& place : places) {
    JsonObject item = list.add<JsonObject>();
    item["name"] = place.name;
    item["lat"] = place.latitude;
    item["lon"] = place.longitude;
  }
}

bool WeatherConfigStore::fromJson(JsonVariantConst doc) {
  places.clear();
  const JsonArrayConst list = doc["places"].as<JsonArrayConst>();
  places.reserve(std::min(list.size(), MAX_PLACES));
  for (const JsonObjectConst item : list) {
    if (places.size() >= MAX_PLACES) break;
    // A hand-edited entry without valid coordinates could never sync.
    if (!item["lat"].is<double>() || !item["lon"].is<double>()) continue;
    WeatherPlace place;
    place.latitude = item["lat"] | 0.0;
    place.longitude = item["lon"] | 0.0;
    if (place.latitude < -90 || place.latitude > 90 || place.longitude < -180 || place.longitude > 180) continue;
    place.name = item["name"] | "";
    places.push_back(std::move(place));
  }
  active = doc["active"] | 0U;
  if (active >= places.size()) active = 0;
  imperial = strcmp(doc["units"] | "", "imperial") == 0;
  LOG_DBG("WX", "Loaded %zu weather places", places.size());
  return true;
}

bool WeatherConfigStore::setActive(const size_t index) {
  if (index >= places.size()) return false;
  active = index;
  return saveToFile();
}

std::string WeatherConfigStore::cachePath(const size_t index) {
  char path[48];
  snprintf(path, sizeof(path), "%s/cache_%u.json", DIRECTORY, static_cast<unsigned>(index));
  return path;
}
