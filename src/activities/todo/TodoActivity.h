#pragma once

#include <TodoData.h>

#include <cstdint>
#include <vector>

#include "activities/Activity.h"
#include "components/themes/BaseTheme.h"
#include "util/ButtonNavigator.h"

// To-do lists mirrored from Google Tasks, one user at a time. Tasks can be
// checked off here; the check-offs are sent at the next sync.
// Lives in this fork only: upstream SCOPE.md excludes interactive apps.
class TodoActivity final : public Activity {
 public:
  explicit TodoActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("Todo", renderer, mappedInput) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  enum class View : uint8_t { TODAY, ALL };
  enum class DataState : uint8_t { MISSING, UNREADABLE, READY };

  todo::TodoData data;
  todo::PendingSet pending;
  DataState dataState = DataState::MISSING;
  View view = View::ALL;

  std::vector<todo::Row> rows;
  int selectedRow = -1;
  int topRow = 0;

  // Days since 1970-01-01 in local time, and "now" in epoch seconds.
  // Both are meaningful only when clockKnown.
  int32_t today = 0;
  int64_t nowEpoch = 0;
  bool clockKnown = false;

  // Options overlay (sync, user switch), opened by holding Confirm.
  bool menuOpen = false;
  int menuIndex = 0;
  // The stale-snapshot check runs once per visit, on the first loop pass.
  bool autoSyncChecked = false;

  bool cleanNextRefresh = true;
  ButtonNavigator buttonNavigator;

  void readToday();
  void loadData();
  void chooseStartView();
  // Rebuilds `rows` for the current view, keeping the cursor on the same task when it is still listed.
  void buildRows();
  void scrollToSelection();
  int rowHeight(const todo::Row& row) const;
  Rect bodyRect() const;
  const todo::Task* selectedTask() const;
  bool isChecked(const todo::Row& row) const;

  void switchView();
  void moveSelection(int direction);
  void toggleSelected();
  void openSelected();

  bool shouldAutoSync() const;
  void startSync();
  void loopMenu();
  void closeMenu();
  int menuItemCount() const;
  void renderMenu(const Rect& body) const;
  void lastSyncLabel(char* out, size_t outSize) const;
  void statusLabel(char* out, size_t outSize) const;

  void renderMessage(const Rect& body, const char* title, const char* hint) const;
  void renderRows(const Rect& body) const;
  void drawHeading(const Rect& body, int y, const todo::Row& row) const;
  void drawTask(const Rect& body, int y, const todo::Row& row, bool selected) const;
  const char* viewName(View which) const;
};
