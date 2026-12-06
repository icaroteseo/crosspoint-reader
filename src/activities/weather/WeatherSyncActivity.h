#pragma once

#include <cstdint>

#include "activities/Activity.h"

// Downloads the active place's forecast over WiFi and replaces its cache file
// only after the reply parses, so a failed sync keeps the previous forecast.
// Finishes on success; on failure it stays up until Back.
class WeatherSyncActivity final : public Activity {
 public:
  explicit WeatherSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("WeatherSync", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  bool skipLoopDelay() override { return true; }
  bool preventAutoSleep() override { return true; }
  void render(RenderLock&&) override;

 private:
  enum class State : uint8_t { SYNCING, NO_PLACE, NO_WIFI, LOW_MEMORY, DOWNLOAD_FAILED, BAD_REPLY };
  State state = State::SYNCING;
  int httpStatus = 0;
  bool startedWifi = false;

  void runSync();
  void fail(State reason);
};
