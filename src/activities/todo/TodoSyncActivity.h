#pragma once

#include <cstdint>

#include "activities/Activity.h"

// Reports the active user's pending check-offs to their Google script and
// downloads the fresh task snapshot over WiFi. The cache file is replaced only
// after a reply parses, and a check-off is forgotten only after the reply to
// the request that carried it, so a failed sync loses nothing.
// Finishes on success; on failure it stays up until Back.
class TodoSyncActivity final : public Activity {
 public:
  explicit TodoSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("TodoSync", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  bool skipLoopDelay() override { return true; }
  bool preventAutoSleep() override { return true; }
  void render(RenderLock&&) override;

 private:
  enum class State : uint8_t { SYNCING, NO_USER, NO_WIFI, LOW_MEMORY, DOWNLOAD_FAILED, BAD_REPLY, SERVER_ERROR };
  State state = State::SYNCING;
  int httpStatus = 0;
  bool startedWifi = false;

  void runSync();
  void fail(State reason);
};
