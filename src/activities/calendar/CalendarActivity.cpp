#include "CalendarActivity.h"

#include <CalendarDate.h>
#include <GfxRenderer.h>
#include <HalClock.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <TrustedTime.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <string>

#include "CalendarAccountStore.h"
#include "CalendarEventDetailActivity.h"
#include "CalendarSyncActivity.h"
#include "CalendarText.h"
#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {

// Two months of events are tens of KB; anything larger is not a snapshot.
constexpr size_t MAX_CACHE_BYTES = 512 * 1024;
// 0 = weeks start on Monday (calendar::weekdayFromMonday scale).
constexpr int WEEK_START = 0;

constexpr int HEADING_PADDING = 14;
constexpr int EVENT_PADDING = 12;
constexpr int TIME_GAP = 12;
constexpr int SELECTION_BORDER = 3;

constexpr int WEEK_LABEL_WIDTH = 64;
constexpr int MONTH_MAX_CELL_HEIGHT = 84;
constexpr int MONTH_MARKER_SIZE = 7;
constexpr int MONTH_MARKER_GAP = 3;
constexpr int MONTH_MAX_MARKERS = 4;

constexpr unsigned long MENU_HOLD_MS = 700;
constexpr int MENU_ROW_PADDING = 22;
constexpr int MENU_MARKER_SIZE = 10;
// A snapshot older than this is refreshed when the screen opens.
constexpr int64_t STALE_AFTER_SECONDS = 6 * 60 * 60;

bool use12HourClock() { return SETTINGS.clockFormat == 1; }

}  // namespace

void CalendarActivity::onEnter() {
  Activity::onEnter();
  readToday();
  // A missing accounts file is normal before the first setup; account 0 is then assumed.
  if (Storage.exists(CalendarAccountStore::getFilePath())) CALENDAR_ACCOUNTS.loadFromFile();
  loadData();
  menuOpen = false;
  autoSyncChecked = false;
  cleanNextRefresh = true;
  requestUpdate();
}

void CalendarActivity::readToday() {
  struct tm local{};
  clockKnown = halClock.localTime(local);
  if (!clockKnown) {
    // Boards without an RTC keep time in the system clock, trusted only after an NTP sync.
    const int64_t now = trustedtime::trustedNow();
    if (now > 0) {
      const time_t seconds = static_cast<time_t>(now);
      clockKnown = localtime_r(&seconds, &local) != nullptr;
    }
  }
  if (!clockKnown) {
    LOG_INF("CAL", "No trusted clock; today's date is unknown");
    return;
  }
  today = calendar::daysFromCivil(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday);
  local.tm_isdst = -1;
  nowEpoch = static_cast<int64_t>(mktime(&local));
}

void CalendarActivity::loadData() {
  data.clear();
  agendaRows.clear();
  selectedRow = -1;
  agendaTop = 0;

  const std::string path = CalendarAccountStore::cachePath(CALENDAR_ACCOUNTS.getActiveIndex());
  if (!Storage.exists(path.c_str())) {
    dataState = DataState::MISSING;
    return;
  }
  std::string json;
  if (!Storage.readFileToString("CAL", path, MAX_CACHE_BYTES, json)) {
    LOG_ERR("CAL", "Could not read %s", path.c_str());
    dataState = DataState::UNREADABLE;
    return;
  }
  const calendar::ParseResult result = calendar::parseCalendarJson(json.c_str(), json.size(), data);
  if (result != calendar::ParseResult::OK) {
    LOG_ERR("CAL", "Snapshot rejected (%d), %u bytes", static_cast<int>(result), static_cast<unsigned>(json.size()));
    dataState = DataState::UNREADABLE;
    return;
  }
  LOG_INF("CAL", "Loaded %u events", static_cast<unsigned>(data.events.size()));
  dataState = DataState::READY;

  selectedDay = clampToWindow(clockKnown ? today : data.fromDay);
  buildAgendaRows();
  selectRowAtOrAfter(selectedDay);
}

int32_t CalendarActivity::clampToWindow(const int32_t day) const {
  if (data.toDay < data.fromDay) return day;
  return std::clamp(day, data.fromDay, data.toDay);
}

void CalendarActivity::buildAgendaRows() {
  agendaRows.clear();
  if (data.toDay < data.fromDay) return;
  // Each event adds one row per day it touches, plus one heading per busy day.
  agendaRows.reserve(data.events.size() * 2 + 4);

  std::vector<uint16_t> indices;
  for (int32_t day = data.fromDay; day <= data.toDay; ++day) {
    data.eventsOnDay(day, indices);
    const bool isToday = clockKnown && day == today;
    if (indices.empty() && !isToday) continue;
    agendaRows.push_back(AgendaRow{day, AgendaRow::HEADER});
    if (indices.empty()) {
      agendaRows.push_back(AgendaRow{day, AgendaRow::EMPTY});
      continue;
    }
    for (const uint16_t index : indices) agendaRows.push_back(AgendaRow{day, static_cast<int16_t>(index)});
  }
}

void CalendarActivity::selectRowAtOrAfter(const int32_t day) {
  selectedRow = -1;
  for (size_t i = 0; i < agendaRows.size(); ++i) {
    if (!agendaRows[i].selectable()) continue;
    selectedRow = static_cast<int>(i);
    if (agendaRows[i].day >= day) break;
  }
  // Start a fresh page at the selected day's heading.
  agendaTop = 0;
  if (selectedRow > 0) {
    agendaTop = selectedRow;
    while (agendaTop > 0 && agendaRows[agendaTop].selectable()) --agendaTop;
  }
  scrollAgendaToSelection();
}

int CalendarActivity::agendaHeadingHeight() const { return renderer.getLineHeight(UI_10_FONT_ID) + HEADING_PADDING; }

int CalendarActivity::agendaRowHeight(const AgendaRow& row) const {
  return row.selectable() ? renderer.getLineHeight(UI_10_FONT_ID) + EVENT_PADDING : agendaHeadingHeight();
}

void CalendarActivity::scrollAgendaToSelection() {
  if (selectedRow < 0) {
    agendaTop = 0;
    return;
  }
  if (selectedRow <= agendaTop) {
    agendaTop = selectedRow;
    while (agendaTop > 0 && agendaRows[agendaTop].selectable()) --agendaTop;
    return;
  }
  const int available = bodyRect().height;
  while (agendaTop < selectedRow) {
    // A page that starts mid-day repeats that day's heading above the first row.
    int used = agendaRows[agendaTop].selectable() ? agendaHeadingHeight() : 0;
    for (int i = agendaTop; i <= selectedRow; ++i) used += agendaRowHeight(agendaRows[i]);
    if (used <= available) break;
    ++agendaTop;
  }
}

Rect CalendarActivity::bodyRect() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect content = UITheme::getContentArea(renderer);
  const int top =
      content.y + metrics.topPadding + metrics.headerHeight + metrics.tabBarHeight + metrics.verticalSpacing;
  const int bottom = content.y + content.height - metrics.buttonHintsHeight - metrics.verticalSpacing;
  return Rect{content.x + metrics.contentSidePadding, top, content.width - 2 * metrics.contentSidePadding,
              std::max(0, bottom - top)};
}

const char* CalendarActivity::viewName(const View which) const {
  switch (which) {
    case View::WEEK:
      return tr(STR_CALENDAR_VIEW_WEEK);
    case View::MONTH:
      return tr(STR_CALENDAR_VIEW_MONTH);
    case View::AGENDA:
    default:
      return tr(STR_CALENDAR_VIEW_AGENDA);
  }
}

void CalendarActivity::cycleView(const int direction) {
  const int next = (static_cast<int>(view) + direction + 3) % 3;
  view = static_cast<View>(next);
  if (view == View::AGENDA) selectRowAtOrAfter(selectedDay);
  cleanNextRefresh = true;
}

void CalendarActivity::moveSelection(const int direction) {
  switch (view) {
    case View::AGENDA: {
      int candidate = selectedRow + direction;
      while (candidate >= 0 && candidate < static_cast<int>(agendaRows.size()) && !agendaRows[candidate].selectable()) {
        candidate += direction;
      }
      if (candidate < 0 || candidate >= static_cast<int>(agendaRows.size())) return;
      selectedRow = candidate;
      selectedDay = agendaRows[candidate].day;
      scrollAgendaToSelection();
      break;
    }
    case View::WEEK:
      selectedDay = clampToWindow(selectedDay + direction);
      break;
    case View::MONTH:
      selectedDay = clampToWindow(selectedDay + 7 * direction);
      break;
  }
}

void CalendarActivity::openSelectedEvent() {
  if (selectedRow < 0 || agendaRows[selectedRow].event < 0) return;
  auto detail =
      makeUniqueNoThrow<CalendarEventDetailActivity>(renderer, mappedInput, data.events[agendaRows[selectedRow].event]);
  if (!detail) {
    LOG_ERR("CAL", "OOM: event detail activity");
    return;
  }
  {
    RenderLock lock(*this);
    cleanNextRefresh = true;
  }
  startActivityForResult(std::move(detail), [](const ActivityResult&) {});
}

// Week and month drill down one level; the agenda opens events through openSelectedEvent().
void CalendarActivity::activateSelection() {
  switch (view) {
    case View::AGENDA:
      return;
    case View::WEEK:
      view = View::AGENDA;
      selectRowAtOrAfter(selectedDay);
      break;
    case View::MONTH: {
      // Drill into the highlighted week, landing on today when it is in that week.
      const int32_t weekStart = calendar::weekStartDay(selectedDay, WEEK_START);
      if (clockKnown && today >= weekStart && today < weekStart + 7) selectedDay = clampToWindow(today);
      view = View::WEEK;
      break;
    }
  }
  cleanNextRefresh = true;
}

bool CalendarActivity::shouldAutoSync() const {
  if (!CALENDAR_ACCOUNTS.getActive()) return false;
  if (dataState != DataState::READY) return true;
  return clockKnown && data.generated > 0 && nowEpoch - data.generated > STALE_AFTER_SECONDS;
}

void CalendarActivity::startSync() {
  auto sync = makeUniqueNoThrow<CalendarSyncActivity>(renderer, mappedInput);
  if (!sync) {
    LOG_ERR("CAL", "OOM: calendar sync activity");
    return;
  }
  startActivityForResult(std::move(sync), [this](const ActivityResult&) {
    RenderLock lock(*this);
    readToday();
    loadData();
    cleanNextRefresh = true;
  });
}

int CalendarActivity::menuItemCount() const { return 1 + static_cast<int>(CALENDAR_ACCOUNTS.getAccounts().size()); }

void CalendarActivity::closeMenu() {
  RenderLock lock(*this);
  menuOpen = false;
  cleanNextRefresh = true;
}

void CalendarActivity::loopMenu() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    closeMenu();
    requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    const int chosen = menuIndex;
    closeMenu();
    if (chosen == 0) {
      startSync();
      return;
    }
    {
      RenderLock lock(*this);
      // Switching shows that account's last snapshot; it syncs on demand or when stale.
      if (CALENDAR_ACCOUNTS.setActive(static_cast<size_t>(chosen - 1))) loadData();
    }
    if (shouldAutoSync()) {
      startSync();
      return;
    }
    requestUpdate();
    return;
  }
  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Up}, [this] {
    {
      RenderLock lock(*this);
      menuIndex = ButtonNavigator::previousIndex(menuIndex, menuItemCount());
    }
    requestUpdate();
  });
  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Down}, [this] {
    {
      RenderLock lock(*this);
      menuIndex = ButtonNavigator::nextIndex(menuIndex, menuItemCount());
    }
    requestUpdate();
  });
}

void CalendarActivity::loop() {
  if (menuOpen) {
    loopMenu();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    onGoHome();
    return;
  }
  if (!autoSyncChecked) {
    autoSyncChecked = true;
    if (shouldAutoSync()) {
      startSync();
      return;
    }
  }
  if (mappedInput.wasLongPressed(MappedInputManager::Button::Confirm, MENU_HOLD_MS)) {
    {
      RenderLock lock(*this);
      menuOpen = true;
      menuIndex = 0;
      cleanNextRefresh = true;
    }
    requestUpdate();
    return;
  }
  if (dataState != DataState::READY) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) startSync();
    return;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Left)) {
    {
      RenderLock lock(*this);
      cycleView(-1);
    }
    requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Right)) {
    {
      RenderLock lock(*this);
      cycleView(+1);
    }
    requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (view == View::AGENDA) {
      openSelectedEvent();
      return;
    }
    {
      RenderLock lock(*this);
      activateSelection();
    }
    requestUpdate();
    return;
  }

  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Up}, [this] {
    {
      RenderLock lock(*this);
      moveSelection(-1);
    }
    requestUpdate();
  });
  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Down}, [this] {
    {
      RenderLock lock(*this);
      moveSelection(+1);
    }
    requestUpdate();
  });
}

void CalendarActivity::eventTimeLabel(const calendar::Event& event, const int32_t day, char* out,
                                      const size_t outSize) const {
  if (event.coversWholeDay(day)) {
    snprintf(out, outSize, "%s", tr(STR_CALENDAR_ALL_DAY));
    return;
  }
  if (event.startDay < day) {
    // Carried over from an earlier day: show when it ends.
    char end[10];
    calendartext::formatTime(event.endMin, use12HourClock(), end, sizeof(end));
    snprintf(out, outSize, "-%s", end);
    return;
  }
  calendartext::formatTime(event.startMin, use12HourClock(), out, outSize);
}

int CalendarActivity::timeColumnWidth() const {
  char sample[10];
  calendartext::formatTime(22 * 60, use12HourClock(), sample, sizeof(sample));
  const int clockWidth = renderer.getTextWidth(UI_10_FONT_ID, sample, EpdFontFamily::BOLD);
  const int allDayWidth = renderer.getTextWidth(UI_10_FONT_ID, tr(STR_CALENDAR_ALL_DAY), EpdFontFamily::BOLD);
  return std::max(clockWidth, allDayWidth) + TIME_GAP;
}

void CalendarActivity::drawEventLine(const int x, const int y, const int width, const calendar::Event& event,
                                     const int32_t day, const bool inverted, const char* prefix) const {
  char time[40];
  eventTimeLabel(event, day, time, sizeof(time));
  char lead[72];
  if (prefix && prefix[0] != '\0') {
    snprintf(lead, sizeof(lead), "%s  %s", prefix, time);
  } else {
    snprintf(lead, sizeof(lead), "%s", time);
  }
  renderer.drawText(UI_10_FONT_ID, x, y, lead, !inverted, EpdFontFamily::BOLD);
  int leadWidth = renderer.getTextWidth(UI_10_FONT_ID, lead, EpdFontFamily::BOLD) + TIME_GAP;
  // Without a prefix the lead is only a time, so titles can share one column.
  if (!prefix) leadWidth = std::max(leadWidth, timeColumnWidth());
  if (leadWidth >= width) return;
  const std::string title = renderer.truncatedText(UI_10_FONT_ID, event.title.c_str(), width - leadWidth);
  renderer.drawText(UI_10_FONT_ID, x + leadWidth, y, title.c_str(), !inverted);
}

void CalendarActivity::drawAgendaHeading(const Rect& body, const int y, const int32_t day) const {
  char date[80];
  calendartext::formatDate(day, tr(STR_CALENDAR_DAY_PATTERN), date, sizeof(date));
  char line[112];
  if (clockKnown && day == today) {
    snprintf(line, sizeof(line), "%s - %s", tr(STR_CALENDAR_TODAY), date);
  } else {
    snprintf(line, sizeof(line), "%s", date);
  }
  const int height = agendaHeadingHeight();
  renderer.drawText(UI_10_FONT_ID, body.x, y + HEADING_PADDING / 2, line, true, EpdFontFamily::BOLD);
  renderer.drawLine(body.x, y + height - 2, body.x + body.width, y + height - 2);
}

void CalendarActivity::renderAgenda(const Rect& body) {
  if (agendaRows.empty()) {
    renderMessage(body, tr(STR_CALENDAR_NO_EVENTS), nullptr);
    return;
  }
  const int bottom = body.y + body.height;
  int y = body.y;
  if (agendaRows[agendaTop].selectable()) {
    drawAgendaHeading(body, y, agendaRows[agendaTop].day);
    y += agendaHeadingHeight();
  }
  for (size_t i = agendaTop; i < agendaRows.size(); ++i) {
    const AgendaRow& row = agendaRows[i];
    const int height = agendaRowHeight(row);
    if (y + height > bottom) break;
    if (row.event == AgendaRow::HEADER) {
      // A heading needs room for at least one of its rows below it.
      if (y + height + renderer.getLineHeight(UI_10_FONT_ID) + EVENT_PADDING > bottom) break;
      drawAgendaHeading(body, y, row.day);
    } else {
      const bool selected = static_cast<int>(i) == selectedRow;
      if (selected) renderer.fillRect(body.x, y, body.width, height);
      const int textX = body.x + EVENT_PADDING / 2;
      const int textY = y + EVENT_PADDING / 2;
      if (row.event == AgendaRow::EMPTY) {
        renderer.drawText(UI_10_FONT_ID, textX, textY, tr(STR_CALENDAR_NO_EVENTS), !selected);
      } else {
        drawEventLine(textX, textY, body.width - EVENT_PADDING, data.events[row.event], row.day, selected);
      }
    }
    y += height;
  }
}

void CalendarActivity::renderWeek(const Rect& body) {
  const int32_t weekStart = calendar::weekStartDay(selectedDay, WEEK_START);
  const int blockHeight = body.height / 7;
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  const int maxLines = std::max(1, (blockHeight - 6) / lineHeight);
  const int eventsX = body.x + WEEK_LABEL_WIDTH + 8;
  const int eventsWidth = body.width - WEEK_LABEL_WIDTH - 8 - SELECTION_BORDER - 2;

  for (int i = 0; i < 7; ++i) {
    const int32_t day = weekStart + i;
    const int top = body.y + i * blockHeight;
    if (i > 0) renderer.drawLine(body.x, top, body.x + body.width, top);

    char name[16];
    calendartext::shortWeekday(day, name, sizeof(name));
    renderer.drawText(SMALL_FONT_ID, body.x + 8, top + 6, name);

    char number[8];
    snprintf(number, sizeof(number), "%d", calendar::civilFromDays(day).day);
    const int numberY = top + 8 + renderer.getLineHeight(SMALL_FONT_ID);
    const bool isToday = clockKnown && day == today;
    if (isToday) {
      const int numberWidth = renderer.getTextWidth(UI_12_FONT_ID, number, EpdFontFamily::BOLD);
      renderer.fillRect(body.x + 4, numberY - 2, numberWidth + 8, renderer.getLineHeight(UI_12_FONT_ID) + 4);
    }
    renderer.drawText(UI_12_FONT_ID, body.x + 8, numberY, number, !isToday, EpdFontFamily::BOLD);

    data.eventsOnDay(day, dayEvents);
    const int count = static_cast<int>(dayEvents.size());
    const int shown = count > maxLines ? maxLines - 1 : count;
    int lineY = top + 4;
    for (int line = 0; line < shown; ++line) {
      drawEventLine(eventsX, lineY, eventsWidth, data.events[dayEvents[line]], day, false);
      lineY += lineHeight;
    }
    if (count > shown) {
      char more[32];
      snprintf(more, sizeof(more), tr(STR_CALENDAR_MORE), count - shown);
      renderer.drawText(UI_10_FONT_ID, eventsX, lineY, more);
    }

    if (day == selectedDay) {
      renderer.drawRect(body.x, top + 1, body.width, blockHeight - 1, SELECTION_BORDER, true);
    }
  }
}

void CalendarActivity::renderMonth(const Rect& body) {
  const calendar::Date cursor = calendar::civilFromDays(selectedDay);
  const calendar::MonthGrid grid = calendar::monthGrid(cursor.year, cursor.month, WEEK_START);
  const int cellWidth = body.width / 7;
  const int gridWidth = cellWidth * 7;
  const int namesHeight = renderer.getLineHeight(SMALL_FONT_ID) + 8;
  const int cellHeight = std::min(MONTH_MAX_CELL_HEIGHT, (body.height * 6 / 10 - namesHeight) / grid.weeks);
  const int gridTop = body.y + namesHeight;

  for (int column = 0; column < 7; ++column) {
    char name[16];
    calendartext::shortWeekday(grid.firstCellDay + column, name, sizeof(name));
    const int nameWidth = renderer.getTextWidth(SMALL_FONT_ID, name);
    renderer.drawText(SMALL_FONT_ID, body.x + column * cellWidth + (cellWidth - nameWidth) / 2, body.y + 2, name);
  }

  const int32_t lastOfMonth = grid.firstOfMonth + grid.dayCount - 1;
  for (int row = 0; row < grid.weeks; ++row) {
    for (int column = 0; column < 7; ++column) {
      const int32_t day = grid.firstCellDay + row * 7 + column;
      const int x = body.x + column * cellWidth;
      const int y = gridTop + row * cellHeight;
      renderer.drawRect(x, y, cellWidth + 1, cellHeight + 1);
      if (day < grid.firstOfMonth || day > lastOfMonth) continue;

      char number[8];
      snprintf(number, sizeof(number), "%d", calendar::civilFromDays(day).day);
      const bool isToday = clockKnown && day == today;
      if (isToday) {
        const int numberWidth = renderer.getTextWidth(UI_10_FONT_ID, number, EpdFontFamily::BOLD);
        renderer.fillRect(x + 3, y + 3, numberWidth + 8, renderer.getLineHeight(UI_10_FONT_ID) + 4);
      }
      renderer.drawText(UI_10_FONT_ID, x + 7, y + 5, number, !isToday, EpdFontFamily::BOLD);

      data.eventsOnDay(day, dayEvents);
      const int markers = std::min(static_cast<int>(dayEvents.size()), MONTH_MAX_MARKERS);
      const int markerY = y + cellHeight - MONTH_MARKER_SIZE - 5;
      for (int marker = 0; marker < markers; ++marker) {
        renderer.fillRect(x + 7 + marker * (MONTH_MARKER_SIZE + MONTH_MARKER_GAP), markerY, MONTH_MARKER_SIZE,
                          MONTH_MARKER_SIZE);
      }
    }
  }

  const int32_t weekStart = calendar::weekStartDay(selectedDay, WEEK_START);
  const int selectedRowIndex = (weekStart - grid.firstCellDay) / 7;
  renderer.drawRect(body.x, gridTop + selectedRowIndex * cellHeight, gridWidth + 1, cellHeight + 1, SELECTION_BORDER,
                    true);

  // Below the grid: the highlighted week's events, as many as fit.
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID) + 4;
  const int listTop = gridTop + grid.weeks * cellHeight + 12;
  const int maxLines = std::max(0, (body.y + body.height - listTop) / lineHeight);
  int total = 0;
  for (int i = 0; i < 7; ++i) {
    data.eventsOnDay(weekStart + i, dayEvents);
    total += static_cast<int>(dayEvents.size());
  }
  if (maxLines == 0) return;
  if (total == 0) {
    renderer.drawText(UI_10_FONT_ID, body.x, listTop, tr(STR_CALENDAR_NO_EVENTS));
    return;
  }
  const int shown = total > maxLines ? maxLines - 1 : total;
  int drawn = 0;
  int lineY = listTop;
  for (int i = 0; i < 7 && drawn < shown; ++i) {
    const int32_t day = weekStart + i;
    data.eventsOnDay(day, dayEvents);
    char weekday[16];
    calendartext::shortWeekday(day, weekday, sizeof(weekday));
    char prefix[24];
    snprintf(prefix, sizeof(prefix), "%s %d", weekday, calendar::civilFromDays(day).day);
    for (size_t e = 0; e < dayEvents.size() && drawn < shown; ++e) {
      drawEventLine(body.x, lineY, body.width, data.events[dayEvents[e]], day, false, prefix);
      lineY += lineHeight;
      ++drawn;
    }
  }
  if (total > shown) {
    char more[32];
    snprintf(more, sizeof(more), tr(STR_CALENDAR_MORE), total - shown);
    renderer.drawText(UI_10_FONT_ID, body.x, lineY, more);
  }
}

void CalendarActivity::renderMessage(const Rect& body, const char* title, const char* hint) const {
  const int middle = body.y + body.height / 2;
  const int titleWidth = renderer.getTextWidth(UI_12_FONT_ID, title, EpdFontFamily::BOLD);
  renderer.drawText(UI_12_FONT_ID, body.x + (body.width - titleWidth) / 2, middle - 24, title, true,
                    EpdFontFamily::BOLD);
  if (!hint) return;
  const int hintWidth = renderer.getTextWidth(UI_10_FONT_ID, hint);
  renderer.drawText(UI_10_FONT_ID, body.x + (body.width - hintWidth) / 2, middle + 10, hint);
}

void CalendarActivity::renderMenu(const Rect& body) const {
  const auto& accounts = CALENDAR_ACCOUNTS.getAccounts();
  const int rowHeight = renderer.getLineHeight(UI_12_FONT_ID) + MENU_ROW_PADDING;
  const int textX = body.x + MENU_MARKER_SIZE + 22;
  for (int i = 0; i < menuItemCount(); ++i) {
    const int y = body.y + i * rowHeight;
    if (y + rowHeight > body.y + body.height) break;
    const bool selected = i == menuIndex;
    if (selected) renderer.fillRect(body.x, y, body.width, rowHeight);
    const bool isActiveAccount = i > 0 && static_cast<size_t>(i - 1) == CALENDAR_ACCOUNTS.getActiveIndex();
    if (isActiveAccount) {
      renderer.fillRect(body.x + 10, y + (rowHeight - MENU_MARKER_SIZE) / 2, MENU_MARKER_SIZE, MENU_MARKER_SIZE,
                        !selected);
    }
    const char* label = i == 0 ? tr(STR_CALENDAR_SYNC_NOW) : accounts[i - 1].name.c_str();
    const std::string fitted =
        renderer.truncatedText(UI_12_FONT_ID, label, body.x + body.width - textX - 8, EpdFontFamily::BOLD);
    renderer.drawText(UI_12_FONT_ID, textX, y + MENU_ROW_PADDING / 2, fitted.c_str(), !selected,
                      i == 0 ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR);
  }
}

void CalendarActivity::lastSyncLabel(char* out, const size_t outSize) const {
  out[0] = '\0';
  if (dataState != DataState::READY || data.generated <= 0) return;
  const time_t generated = static_cast<time_t>(data.generated);
  struct tm local{};
  if (!localtime_r(&generated, &local)) return;
  char date[48];
  calendartext::formatDate(calendar::daysFromCivil(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday), "%D %M",
                           date, sizeof(date));
  char clock[10];
  calendartext::formatTime(local.tm_hour * 60 + local.tm_min, use12HourClock(), clock, sizeof(clock));
  snprintf(out, outSize, "%s %s, %s", tr(STR_CALENDAR_SYNCED), date, clock);
}

void CalendarActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const Rect body = bodyRect();

  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, tr(STR_CALENDAR));

  if (menuOpen) {
    char synced[96];
    lastSyncLabel(synced, sizeof(synced));
    GUI.drawSubHeader(renderer, Rect{0, metrics.topPadding + metrics.headerHeight, pageWidth, metrics.tabBarHeight},
                      synced);
    renderMenu(body);
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer(cleanNextRefresh ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
    cleanNextRefresh = false;
    return;
  }

  char period[64] = "";
  if (dataState == DataState::READY) {
    if (view == View::WEEK) {
      calendartext::formatWeekRange(calendar::weekStartDay(selectedDay, WEEK_START), period, sizeof(period));
    } else {
      const calendar::Date cursor = calendar::civilFromDays(selectedDay);
      calendartext::formatMonthYear(cursor.year, cursor.month, period, sizeof(period));
    }
  } else if (clockKnown) {
    calendartext::formatDate(today, tr(STR_CALENDAR_DATE_PATTERN), period, sizeof(period));
  }
  GUI.drawSubHeader(renderer, Rect{0, metrics.topPadding + metrics.headerHeight, pageWidth, metrics.tabBarHeight},
                    period, dataState == DataState::READY ? viewName(view) : nullptr);

  switch (dataState) {
    case DataState::MISSING:
      renderMessage(body, tr(STR_CALENDAR_NO_DATA), tr(STR_CALENDAR_NO_DATA_HINT));
      break;
    case DataState::UNREADABLE:
      renderMessage(body, tr(STR_CALENDAR_BAD_DATA), tr(STR_CALENDAR_NO_DATA_HINT));
      break;
    case DataState::READY:
      if (view == View::AGENDA) {
        renderAgenda(body);
      } else if (view == View::WEEK) {
        renderWeek(body);
      } else {
        renderMonth(body);
      }
      break;
  }

  if (dataState == DataState::READY) {
    const View previous = static_cast<View>((static_cast<int>(view) + 2) % 3);
    const View next = static_cast<View>((static_cast<int>(view) + 1) % 3);
    const auto labels = mappedInput.mapLabels(tr(STR_HOME), tr(STR_OPEN), viewName(previous), viewName(next));
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  } else {
    const auto labels = mappedInput.mapLabels(tr(STR_HOME), tr(STR_CALENDAR_SYNC_NOW), "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  }

  renderer.displayBuffer(cleanNextRefresh ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  cleanNextRefresh = false;
}
