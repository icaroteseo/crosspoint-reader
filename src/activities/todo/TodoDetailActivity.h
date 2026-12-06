#pragma once

#include <TodoData.h>

#include <string>
#include <utility>

#include "activities/Activity.h"

// Full text of one task. Owns copies so the parent may reload its data.
class TodoDetailActivity final : public Activity {
 public:
  explicit TodoDetailActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, todo::Task task,
                              std::string listName)
      : Activity("TodoDetail", renderer, mappedInput), task(std::move(task)), listName(std::move(listName)) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  todo::Task task;
  std::string listName;

  // Draws `text` wrapped to `width`; returns the y below the last line.
  int drawWrapped(int fontId, int x, int y, int width, const char* text, int maxLines, bool bold) const;
};
