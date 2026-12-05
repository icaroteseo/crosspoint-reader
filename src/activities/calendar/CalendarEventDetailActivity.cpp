#include "CalendarEventDetailActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "CalendarText.h"
#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {

constexpr int TITLE_MAX_LINES = 4;
constexpr int FIELD_MAX_LINES = 3;
constexpr int SECTION_GAP = 14;

}  // namespace

void CalendarEventDetailActivity::onEnter() {
  Activity::onEnter();
  requestUpdate();
}

void CalendarEventDetailActivity::loop() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finish();
  }
}

int CalendarEventDetailActivity::drawWrapped(const int fontId, const int x, int y, const int width, const char* text,
                                             const int maxLines, const bool bold) const {
  if (maxLines <= 0) return y;
  const EpdFontFamily::Style style = bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
  const std::vector<std::string> lines = renderer.wrappedText(fontId, text, width, maxLines, style);
  const int lineHeight = renderer.getLineHeight(fontId) + 2;
  for (const std::string& line : lines) {
    renderer.drawText(fontId, x, y, line.c_str(), true, style);
    y += lineHeight;
  }
  return y;
}

void CalendarEventDetailActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect content = UITheme::getContentArea(renderer);
  const int x = content.x + metrics.contentSidePadding;
  const int width = content.width - 2 * metrics.contentSidePadding;
  const int bottom = content.y + content.height - metrics.buttonHintsHeight - metrics.verticalSpacing;
  const bool use12Hour = SETTINGS.clockFormat == 1;

  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight},
                 tr(STR_CALENDAR));

  int y = content.y + metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing + SECTION_GAP;
  y = drawWrapped(UI_12_FONT_ID, x, y, width, event.title.c_str(), TITLE_MAX_LINES, true);
  y += SECTION_GAP;

  char startDate[80];
  calendartext::formatDate(event.startDay, tr(STR_CALENDAR_DATE_PATTERN), startDate, sizeof(startDate));
  char when[200];
  if (event.allDay) {
    if (event.endDay > event.startDay) {
      char endDate[80];
      calendartext::formatDate(event.endDay, tr(STR_CALENDAR_DATE_PATTERN), endDate, sizeof(endDate));
      snprintf(when, sizeof(when), "%s - %s", startDate, endDate);
    } else {
      snprintf(when, sizeof(when), "%s", startDate);
    }
    y = drawWrapped(UI_10_FONT_ID, x, y, width, when, FIELD_MAX_LINES, false);
    y = drawWrapped(UI_10_FONT_ID, x, y, width, tr(STR_CALENDAR_ALL_DAY), 1, false);
  } else {
    char startTime[10];
    char endTime[10];
    calendartext::formatTime(event.startMin, use12Hour, startTime, sizeof(startTime));
    calendartext::formatTime(event.endMin, use12Hour, endTime, sizeof(endTime));
    y = drawWrapped(UI_10_FONT_ID, x, y, width, startDate, 2, false);
    if (event.endDay > event.startDay) {
      char endDate[80];
      calendartext::formatDate(event.endDay, tr(STR_CALENDAR_DAY_PATTERN), endDate, sizeof(endDate));
      snprintf(when, sizeof(when), "%s - %s, %s", startTime, endDate, endTime);
    } else {
      snprintf(when, sizeof(when), "%s - %s", startTime, endTime);
    }
    y = drawWrapped(UI_10_FONT_ID, x, y, width, when, 2, true);
  }

  if (!event.location.empty()) {
    y += SECTION_GAP;
    renderer.drawText(SMALL_FONT_ID, x, y, tr(STR_CALENDAR_WHERE));
    y += renderer.getLineHeight(SMALL_FONT_ID) + 2;
    y = drawWrapped(UI_10_FONT_ID, x, y, width, event.location.c_str(), FIELD_MAX_LINES, false);
  }
  if (!event.calendar.empty()) {
    y += SECTION_GAP;
    renderer.drawText(SMALL_FONT_ID, x, y, tr(STR_CALENDAR_WHICH));
    y += renderer.getLineHeight(SMALL_FONT_ID) + 2;
    y = drawWrapped(UI_10_FONT_ID, x, y, width, event.calendar.c_str(), 1, false);
  }
  if (!event.description.empty()) {
    y += SECTION_GAP;
    renderer.drawLine(x, y, x + width, y);
    y += SECTION_GAP;
    const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID) + 2;
    drawWrapped(UI_10_FONT_ID, x, y, width, event.description.c_str(), std::max(0, (bottom - y) / lineHeight), false);
  }

  const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer(HalDisplay::HALF_REFRESH);
}
