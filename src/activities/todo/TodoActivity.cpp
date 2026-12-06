#include "TodoActivity.h"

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

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "TodoDetailActivity.h"
#include "TodoSyncActivity.h"
#include "TodoUserStore.h"
#include "activities/calendar/CalendarText.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {

// Thousands of tasks are still far below this; anything larger is not a snapshot.
constexpr size_t MAX_CACHE_BYTES = 512 * 1024;

constexpr int HEADING_PADDING = 14;
constexpr int TASK_PADDING = 14;
constexpr int CHECKBOX_SIZE = 18;
constexpr int CHECKBOX_BORDER = 2;
constexpr int CHECKBOX_GAP = 12;
constexpr int SUBTASK_INDENT = 30;
constexpr int DUE_GAP = 12;

constexpr unsigned long MENU_HOLD_MS = 700;
constexpr int MENU_ROW_PADDING = 22;
constexpr int MENU_MARKER_SIZE = 10;
// A snapshot older than this is refreshed when the screen opens.
constexpr int64_t STALE_AFTER_SECONDS = 6 * 60 * 60;

}  // namespace

void TodoActivity::onEnter() {
  Activity::onEnter();
  readToday();
  // A missing users file is normal before the first setup.
  if (Storage.exists(TodoUserStore::getFilePath())) TODO_USERS.loadFromFile();
  loadData();
  chooseStartView();
  menuOpen = false;
  autoSyncChecked = false;
  cleanNextRefresh = true;
  requestUpdate();
}

void TodoActivity::readToday() {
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
    LOG_INF("TODO", "No trusted clock; today's date is unknown");
    return;
  }
  today = calendar::daysFromCivil(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday);
  local.tm_isdst = -1;
  nowEpoch = static_cast<int64_t>(mktime(&local));
}

void TodoActivity::loadData() {
  data.clear();
  pending.clear();
  rows.clear();
  selectedRow = -1;
  topRow = 0;

  const size_t userIndex = TODO_USERS.getActiveIndex();
  const std::string path = TodoUserStore::cachePath(userIndex);
  if (!Storage.exists(path.c_str())) {
    dataState = DataState::MISSING;
    return;
  }
  std::string json;
  if (!Storage.readFileToString("TODO", path, MAX_CACHE_BYTES, json)) {
    LOG_ERR("TODO", "Could not read %s", path.c_str());
    dataState = DataState::UNREADABLE;
    return;
  }
  const todo::ParseResult result = todo::parseTodoJson(json.c_str(), json.size(), data);
  if (result != todo::ParseResult::OK) {
    LOG_ERR("TODO", "Snapshot rejected (%d), %u bytes", static_cast<int>(result), static_cast<unsigned>(json.size()));
    dataState = DataState::UNREADABLE;
    return;
  }
  TodoUserStore::loadPending(userIndex, pending);
  LOG_INF("TODO", "Loaded %u tasks, %u check-offs to send", static_cast<unsigned>(data.taskCount()),
          static_cast<unsigned>(pending.size()));
  dataState = DataState::READY;
  buildRows();
}

// Today is the more useful opening view, but only when something is due.
void TodoActivity::chooseStartView() {
  if (dataState != DataState::READY) return;
  // Start at the top: buildRows() would otherwise keep the cursor on the task loadData() selected.
  view = View::TODAY;
  selectedRow = -1;
  buildRows();
  if (rows.empty()) {
    view = View::ALL;
    buildRows();
  }
}

void TodoActivity::buildRows() {
  // Remember the task under the cursor by position in the snapshot, which both views share.
  int keepList = -1;
  int keepTask = -1;
  if (selectedRow >= 0 && selectedRow < static_cast<int>(rows.size())) {
    keepList = rows[selectedRow].list;
    keepTask = rows[selectedRow].task;
  }

  if (view == View::TODAY && clockKnown) {
    todo::buildTodayRows(data, today, rows);
  } else if (view == View::TODAY) {
    rows.clear();
  } else {
    todo::buildAllRows(data, rows);
  }

  selectedRow = -1;
  for (size_t i = 0; i < rows.size(); ++i) {
    if (!rows[i].selectable()) continue;
    if (selectedRow < 0) selectedRow = static_cast<int>(i);
    if (rows[i].list == keepList && rows[i].task == keepTask) {
      selectedRow = static_cast<int>(i);
      break;
    }
  }
  topRow = 0;
  scrollToSelection();
}

int TodoActivity::rowHeight(const todo::Row& row) const {
  return renderer.getLineHeight(UI_10_FONT_ID) + (row.selectable() ? TASK_PADDING : HEADING_PADDING);
}

void TodoActivity::scrollToSelection() {
  if (selectedRow < 0) {
    topRow = 0;
    return;
  }
  if (selectedRow <= topRow) {
    topRow = selectedRow;
    // Bring the group's heading along when the cursor reaches its first task.
    if (topRow > 0 && !rows[topRow - 1].selectable()) --topRow;
    return;
  }
  const int available = bodyRect().height;
  while (topRow < selectedRow) {
    int used = 0;
    for (int i = topRow; i <= selectedRow; ++i) used += rowHeight(rows[i]);
    if (used <= available) break;
    ++topRow;
  }
}

Rect TodoActivity::bodyRect() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect content = UITheme::getContentArea(renderer);
  const int top =
      content.y + metrics.topPadding + metrics.headerHeight + metrics.tabBarHeight + metrics.verticalSpacing;
  const int bottom = content.y + content.height - metrics.buttonHintsHeight - metrics.verticalSpacing;
  return Rect{content.x + metrics.contentSidePadding, top, content.width - 2 * metrics.contentSidePadding,
              std::max(0, bottom - top)};
}

const todo::Task* TodoActivity::selectedTask() const {
  if (selectedRow < 0 || selectedRow >= static_cast<int>(rows.size()) || !rows[selectedRow].selectable()) {
    return nullptr;
  }
  return &data.lists[rows[selectedRow].list].tasks[rows[selectedRow].task];
}

bool TodoActivity::isChecked(const todo::Row& row) const {
  const todo::TaskList& list = data.lists[row.list];
  return pending.contains(list.id, list.tasks[row.task].id);
}

const char* TodoActivity::viewName(const View which) const {
  return which == View::TODAY ? tr(STR_CALENDAR_TODAY) : tr(STR_TODO_VIEW_ALL);
}

void TodoActivity::switchView() {
  view = view == View::TODAY ? View::ALL : View::TODAY;
  buildRows();
  cleanNextRefresh = true;
}

void TodoActivity::moveSelection(const int direction) {
  int candidate = selectedRow + direction;
  while (candidate >= 0 && candidate < static_cast<int>(rows.size()) && !rows[candidate].selectable()) {
    candidate += direction;
  }
  if (candidate < 0 || candidate >= static_cast<int>(rows.size())) return;
  selectedRow = candidate;
  scrollToSelection();
}

void TodoActivity::toggleSelected() {
  if (!selectedTask()) return;
  pending.toggle(data, rows[selectedRow].list, rows[selectedRow].task);
  if (!TodoUserStore::savePending(TODO_USERS.getActiveIndex(), pending)) {
    LOG_ERR("TODO", "Could not save pending check-offs");
  }
}

void TodoActivity::openSelected() {
  const todo::Task* task = selectedTask();
  if (!task) return;
  auto detail =
      makeUniqueNoThrow<TodoDetailActivity>(renderer, mappedInput, *task, data.lists[rows[selectedRow].list].name);
  if (!detail) {
    LOG_ERR("TODO", "OOM: task detail activity");
    return;
  }
  {
    RenderLock lock(*this);
    cleanNextRefresh = true;
  }
  startActivityForResult(std::move(detail), [](const ActivityResult&) {});
}

bool TodoActivity::shouldAutoSync() const {
  if (!TODO_USERS.getActive()) return false;
  if (dataState != DataState::READY) return true;
  return clockKnown && data.generated > 0 && nowEpoch - data.generated > STALE_AFTER_SECONDS;
}

void TodoActivity::startSync() {
  auto sync = makeUniqueNoThrow<TodoSyncActivity>(renderer, mappedInput);
  if (!sync) {
    LOG_ERR("TODO", "OOM: to-do sync activity");
    return;
  }
  startActivityForResult(std::move(sync), [this](const ActivityResult&) {
    RenderLock lock(*this);
    const bool hadData = dataState == DataState::READY;
    readToday();
    loadData();
    // The first download picks the opening view; later syncs keep the one in use.
    if (!hadData) chooseStartView();
    cleanNextRefresh = true;
  });
}

int TodoActivity::menuItemCount() const { return 1 + static_cast<int>(TODO_USERS.getUsers().size()); }

void TodoActivity::closeMenu() {
  RenderLock lock(*this);
  menuOpen = false;
  cleanNextRefresh = true;
}

void TodoActivity::loopMenu() {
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
      // Switching shows that user's last snapshot; it syncs on demand or when stale.
      if (TODO_USERS.setActive(static_cast<size_t>(chosen - 1))) {
        loadData();
        chooseStartView();
      }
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

void TodoActivity::loop() {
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
      switchView();
    }
    requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Right)) {
    openSelected();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    {
      RenderLock lock(*this);
      toggleSelected();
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

void TodoActivity::drawHeading(const Rect& body, const int y, const todo::Row& row) const {
  const char* label = "";
  switch (row.kind) {
    case todo::Row::Kind::OVERDUE_HEADER:
      label = tr(STR_TODO_OVERDUE);
      break;
    case todo::Row::Kind::TODAY_HEADER:
      label = tr(STR_CALENDAR_TODAY);
      break;
    case todo::Row::Kind::LIST_HEADER:
      label = data.lists[row.list].name.c_str();
      break;
    case todo::Row::Kind::TASK:
      break;
  }
  const int height = rowHeight(row);
  const std::string fitted = renderer.truncatedText(UI_10_FONT_ID, label, body.width, EpdFontFamily::BOLD);
  renderer.drawText(UI_10_FONT_ID, body.x, y + HEADING_PADDING / 2, fitted.c_str(), true, EpdFontFamily::BOLD);
  renderer.drawLine(body.x, y + height - 2, body.x + body.width, y + height - 2);
}

void TodoActivity::drawTask(const Rect& body, const int y, const todo::Row& row, const bool selected) const {
  const todo::Task& task = data.lists[row.list].tasks[row.task];
  const bool checked = isChecked(row);
  const int height = rowHeight(row);
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  if (selected) renderer.fillRect(body.x, y, body.width, height);

  const int boxX = body.x + TASK_PADDING / 2 + (row.indented ? SUBTASK_INDENT : 0);
  const int boxY = y + (height - CHECKBOX_SIZE) / 2;
  renderer.drawRect(boxX, boxY, CHECKBOX_SIZE, CHECKBOX_SIZE, CHECKBOX_BORDER, !selected);
  if (checked) {
    const int inset = CHECKBOX_BORDER + 3;
    renderer.fillRect(boxX + inset, boxY + inset, CHECKBOX_SIZE - 2 * inset, CHECKBOX_SIZE - 2 * inset, !selected);
  }

  const int textX = boxX + CHECKBOX_SIZE + CHECKBOX_GAP;
  const int textY = y + TASK_PADDING / 2;
  int textRight = body.x + body.width - TASK_PADDING / 2;

  // The Today group already says when; every other dated task shows its day.
  const bool showDue = task.hasDue() && !(view == View::TODAY && clockKnown && task.dueDay == today);
  if (showDue) {
    char due[24];
    calendartext::formatShortDate(task.dueDay, due, sizeof(due));
    const bool overdue = clockKnown && task.dueDay < today;
    const EpdFontFamily::Style style = overdue ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
    const int dueWidth = renderer.getTextWidth(UI_10_FONT_ID, due, style);
    renderer.drawText(UI_10_FONT_ID, textRight - dueWidth, textY, due, !selected, style);
    textRight -= dueWidth + DUE_GAP;
  }
  if (textRight <= textX) return;

  const std::string title = renderer.truncatedText(UI_10_FONT_ID, task.title.c_str(), textRight - textX);
  renderer.drawText(UI_10_FONT_ID, textX, textY, title.c_str(), !selected);
  if (checked) {
    const int strikeY = textY + lineHeight / 2 + 1;
    const int titleWidth = renderer.getTextWidth(UI_10_FONT_ID, title.c_str());
    renderer.drawLine(textX, strikeY, textX + titleWidth, strikeY, 2, !selected);
  }
}

void TodoActivity::renderRows(const Rect& body) const {
  if (rows.empty()) {
    if (view == View::TODAY && !clockKnown) {
      renderMessage(body, tr(STR_CALENDAR_NO_CLOCK), nullptr);
    } else if (view == View::TODAY && data.taskCount() > 0) {
      renderMessage(body, tr(STR_TODO_NOTHING_TODAY), nullptr);
    } else {
      renderMessage(body, tr(STR_TODO_NO_TASKS), nullptr);
    }
    return;
  }
  const int bottom = body.y + body.height;
  const int taskHeight = renderer.getLineHeight(UI_10_FONT_ID) + TASK_PADDING;
  int y = body.y;
  for (size_t i = topRow; i < rows.size(); ++i) {
    const todo::Row& row = rows[i];
    const int height = rowHeight(row);
    if (y + height > bottom) break;
    if (row.selectable()) {
      drawTask(body, y, row, static_cast<int>(i) == selectedRow);
    } else {
      // A heading needs room for at least one of its tasks below it.
      if (y + height + taskHeight > bottom) break;
      drawHeading(body, y, row);
    }
    y += height;
  }
}

void TodoActivity::renderMessage(const Rect& body, const char* title, const char* hint) const {
  const Rect titleBounds{body.x, body.y + body.height / 2 - 60, body.width, 60};
  UITheme::drawCenteredWrappedText(renderer, titleBounds, UI_12_FONT_ID, title, 2, true, EpdFontFamily::BOLD);
  if (!hint) return;
  const Rect hintBounds{body.x, titleBounds.y + titleBounds.height + 10, body.width, 90};
  UITheme::drawCenteredWrappedText(renderer, hintBounds, UI_10_FONT_ID, hint, 3);
}

void TodoActivity::renderMenu(const Rect& body) const {
  const auto& users = TODO_USERS.getUsers();
  const int height = renderer.getLineHeight(UI_12_FONT_ID) + MENU_ROW_PADDING;
  const int textX = body.x + MENU_MARKER_SIZE + 22;
  for (int i = 0; i < menuItemCount(); ++i) {
    const int y = body.y + i * height;
    if (y + height > body.y + body.height) break;
    const bool selected = i == menuIndex;
    if (selected) renderer.fillRect(body.x, y, body.width, height);
    const bool isActiveUser = i > 0 && static_cast<size_t>(i - 1) == TODO_USERS.getActiveIndex();
    if (isActiveUser) {
      renderer.fillRect(body.x + 10, y + (height - MENU_MARKER_SIZE) / 2, MENU_MARKER_SIZE, MENU_MARKER_SIZE,
                        !selected);
    }
    const char* label = i == 0 ? tr(STR_CALENDAR_SYNC_NOW) : users[i - 1].name.c_str();
    const std::string fitted =
        renderer.truncatedText(UI_12_FONT_ID, label, body.x + body.width - textX - 8, EpdFontFamily::BOLD);
    renderer.drawText(UI_12_FONT_ID, textX, y + MENU_ROW_PADDING / 2, fitted.c_str(), !selected,
                      i == 0 ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR);
  }
}

void TodoActivity::lastSyncLabel(char* out, const size_t outSize) const {
  out[0] = '\0';
  if (dataState != DataState::READY || data.generated <= 0) return;
  const time_t generated = static_cast<time_t>(data.generated);
  struct tm local{};
  if (!localtime_r(&generated, &local)) return;
  char date[24];
  calendartext::formatShortDate(calendar::daysFromCivil(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday), date,
                                sizeof(date));
  char clock[10];
  calendartext::formatTime(local.tm_hour * 60 + local.tm_min, SETTINGS.clockFormat == 1, clock, sizeof(clock));
  snprintf(out, outSize, "%s %s, %s", tr(STR_CALENDAR_SYNCED), date, clock);
}

// "Ana - 2 to send": whose list this is and how many check-offs wait for a sync.
void TodoActivity::statusLabel(char* out, const size_t outSize) const {
  const TodoUser* user = TODO_USERS.getActive();
  const char* name = user ? user->name.c_str() : "";
  if (pending.empty()) {
    snprintf(out, outSize, "%s", name);
    return;
  }
  char waiting[40];
  snprintf(waiting, sizeof(waiting), tr(STR_TODO_TO_SEND), static_cast<int>(pending.size()));
  snprintf(out, outSize, "%s%s%s", name, name[0] ? " - " : "", waiting);
}

void TodoActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const Rect body = bodyRect();
  const Rect subHeader{0, metrics.topPadding + metrics.headerHeight, pageWidth, metrics.tabBarHeight};

  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, tr(STR_TODO));

  if (menuOpen) {
    char synced[96];
    lastSyncLabel(synced, sizeof(synced));
    GUI.drawSubHeader(renderer, subHeader, synced);
    renderMenu(body);
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    renderer.displayBuffer(cleanNextRefresh ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
    cleanNextRefresh = false;
    return;
  }

  char status[112];
  statusLabel(status, sizeof(status));
  GUI.drawSubHeader(renderer, subHeader, status, dataState == DataState::READY ? viewName(view) : nullptr);

  const bool hasUser = TODO_USERS.getActive() != nullptr;
  switch (dataState) {
    case DataState::MISSING:
      if (hasUser) {
        renderMessage(body, tr(STR_TODO_NO_DATA), tr(STR_TODO_NO_DATA_HINT));
      } else {
        renderMessage(body, tr(STR_TODO_NO_USER), tr(STR_TODO_NO_USER_HINT));
      }
      break;
    case DataState::UNREADABLE:
      renderMessage(body, tr(STR_TODO_BAD_DATA), tr(STR_TODO_NO_DATA_HINT));
      break;
    case DataState::READY:
      renderRows(body);
      break;
  }

  if (dataState == DataState::READY) {
    const View other = view == View::TODAY ? View::ALL : View::TODAY;
    const todo::Task* task = selectedTask();
    const char* confirm = !task ? "" : isChecked(rows[selectedRow]) ? tr(STR_TODO_UNDO) : tr(STR_TODO_DONE);
    const auto labels = mappedInput.mapLabels(tr(STR_HOME), confirm, viewName(other), task ? tr(STR_TODO_DETAILS) : "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  } else {
    const auto labels = mappedInput.mapLabels(tr(STR_HOME), hasUser ? tr(STR_CALENDAR_SYNC_NOW) : "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  }

  renderer.displayBuffer(cleanNextRefresh ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  cleanNextRefresh = false;
}
