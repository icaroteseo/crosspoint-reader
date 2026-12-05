#pragma once

#include <cstdint>

#include "activities/Activity.h"

// Downloads the active account's snapshot over WiFi and replaces its cache file
// only after the reply parses, so a failed sync keeps the previous events.
// Finishes on success; on failure it stays up until Back.
class CalendarSyncActivity final : public Activity {
 public:
  explicit CalendarSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("CalendarSync", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  bool skipLoopDelay() override { return true; }
  bool preventAutoSleep() override { return true; }
  void render(RenderLock&&) override;

 private:
  enum class State : uint8_t { SYNCING, NO_ACCOUNT, NO_WIFI, LOW_MEMORY, DOWNLOAD_FAILED, BAD_REPLY, BAD_KEY };
  State state = State::SYNCING;
  int httpStatus = 0;
  bool startedWifi = false;

  void runSync();
  void fail(State reason);
};
