#include "WeatherActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "WeatherCache.h"
#include "WeatherConfigStore.h"
#include "WeatherIcons.h"
#include "WeatherSyncActivity.h"
#include "activities/calendar/CalendarText.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {

// A forecast older than this is refreshed when the screen opens.
constexpr int64_t STALE_AFTER_SECONDS = 2 * 60 * 60;

constexpr int HOURLY_ROWS = 12;

// Current conditions block.
constexpr int NOW_ICON_SIZE = 96;
constexpr int NOW_HEIGHT = 124;
constexpr int NOW_TEXT_GAP = 20;
constexpr int BIG_TEMP_SCALE = 512;  // 2x, in 1/256
constexpr int BIG_TEMP_FALLBACK_SCALE = 768;
constexpr uint32_t DEGREE_SIGN = 0x00B0;
constexpr uint32_t MINUS_SIGN = 0x2212;

constexpr int SECTION_GAP = 8;
constexpr int STATS_HEIGHT = 48;
constexpr int TABLE_HEADER_HEIGHT = 22;

// Hourly columns, as offsets from the body's left edge.
constexpr int HOUR_ICON_SIZE = 24;
constexpr int HOUR_ICON_X = 70;
constexpr int HOUR_TEMP_RIGHT = 152;
constexpr int HOUR_BAR_X = 172;
constexpr int HOUR_BAR_WIDTH = 92;
constexpr int HOUR_PERCENT_RIGHT = 314;
constexpr int HOUR_AMOUNT_X = 322;
constexpr int HOUR_ROW_MAX = 30;
constexpr int BAR_HEIGHT = 8;

// Daily columns.
constexpr int DAY_ICON_SIZE = 32;
constexpr int DAY_ICON_X = 74;
constexpr int DAY_LOW_RIGHT = 166;
constexpr int DAY_BAR_X = 178;
constexpr int DAY_BAR_WIDTH = 120;
constexpr int DAY_HIGH_X = 310;
constexpr int DAY_ROW_MAX = 52;

bool use12HourClock() { return SETTINGS.clockFormat == 1; }

}  // namespace

void WeatherActivity::onEnter() {
  Activity::onEnter();
  loadData();
  view = View::HOURLY;
  autoSyncChecked = false;
  cleanNextRefresh = true;
  requestUpdate();
}

void WeatherActivity::loadData() {
  nowSample = nullptr;
  firstHour = 0;
  today = -1;

  const int64_t clock = weathercache::nowEpoch();
  clockKnown = clock > 0;
  nowEpoch = clock;

  switch (weathercache::loadActive(data)) {
    case weathercache::LoadResult::NO_PLACE:
      dataState = DataState::NO_PLACE;
      return;
    case weathercache::LoadResult::MISSING:
      dataState = DataState::MISSING;
      return;
    case weathercache::LoadResult::UNREADABLE:
      dataState = DataState::UNREADABLE;
      return;
    case weathercache::LoadResult::READY:
      break;
  }

  // Without a clock the forecast is shown as it was at the sync.
  if (!clockKnown) nowEpoch = data.current.time;
  nowSample = weather::sampleAt(data, nowEpoch);
  if (!nowSample) {
    LOG_INF("WX", "Stored forecast does not cover the present hour");
    dataState = DataState::OUTDATED;
    return;
  }
  const int hour = weather::hourIndexAt(data, nowEpoch);
  firstHour = hour < 0 ? 0 : hour;
  today = weather::dayIndexAt(data, nowEpoch);
  dataState = DataState::READY;
}

bool WeatherActivity::shouldAutoSync() const {
  if (!WEATHER_CONFIG.getActive()) return false;
  if (dataState != DataState::READY) return true;
  return clockKnown && nowEpoch - data.current.time > STALE_AFTER_SECONDS;
}

void WeatherActivity::startSync() {
  if (!WEATHER_CONFIG.getActive()) return;
  auto sync = makeUniqueNoThrow<WeatherSyncActivity>(renderer, mappedInput);
  if (!sync) {
    LOG_ERR("WX", "OOM: weather sync activity");
    return;
  }
  startActivityForResult(std::move(sync), [this](const ActivityResult&) {
    RenderLock lock(*this);
    loadData();
    cleanNextRefresh = true;
  });
}

void WeatherActivity::switchView() {
  view = view == View::HOURLY ? View::DAILY : View::HOURLY;
  cleanNextRefresh = true;
}

void WeatherActivity::nextPlace() {
  const size_t count = WEATHER_CONFIG.getPlaces().size();
  if (count < 2) return;
  // Switching shows that place's last forecast; it syncs on demand or when stale.
  if (WEATHER_CONFIG.setActive((WEATHER_CONFIG.getActiveIndex() + 1) % count)) loadData();
  cleanNextRefresh = true;
}

const char* WeatherActivity::nextPlaceName() const {
  const auto& places = WEATHER_CONFIG.getPlaces();
  if (places.size() < 2) return "";
  return places[(WEATHER_CONFIG.getActiveIndex() + 1) % places.size()].name.c_str();
}

const char* WeatherActivity::viewName(const View which) const {
  return which == View::HOURLY ? tr(STR_WEATHER_VIEW_HOURLY) : tr(STR_WEATHER_VIEW_DAILY);
}

Rect WeatherActivity::bodyRect() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect content = UITheme::getContentArea(renderer);
  const int top =
      content.y + metrics.topPadding + metrics.headerHeight + metrics.tabBarHeight + metrics.verticalSpacing;
  const int bottom = content.y + content.height - metrics.buttonHintsHeight - metrics.verticalSpacing;
  return Rect{content.x + metrics.contentSidePadding, top, content.width - 2 * metrics.contentSidePadding,
              std::max(0, bottom - top)};
}

void WeatherActivity::loop() {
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
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    startSync();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Right)) {
    if (WEATHER_CONFIG.getPlaces().size() < 2) return;
    {
      RenderLock lock(*this);
      nextPlace();
    }
    if (shouldAutoSync()) {
      startSync();
      return;
    }
    requestUpdate();
    return;
  }
  if (dataState == DataState::READY && mappedInput.wasReleased(MappedInputManager::Button::Left)) {
    {
      RenderLock lock(*this);
      switchView();
    }
    requestUpdate();
  }
}

void WeatherActivity::formatClock(const int64_t epoch, char* out, const size_t outSize) const {
  calendartext::formatTime(weather::localMinuteOfDay(epoch, data.utcOffset), use12HourClock(), out, outSize);
}

bool WeatherActivity::hasPrecip(const float amount) const { return amount >= (data.imperial ? 0.01f : 0.1f); }

void WeatherActivity::formatPrecip(const float amount, char* out, const size_t outSize) const {
  if (data.imperial) {
    snprintf(out, outSize, "%.2f in", static_cast<double>(amount));
  } else {
    snprintf(out, outSize, "%.1f mm", static_cast<double>(amount));
  }
}

// "Updated 14:20", with the date when the forecast is from another day.
void WeatherActivity::updatedLabel(char* out, const size_t outSize) const {
  out[0] = '\0';
  if (dataState != DataState::READY && dataState != DataState::OUTDATED) return;
  char clock[10];
  formatClock(data.current.time, clock, sizeof(clock));
  const int32_t syncDay = weather::localDay(data.current.time, data.utcOffset);
  if (clockKnown && syncDay != weather::localDay(nowEpoch, data.utcOffset)) {
    char date[24];
    calendartext::formatShortDate(syncDay, date, sizeof(date));
    snprintf(out, outSize, "%s %s, %s", tr(STR_WEATHER_UPDATED), date, clock);
  } else {
    snprintf(out, outSize, "%s %s", tr(STR_WEATHER_UPDATED), clock);
  }
}

void WeatherActivity::renderMessage(const Rect& body, const char* title, const char* hint) const {
  const Rect titleBounds{body.x, body.y + body.height / 2 - 60, body.width, 60};
  UITheme::drawCenteredWrappedText(renderer, titleBounds, UI_12_FONT_ID, title, 2, true, EpdFontFamily::BOLD);
  if (!hint) return;
  const Rect hintBounds{body.x, titleBounds.y + titleBounds.height + 10, body.width, 90};
  UITheme::drawCenteredWrappedText(renderer, hintBounds, UI_10_FONT_ID, hint, 3);
}

// Draws e.g. "-3°" in enlarged digits with its top at `top`; returns the width.
int WeatherActivity::drawBigTemperature(const int x, const int top, const int value) const {
  // The reader font gives the cleanest enlargement; builds without it use the UI font.
  int fontId = NOTOSANS_18_FONT_ID;
  int scale = BIG_TEMP_SCALE;
  int32_t advance = 0;
  int digitTop = 0;
  if (!renderer.getCodepointMetrics(fontId, '0', EpdFontFamily::BOLD, advance, digitTop)) {
    fontId = UI_12_FONT_ID;
    scale = BIG_TEMP_FALLBACK_SCALE;
    if (!renderer.getCodepointMetrics(fontId, '0', EpdFontFamily::BOLD, advance, digitTop)) return 0;
  }
  const int baseline = top + digitTop * scale / 256;

  char digits[8];
  snprintf(digits, sizeof(digits), "%d", value < 0 ? -value : value);
  int cursor = x;
  if (value < 0)
    cursor += renderer.drawScaledCodepoint(fontId, MINUS_SIGN, EpdFontFamily::BOLD, cursor, baseline, scale);
  for (const char* digit = digits; *digit; ++digit) {
    cursor += renderer.drawScaledCodepoint(fontId, static_cast<uint32_t>(*digit), EpdFontFamily::BOLD, cursor, baseline,
                                           scale);
  }
  cursor += renderer.drawScaledCodepoint(fontId, DEGREE_SIGN, EpdFontFamily::BOLD, cursor, baseline, scale);
  return cursor - x;
}

int WeatherActivity::drawNow(const Rect& body) const {
  const weather::Sample& now = *nowSample;
  const weather::Condition condition = weather::conditionFromCode(now.code);
  weathericons::draw(renderer, weather::iconFor(condition, now.isDay), body.x,
                     body.y + (NOW_HEIGHT - NOW_ICON_SIZE) / 2, NOW_ICON_SIZE);

  const int textX = body.x + NOW_ICON_SIZE + NOW_TEXT_GAP;
  const int right = body.x + body.width;
  const int tempWidth = drawBigTemperature(textX, body.y + 2, now.temp);

  if (today >= 0) {
    // Today's range sits beside the temperature, values aligned in a column.
    const weather::Day& day = data.days[today];
    const int labelX = textX + tempWidth + 22;
    const int labelWidth = std::max(renderer.getTextWidth(UI_10_FONT_ID, tr(STR_WEATHER_HIGH)),
                                    renderer.getTextWidth(UI_10_FONT_ID, tr(STR_WEATHER_LOW)));
    const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
    char value[8];
    renderer.drawText(UI_10_FONT_ID, labelX, body.y + 4, tr(STR_WEATHER_HIGH));
    snprintf(value, sizeof(value), "%d°", day.tempMax);
    renderer.drawText(UI_10_FONT_ID, labelX + labelWidth + 10, body.y + 4, value, true, EpdFontFamily::BOLD);
    renderer.drawText(UI_10_FONT_ID, labelX, body.y + 4 + lineHeight, tr(STR_WEATHER_LOW));
    snprintf(value, sizeof(value), "%d°", day.tempMin);
    renderer.drawText(UI_10_FONT_ID, labelX + labelWidth + 10, body.y + 4 + lineHeight, value, true,
                      EpdFontFamily::BOLD);
  }

  char name[40];
  calendartext::listItem(tr(STR_WEATHER_CONDITIONS), static_cast<int>(condition), name, sizeof(name));
  const std::string fitted = renderer.truncatedText(UI_12_FONT_ID, name, right - textX, EpdFontFamily::BOLD);
  const int conditionY = body.y + 66;
  renderer.drawText(UI_12_FONT_ID, textX, conditionY, fitted.c_str(), true, EpdFontFamily::BOLD);

  char feels[40];
  snprintf(feels, sizeof(feels), tr(STR_WEATHER_FEELS_LIKE), static_cast<int>(now.feelsLike));
  renderer.drawText(UI_10_FONT_ID, textX, conditionY + renderer.getLineHeight(UI_12_FONT_ID), feels);
  return body.y + NOW_HEIGHT;
}

int WeatherActivity::drawStats(const Rect& body, const int y) const {
  const weather::Sample& now = *nowSample;
  const int right = body.x + body.width;
  renderer.drawLine(body.x, y, right, y);

  char wind[32];
  char compass[8];
  calendartext::listItem(tr(STR_WEATHER_COMPASS), weather::compassPoint(now.windDir), compass, sizeof(compass));
  snprintf(wind, sizeof(wind), "%d %s %s", static_cast<int>(now.wind), data.imperial ? "mph" : "km/h", compass);

  char humidity[8];
  snprintf(humidity, sizeof(humidity), "%d%%", static_cast<int>(now.humidity));

  char uv[8];
  char band[20];
  calendartext::listItem(tr(STR_WEATHER_UV_BANDS), weather::uvBand(now.uv), band, sizeof(band));
  snprintf(uv, sizeof(uv), "%d", static_cast<int>(now.uv + 0.5f));

  char sun[32] = "-";
  if (today >= 0 && data.days[today].sunrise > 0) {
    char rise[10];
    char set[10];
    formatClock(data.days[today].sunrise, rise, sizeof(rise));
    formatClock(data.days[today].sunset, set, sizeof(set));
    snprintf(sun, sizeof(sun), "%s–%s", rise, set);
  }

  // Cell widths in percent of the body; wind and sun hold the longest values.
  // `note` follows the value in the small font ("4 moderate"): in the value font the word would not fit.
  struct Cell {
    const char* label;
    const char* value;
    const char* note;
    int widthPercent;
  };
  const Cell cells[] = {{tr(STR_WEATHER_WIND), wind, nullptr, 28},
                        {tr(STR_WEATHER_HUMIDITY), humidity, nullptr, 19},
                        {tr(STR_WEATHER_UV), uv, band, 25},
                        {tr(STR_WEATHER_SUN), sun, nullptr, 28}};
  const int labelY = y + SECTION_GAP;
  const int valueY = labelY + renderer.getLineHeight(SMALL_FONT_ID);
  // Puts the small note on the value's baseline.
  const int noteY = valueY + renderer.getFontAscenderSize(UI_10_FONT_ID) - renderer.getFontAscenderSize(SMALL_FONT_ID);
  int offsetPercent = 0;
  for (const Cell& cell : cells) {
    const int cellX = body.x + body.width * offsetPercent / 100;
    // Cells keep a gap before the next one; the last runs to the body's edge.
    const bool last = offsetPercent + cell.widthPercent >= 100;
    const int cellWidth = last ? right - cellX : body.width * cell.widthPercent / 100 - 6;
    renderer.drawText(SMALL_FONT_ID, cellX, labelY, cell.label);
    const std::string fitted = renderer.truncatedText(UI_10_FONT_ID, cell.value, cellWidth, EpdFontFamily::BOLD);
    renderer.drawText(UI_10_FONT_ID, cellX, valueY, fitted.c_str(), true, EpdFontFamily::BOLD);
    if (cell.note) {
      const int valueWidth = renderer.getTextWidth(UI_10_FONT_ID, fitted.c_str(), EpdFontFamily::BOLD) + 6;
      const std::string note = renderer.truncatedText(SMALL_FONT_ID, cell.note, cellWidth - valueWidth);
      renderer.drawText(SMALL_FONT_ID, cellX + valueWidth, noteY, note.c_str());
    }
    offsetPercent += cell.widthPercent;
  }

  const int bottom = y + SECTION_GAP + STATS_HEIGHT + SECTION_GAP;
  renderer.drawLine(body.x, bottom, right, bottom);
  return bottom;
}

void WeatherActivity::drawHourly(const Rect& body, const int y) const {
  const int right = body.x + body.width;
  const int bottom = body.y + body.height;

  // Column titles.
  char windTitle[32];
  snprintf(windTitle, sizeof(windTitle), "%s (%s)", tr(STR_WEATHER_WIND), data.imperial ? "mph" : "km/h");
  const int titleY = y + 4;
  renderer.drawText(SMALL_FONT_ID, body.x, titleY, tr(STR_WEATHER_HOUR));
  renderer.drawText(SMALL_FONT_ID,
                    body.x + HOUR_TEMP_RIGHT - renderer.getTextWidth(SMALL_FONT_ID, tr(STR_WEATHER_TEMP)), titleY,
                    tr(STR_WEATHER_TEMP));
  renderer.drawText(SMALL_FONT_ID, body.x + HOUR_BAR_X, titleY, tr(STR_WEATHER_RAIN));
  renderer.drawText(SMALL_FONT_ID, right - renderer.getTextWidth(SMALL_FONT_ID, windTitle), titleY, windTitle);

  const int rowsTop = y + 4 + TABLE_HEADER_HEIGHT;
  const int rowCount = std::min(HOURLY_ROWS, static_cast<int>(data.hourCount) - firstHour);
  if (rowCount <= 0) return;
  const int rowHeight = std::min(HOUR_ROW_MAX, (bottom - rowsTop) / HOURLY_ROWS);
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  const int smallLineHeight = renderer.getLineHeight(SMALL_FONT_ID);

  for (int i = 0; i < rowCount; ++i) {
    // The first row is the hour in progress; it repeats the reading shown above.
    const weather::Sample& hour = i == 0 ? *nowSample : data.hours[firstHour + i];
    const int rowY = rowsTop + i * rowHeight;
    const int textY = rowY + (rowHeight - lineHeight) / 2;

    char label[24];
    if (i == 0) {
      snprintf(label, sizeof(label), "%s", tr(STR_WEATHER_NOW));
    } else {
      formatClock(hour.time, label, sizeof(label));
    }
    renderer.drawText(UI_10_FONT_ID, body.x, textY, label, true, i == 0 ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR);

    weathericons::draw(renderer, weather::iconFor(weather::conditionFromCode(hour.code), hour.isDay),
                       body.x + HOUR_ICON_X, rowY + (rowHeight - HOUR_ICON_SIZE) / 2, HOUR_ICON_SIZE);

    char temp[8];
    snprintf(temp, sizeof(temp), "%d°", static_cast<int>(hour.temp));
    renderer.drawText(UI_10_FONT_ID,
                      body.x + HOUR_TEMP_RIGHT - renderer.getTextWidth(UI_10_FONT_ID, temp, EpdFontFamily::BOLD), textY,
                      temp, true, EpdFontFamily::BOLD);

    // Rain chance: a gray track with the chance filled in, so wet hours stand out.
    const int barY = rowY + (rowHeight - BAR_HEIGHT) / 2;
    renderer.fillRectDither(body.x + HOUR_BAR_X, barY, HOUR_BAR_WIDTH, BAR_HEIGHT, Color::LightGray);
    renderer.fillRect(body.x + HOUR_BAR_X, barY, HOUR_BAR_WIDTH * hour.rainChance / 100, BAR_HEIGHT);

    char chance[8];
    snprintf(chance, sizeof(chance), "%d%%", static_cast<int>(hour.rainChance));
    renderer.drawText(UI_10_FONT_ID, body.x + HOUR_PERCENT_RIGHT - renderer.getTextWidth(UI_10_FONT_ID, chance), textY,
                      chance);
    if (hasPrecip(hour.precip)) {
      char amount[16];
      formatPrecip(hour.precip, amount, sizeof(amount));
      renderer.drawText(SMALL_FONT_ID, body.x + HOUR_AMOUNT_X, rowY + (rowHeight - smallLineHeight) / 2, amount);
    }

    char wind[20];
    char compass[8];
    calendartext::listItem(tr(STR_WEATHER_COMPASS), weather::compassPoint(hour.windDir), compass, sizeof(compass));
    snprintf(wind, sizeof(wind), "%d %s", static_cast<int>(hour.wind), compass);
    renderer.drawText(UI_10_FONT_ID, right - renderer.getTextWidth(UI_10_FONT_ID, wind), textY, wind);
  }
}

void WeatherActivity::drawDaily(const Rect& body, const int y) const {
  const int right = body.x + body.width;
  const int bottom = body.y + body.height;
  const int firstDay = today < 0 ? 0 : today;
  const int rowCount = static_cast<int>(data.dayCount) - firstDay;
  if (rowCount <= 0) return;

  // Column titles.
  const int titleY = y + 4;
  renderer.drawText(SMALL_FONT_ID, body.x + DAY_LOW_RIGHT - renderer.getTextWidth(SMALL_FONT_ID, tr(STR_WEATHER_LOW)),
                    titleY, tr(STR_WEATHER_LOW));
  renderer.drawText(SMALL_FONT_ID, body.x + DAY_HIGH_X, titleY, tr(STR_WEATHER_HIGH));
  renderer.drawText(SMALL_FONT_ID, right - renderer.getTextWidth(SMALL_FONT_ID, tr(STR_WEATHER_RAIN)), titleY,
                    tr(STR_WEATHER_RAIN));

  // Every bar shares one scale, so warm and cold days compare by position.
  int weekMin = data.days[firstDay].tempMin;
  int weekMax = data.days[firstDay].tempMax;
  for (int i = firstDay; i < data.dayCount; ++i) {
    weekMin = std::min<int>(weekMin, data.days[i].tempMin);
    weekMax = std::max<int>(weekMax, data.days[i].tempMax);
  }
  const int weekSpan = std::max(1, weekMax - weekMin);

  const int rowsTop = y + 4 + TABLE_HEADER_HEIGHT;
  const int rowHeight = std::min(DAY_ROW_MAX, (bottom - rowsTop) / weather::MAX_DAYS);
  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  const int smallLineHeight = renderer.getLineHeight(SMALL_FONT_ID);

  for (int i = 0; i < rowCount; ++i) {
    const weather::Day& day = data.days[firstDay + i];
    const int rowY = rowsTop + i * rowHeight;
    const int textY = rowY + (rowHeight - lineHeight) / 2;

    char label[24];
    if (i == 0 && today >= 0) {
      snprintf(label, sizeof(label), "%s", tr(STR_CALENDAR_TODAY));
    } else {
      // Noon keeps the weekday right on days when the clock changes.
      calendartext::shortWeekday(weather::localDay(day.time + weather::SECONDS_PER_DAY / 2, data.utcOffset), label,
                                 sizeof(label));
    }
    renderer.drawText(UI_10_FONT_ID, body.x, textY, label, true, i == 0 ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR);

    weathericons::draw(renderer, weather::iconFor(weather::conditionFromCode(day.code), true), body.x + DAY_ICON_X,
                       rowY + (rowHeight - DAY_ICON_SIZE) / 2, DAY_ICON_SIZE);

    char low[8];
    snprintf(low, sizeof(low), "%d°", static_cast<int>(day.tempMin));
    renderer.drawText(UI_10_FONT_ID, body.x + DAY_LOW_RIGHT - renderer.getTextWidth(UI_10_FONT_ID, low), textY, low);

    const int barY = rowY + (rowHeight - BAR_HEIGHT) / 2;
    const int from = DAY_BAR_WIDTH * (day.tempMin - weekMin) / weekSpan;
    const int to = DAY_BAR_WIDTH * (day.tempMax - weekMin) / weekSpan;
    renderer.fillRectDither(body.x + DAY_BAR_X, barY, DAY_BAR_WIDTH, BAR_HEIGHT, Color::LightGray);
    renderer.fillRect(body.x + DAY_BAR_X + from, barY, std::max(BAR_HEIGHT, to - from), BAR_HEIGHT);

    char high[8];
    snprintf(high, sizeof(high), "%d°", static_cast<int>(day.tempMax));
    renderer.drawText(UI_10_FONT_ID, body.x + DAY_HIGH_X, textY, high, true, EpdFontFamily::BOLD);

    char chance[8];
    snprintf(chance, sizeof(chance), "%d%%", static_cast<int>(day.rainChance));
    const bool wet = hasPrecip(day.precipSum);
    const int chanceY = wet ? rowY + (rowHeight - lineHeight - smallLineHeight) / 2 : textY;
    renderer.drawText(UI_10_FONT_ID, right - renderer.getTextWidth(UI_10_FONT_ID, chance), chanceY, chance);
    if (wet) {
      char amount[16];
      formatPrecip(day.precipSum, amount, sizeof(amount));
      renderer.drawText(SMALL_FONT_ID, right - renderer.getTextWidth(SMALL_FONT_ID, amount), chanceY + lineHeight - 2,
                        amount);
    }
  }
}

void WeatherActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pageWidth = renderer.getScreenWidth();
  const Rect body = bodyRect();
  const Rect subHeader{0, metrics.topPadding + metrics.headerHeight, pageWidth, metrics.tabBarHeight};

  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, tr(STR_WEATHER));

  const WeatherPlace* place = WEATHER_CONFIG.getActive();
  char updated[64];
  updatedLabel(updated, sizeof(updated));
  GUI.drawSubHeader(renderer, subHeader, place ? place->name.c_str() : "", updated[0] ? updated : nullptr);

  switch (dataState) {
    case DataState::NO_PLACE:
      renderMessage(body, tr(STR_WEATHER_NO_PLACE), tr(STR_WEATHER_NO_PLACE_HINT));
      break;
    case DataState::MISSING:
      renderMessage(body, tr(STR_WEATHER_NO_DATA), tr(STR_WEATHER_NO_DATA_HINT));
      break;
    case DataState::UNREADABLE:
      renderMessage(body, tr(STR_WEATHER_BAD_DATA), tr(STR_WEATHER_NO_DATA_HINT));
      break;
    case DataState::OUTDATED:
      renderMessage(body, tr(STR_WEATHER_OLD_DATA), tr(STR_WEATHER_NO_DATA_HINT));
      break;
    case DataState::READY: {
      const int statsTop = drawNow(body) + SECTION_GAP;
      const int tableTop = drawStats(body, statsTop);
      if (view == View::HOURLY) {
        drawHourly(body, tableTop);
      } else {
        drawDaily(body, tableTop);
      }
      break;
    }
  }

  const char* otherView =
      dataState == DataState::READY ? viewName(view == View::HOURLY ? View::DAILY : View::HOURLY) : "";
  const auto labels =
      mappedInput.mapLabels(tr(STR_HOME), place ? tr(STR_CALENDAR_SYNC_NOW) : "", otherView, nextPlaceName());
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  renderer.displayBuffer(cleanNextRefresh ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  cleanNextRefresh = false;
}
