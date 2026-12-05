#pragma once

#include <CalendarData.h>

#include <utility>

#include "activities/Activity.h"

// Full text of one calendar event. Owns a copy so the parent may reload its data.
class CalendarEventDetailActivity final : public Activity {
 public:
  explicit CalendarEventDetailActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, calendar::Event event)
      : Activity("CalendarEventDetail", renderer, mappedInput), event(std::move(event)) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  calendar::Event event;

  // Draws `text` wrapped to `width`; returns the y below the last line.
  int drawWrapped(int fontId, int x, int y, int width, const char* text, int maxLines, bool bold) const;
};
