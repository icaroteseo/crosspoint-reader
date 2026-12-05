#pragma once

#include <CalendarData.h>

#include <cstdint>
#include <vector>

#include "activities/Activity.h"
#include "components/themes/BaseTheme.h"
#include "util/ButtonNavigator.h"

// Agenda, week and month views over events synced from a Google Calendar
// account. Lives in this fork only: upstream SCOPE.md excludes interactive apps.
class CalendarActivity final : public Activity {
 public:
  explicit CalendarActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("Calendar", renderer, mappedInput) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  enum class View : uint8_t { AGENDA, WEEK, MONTH };
  enum class DataState : uint8_t { MISSING, UNREADABLE, READY };

  // One line of the agenda list: a day heading, an event, or the "no events"
  // placeholder shown under today's heading.
  struct AgendaRow {
    static constexpr int16_t HEADER = -1;
    static constexpr int16_t EMPTY = -2;
    int32_t day;
    int16_t event;  // index into data.events, or HEADER / EMPTY
    bool selectable() const { return event != HEADER; }
  };

  calendar::CalendarData data;
  DataState dataState = DataState::MISSING;
  View view = View::AGENDA;

  // Days since 1970-01-01 in local time. `today` is meaningful only when clockKnown.
  int32_t today = 0;
  bool clockKnown = false;
  // The day the cursor is on; all three views derive their position from it.
  int32_t selectedDay = 0;

  std::vector<AgendaRow> agendaRows;
  int selectedRow = -1;
  int agendaTop = 0;

  // Seconds since the epoch for "now"; meaningful only when clockKnown.
  int64_t nowEpoch = 0;
  // Options overlay (sync, account switch), opened by holding Confirm.
  bool menuOpen = false;
  int menuIndex = 0;
  // The stale-snapshot check runs once per visit, on the first loop pass.
  bool autoSyncChecked = false;

  bool cleanNextRefresh = true;
  ButtonNavigator buttonNavigator;
  // Scratch list reused by render() so drawing does not allocate per day.
  std::vector<uint16_t> dayEvents;

  void readToday();
  void loadData();
  void buildAgendaRows();
  void selectRowAtOrAfter(int32_t day);
  void scrollAgendaToSelection();
  int agendaRowHeight(const AgendaRow& row) const;
  int agendaHeadingHeight() const;
  Rect bodyRect() const;

  void cycleView(int direction);
  void moveSelection(int direction);
  void activateSelection();
  void openSelectedEvent();
  int32_t clampToWindow(int32_t day) const;

  bool shouldAutoSync() const;
  void startSync();
  void loopMenu();
  void closeMenu();
  int menuItemCount() const;
  void renderMenu(const Rect& body) const;
  void lastSyncLabel(char* out, size_t outSize) const;

  void renderMessage(const Rect& body, const char* title, const char* hint) const;
  void renderAgenda(const Rect& body);
  void renderWeek(const Rect& body);
  void renderMonth(const Rect& body);
  void drawAgendaHeading(const Rect& body, int y, int32_t day) const;
  void drawEventLine(int x, int y, int width, const calendar::Event& event, int32_t day, bool inverted,
                     const char* prefix = nullptr) const;
  int timeColumnWidth() const;
  void eventTimeLabel(const calendar::Event& event, int32_t day, char* out, size_t outSize) const;
  const char* viewName(View which) const;
};
