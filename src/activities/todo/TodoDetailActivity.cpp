#include "TodoDetailActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <string>
#include <vector>

#include "MappedInputManager.h"
#include "activities/calendar/CalendarText.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {

constexpr int TITLE_MAX_LINES = 5;
constexpr int SECTION_GAP = 14;

}  // namespace

void TodoDetailActivity::onEnter() {
  Activity::onEnter();
  requestUpdate();
}

void TodoDetailActivity::loop() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finish();
  }
}

int TodoDetailActivity::drawWrapped(const int fontId, const int x, int y, const int width, const char* text,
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

void TodoDetailActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect content = UITheme::getContentArea(renderer);
  const int x = content.x + metrics.contentSidePadding;
  const int width = content.width - 2 * metrics.contentSidePadding;
  const int bottom = content.y + content.height - metrics.buttonHintsHeight - metrics.verticalSpacing;

  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight}, tr(STR_TODO));

  int y = content.y + metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing + SECTION_GAP;
  y = drawWrapped(UI_12_FONT_ID, x, y, width, task.title.c_str(), TITLE_MAX_LINES, true);

  if (task.hasDue()) {
    y += SECTION_GAP;
    renderer.drawText(SMALL_FONT_ID, x, y, tr(STR_TODO_DUE));
    y += renderer.getLineHeight(SMALL_FONT_ID) + 2;
    char due[80];
    calendartext::formatDate(task.dueDay, tr(STR_CALENDAR_DATE_PATTERN), due, sizeof(due));
    y = drawWrapped(UI_10_FONT_ID, x, y, width, due, 2, false);
  }
  if (!listName.empty()) {
    y += SECTION_GAP;
    renderer.drawText(SMALL_FONT_ID, x, y, tr(STR_TODO_LIST));
    y += renderer.getLineHeight(SMALL_FONT_ID) + 2;
    y = drawWrapped(UI_10_FONT_ID, x, y, width, listName.c_str(), 1, false);
  }
  if (!task.notes.empty()) {
    y += SECTION_GAP;
    renderer.drawLine(x, y, x + width, y);
    y += SECTION_GAP;
    const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID) + 2;
    drawWrapped(UI_10_FONT_ID, x, y, width, task.notes.c_str(), std::max(0, (bottom - y) / lineHeight), false);
  }

  const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer(HalDisplay::HALF_REFRESH);
}
