#pragma once

#include <WeatherData.h>

#include <cstddef>
#include <cstdint>

#include "activities/Activity.h"
#include "components/themes/BaseTheme.h"

// Current conditions, the next 12 hours and the week ahead for one place,
// from an Open-Meteo forecast cached on the SD card.
// Lives in this fork only: upstream SCOPE.md excludes interactive apps.
class WeatherActivity final : public Activity {
 public:
  explicit WeatherActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("Weather", renderer, mappedInput) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  enum class View : uint8_t { HOURLY, DAILY };
  // OUTDATED: a forecast is stored but it no longer covers the present hour.
  enum class DataState : uint8_t { NO_PLACE, MISSING, UNREADABLE, OUTDATED, READY };

  weather::WeatherData data;
  DataState dataState = DataState::MISSING;
  View view = View::HOURLY;

  // "Now" for picking forecast rows: the clock, or the sync time when the clock is unknown.
  int64_t nowEpoch = 0;
  bool clockKnown = false;
  // Valid only when READY.
  const weather::Sample* nowSample = nullptr;
  int firstHour = 0;
  int today = -1;

  // The stale-forecast check runs once per visit, on the first loop pass.
  bool autoSyncChecked = false;
  bool cleanNextRefresh = true;

  void loadData();
  bool shouldAutoSync() const;
  void startSync();
  void switchView();
  void nextPlace();
  Rect bodyRect() const;
  const char* viewName(View which) const;
  const char* nextPlaceName() const;

  void updatedLabel(char* out, size_t outSize) const;
  void formatClock(int64_t epoch, char* out, size_t outSize) const;
  void formatPrecip(float amount, char* out, size_t outSize) const;
  bool hasPrecip(float amount) const;

  void renderMessage(const Rect& body, const char* title, const char* hint) const;
  int drawBigTemperature(int x, int top, int value) const;
  // Each section returns the y below it.
  int drawNow(const Rect& body) const;
  int drawStats(const Rect& body, int y) const;
  void drawHourly(const Rect& body, int y) const;
  void drawDaily(const Rect& body, int y) const;
};
