#pragma once
#include <ArduinoJson.h>
#include <PersistableStore.h>

#include <string>
#include <vector>

struct WeatherPlace {
  std::string name;
  // Doubles so a hand-typed coordinate is written back unchanged.
  double latitude = 0;
  double longitude = 0;
};

// Places shown by WeatherActivity, one active at a time.
// Stored as plain JSON so the file can be edited on a computer:
//   {"active": 0, "units": "metric", "places": [{"name": "Madrid", "lat": 40.42, "lon": -3.70}]}
// "units" is "metric" (C, km/h, mm) or "imperial" (F, mph, inches).
class WeatherConfigStore : public PersistableStore<WeatherConfigStore> {
  std::vector<WeatherPlace> places;
  size_t active = 0;
  bool imperial = false;

  WeatherConfigStore() = default;
  friend class PersistableStore<WeatherConfigStore>;

 public:
  static constexpr size_t MAX_PLACES = 6;
  static constexpr char DIRECTORY[] = "/.crosspoint/weather";

  static const char* getFilePath() { return "/.crosspoint/weather/config.json"; }
  void toJson(JsonDocument& doc) const;
  bool fromJson(JsonVariantConst doc);

  const std::vector<WeatherPlace>& getPlaces() const { return places; }
  size_t getActiveIndex() const { return active; }
  // nullptr when no place is configured.
  const WeatherPlace* getActive() const { return active < places.size() ? &places[active] : nullptr; }
  bool setActive(size_t index);
  bool useImperial() const { return imperial; }

  // Each place keeps its own forecast so switching back needs no sync.
  static std::string cachePath(size_t index);
};

#define WEATHER_CONFIG WeatherConfigStore::getInstance()
