#include "WeatherSyncActivity.h"

#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <WeatherData.h>
#include <WiFi.h>

#include <cstdio>
#include <string>

#include "MappedInputManager.h"
#include "WeatherCache.h"
#include "WeatherConfigStore.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/HttpDownloader.h"

namespace {

constexpr char DOWNLOAD_PATH[] = "/.crosspoint/weather/sync.tmp";

}  // namespace

void WeatherSyncActivity::onEnter() {
  Activity::onEnter();
  httpStatus = 0;

  if (!WEATHER_CONFIG.getActive()) {
    state = State::NO_PLACE;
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

void WeatherSyncActivity::onExit() {
  Activity::onExit();
  // Only tear down a connection this screen brought up.
  if (startedWifi && WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  }
}

void WeatherSyncActivity::fail(const State reason) {
  Storage.remove(DOWNLOAD_PATH);
  RenderLock lock(*this);
  state = reason;
}

void WeatherSyncActivity::runSync() {
  if (WiFi.status() != WL_CONNECTED) {
    fail(State::NO_WIFI);
    return;
  }
  if (ESP.getFreeHeap() < HttpDownloader::MIN_TLS_FREE_HEAP ||
      ESP.getMaxAllocHeap() < HttpDownloader::MIN_TLS_MAX_ALLOC) {
    LOG_ERR("WX", "Low heap for sync (%u free, %u max block)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    fail(State::LOW_MEMORY);
    return;
  }

  const size_t placeIndex = WEATHER_CONFIG.getActiveIndex();
  const WeatherPlace* place = WEATHER_CONFIG.getActive();
  char url[weather::FORECAST_URL_SIZE];
  if (!place || !weather::buildForecastUrl(static_cast<float>(place->latitude), static_cast<float>(place->longitude),
                                           WEATHER_CONFIG.useImperial(), url, sizeof(url))) {
    fail(State::NO_PLACE);
    return;
  }
  if (!Storage.ensureDirectoryExists(WeatherConfigStore::DIRECTORY)) {
    LOG_ERR("WX", "Could not create %s", WeatherConfigStore::DIRECTORY);
    fail(State::DOWNLOAD_FAILED);
    return;
  }

  const HttpDownloader::DownloadError result = HttpDownloader::downloadToFile(url, DOWNLOAD_PATH);
  if (result != HttpDownloader::OK) {
    httpStatus = HttpDownloader::lastStatus();
    LOG_ERR("WX", "Sync download failed (%d), HTTP %d", static_cast<int>(result), httpStatus);
    fail(State::DOWNLOAD_FAILED);
    return;
  }

  // Validate before replacing the cache: a captive-portal page or an error reply must not erase a good forecast.
  // The parsed forecast is about 2.5 KB; heap keeps it off this task's stack.
  auto parsed = makeUniqueNoThrow<weather::WeatherData>();
  if (!parsed) {
    fail(State::LOW_MEMORY);
    return;
  }
  if (!weathercache::readFile(DOWNLOAD_PATH, *parsed)) {
    fail(State::BAD_REPLY);
    return;
  }

  const std::string cachePath = WeatherConfigStore::cachePath(placeIndex);
  if (!Storage.replaceFile(DOWNLOAD_PATH, cachePath.c_str())) {
    LOG_ERR("WX", "Could not store %s", cachePath.c_str());
    fail(State::DOWNLOAD_FAILED);
    return;
  }
  LOG_INF("WX", "Synced %u hours, %u days", static_cast<unsigned>(parsed->hourCount),
          static_cast<unsigned>(parsed->dayCount));
  finish();
}

void WeatherSyncActivity::loop() {
  if (state == State::SYNCING) {
    // Paint "Getting the forecast..." first; the download below blocks this task.
    requestUpdateAndWait();
    runSync();
    requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finish();
  }
}

void WeatherSyncActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect content = UITheme::getContentArea(renderer);
  const Rect bounds{content.x + metrics.contentSidePadding, content.y + content.height / 2 - 60,
                    content.width - 2 * metrics.contentSidePadding, 60};
  const Rect hintBounds{bounds.x, bounds.y + bounds.height + 10, bounds.width, 90};

  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight},
                 tr(STR_WEATHER));

  const char* title = tr(STR_SYNC_FAILED_MSG);
  const char* hint = nullptr;
  char statusLine[48];
  switch (state) {
    case State::SYNCING:
      title = tr(STR_WEATHER_SYNCING);
      break;
    case State::NO_PLACE:
      title = tr(STR_WEATHER_NO_PLACE);
      hint = tr(STR_WEATHER_NO_PLACE_HINT);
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
      hint = tr(STR_WEATHER_SYNC_BAD_REPLY);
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
