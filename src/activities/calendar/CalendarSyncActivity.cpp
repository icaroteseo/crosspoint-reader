#include "CalendarSyncActivity.h"

#include <CalendarData.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <WiFi.h>

#include <cstdio>
#include <string>

#include "CalendarAccountStore.h"
#include "MappedInputManager.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/HttpDownloader.h"

namespace {

constexpr char DOWNLOAD_PATH[] = "/.crosspoint/calendar/sync.tmp";
constexpr size_t MAX_SNAPSHOT_BYTES = 512 * 1024;

}  // namespace

void CalendarSyncActivity::onEnter() {
  Activity::onEnter();
  httpStatus = 0;

  if (!CALENDAR_ACCOUNTS.getActive()) {
    state = State::NO_ACCOUNT;
    requestUpdate();
    return;
  }
  state = State::SYNCING;
  if (WiFi.status() == WL_CONNECTED) {
    requestUpdate();
    return;
  }

  startedWifi = true;
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) {
                           if (result.isCancelled) finish();
                         });
}

void CalendarSyncActivity::onExit() {
  Activity::onExit();
  // Only tear down a connection this screen brought up.
  if (startedWifi && WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  }
}

void CalendarSyncActivity::fail(const State reason) {
  Storage.remove(DOWNLOAD_PATH);
  RenderLock lock(*this);
  state = reason;
}

void CalendarSyncActivity::runSync() {
  if (WiFi.status() != WL_CONNECTED) {
    fail(State::NO_WIFI);
    return;
  }
  if (ESP.getFreeHeap() < HttpDownloader::MIN_TLS_FREE_HEAP ||
      ESP.getMaxAllocHeap() < HttpDownloader::MIN_TLS_MAX_ALLOC) {
    LOG_ERR("CAL", "Low heap for sync (%u free, %u max block)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    fail(State::LOW_MEMORY);
    return;
  }

  const size_t accountIndex = CALENDAR_ACCOUNTS.getActiveIndex();
  // Copied: the store may reload while the download blocks. Never log the URL; it holds the key.
  const std::string url = CALENDAR_ACCOUNTS.getActive()->url;
  if (!Storage.ensureDirectoryExists(CalendarAccountStore::DIRECTORY)) {
    LOG_ERR("CAL", "Could not create %s", CalendarAccountStore::DIRECTORY);
    fail(State::DOWNLOAD_FAILED);
    return;
  }

  const HttpDownloader::DownloadError result = HttpDownloader::downloadToFile(url, DOWNLOAD_PATH);
  if (result != HttpDownloader::OK) {
    httpStatus = HttpDownloader::lastStatus();
    LOG_ERR("CAL", "Sync download failed (%d), HTTP %d", static_cast<int>(result), httpStatus);
    fail(State::DOWNLOAD_FAILED);
    return;
  }

  // Validate before replacing the cache: a sign-in page or an error reply must not erase good data.
  std::string json;
  calendar::CalendarData parsed;
  calendar::ParseResult parseResult = calendar::ParseResult::INVALID_JSON;
  if (Storage.readFileToString("CAL", DOWNLOAD_PATH, MAX_SNAPSHOT_BYTES, json)) {
    parseResult = calendar::parseCalendarJson(json.c_str(), json.size(), parsed);
  }
  if (parseResult != calendar::ParseResult::OK) {
    LOG_ERR("CAL", "Sync reply rejected (%d), %u bytes", static_cast<int>(parseResult),
            static_cast<unsigned>(json.size()));
    fail(parseResult == calendar::ParseResult::SERVER_ERROR ? State::BAD_KEY : State::BAD_REPLY);
    return;
  }

  const std::string cachePath = CalendarAccountStore::cachePath(accountIndex);
  if (!Storage.replaceFile(DOWNLOAD_PATH, cachePath.c_str())) {
    LOG_ERR("CAL", "Could not store %s", cachePath.c_str());
    fail(State::DOWNLOAD_FAILED);
    return;
  }
  LOG_INF("CAL", "Synced %u events", static_cast<unsigned>(parsed.events.size()));
  finish();
}

void CalendarSyncActivity::loop() {
  if (state == State::SYNCING) {
    // Paint "Syncing..." first; the download below blocks this task.
    requestUpdateAndWait();
    runSync();
    requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finish();
  }
}

void CalendarSyncActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect content = UITheme::getContentArea(renderer);
  const Rect bounds{content.x + metrics.contentSidePadding, content.y + content.height / 2 - 60,
                    content.width - 2 * metrics.contentSidePadding, 60};
  const Rect hintBounds{bounds.x, bounds.y + bounds.height + 10, bounds.width, 90};

  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight},
                 tr(STR_CALENDAR));

  const char* title = tr(STR_SYNC_FAILED_MSG);
  const char* hint = nullptr;
  char statusLine[48];
  switch (state) {
    case State::SYNCING:
      title = tr(STR_CALENDAR_SYNCING);
      break;
    case State::NO_ACCOUNT:
      title = tr(STR_CALENDAR_NO_ACCOUNT);
      hint = tr(STR_CALENDAR_NO_ACCOUNT_HINT);
      break;
    case State::NO_WIFI:
      hint = tr(STR_CLOCK_SYNC_NO_WIFI);
      break;
    case State::LOW_MEMORY:
      hint = tr(STR_MEMORY_ERROR);
      break;
    case State::DOWNLOAD_FAILED:
      if (httpStatus > 0) {
        snprintf(statusLine, sizeof(statusLine), "HTTP %d", httpStatus);
        hint = statusLine;
      } else {
        hint = tr(STR_DOWNLOAD_FAILED);
      }
      break;
    case State::BAD_REPLY:
      hint = tr(STR_CALENDAR_SYNC_BAD_REPLY);
      break;
    case State::BAD_KEY:
      hint = tr(STR_CALENDAR_SYNC_BAD_KEY);
      break;
  }
  UITheme::drawCenteredWrappedText(renderer, bounds, UI_12_FONT_ID, title, 2, true, EpdFontFamily::BOLD);
  if (hint) UITheme::drawCenteredWrappedText(renderer, hintBounds, UI_10_FONT_ID, hint, 3);

  if (state != State::SYNCING) {
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  }
  renderer.displayBuffer();
}
