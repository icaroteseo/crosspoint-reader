#include "TodoSyncActivity.h"

#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <TodoData.h>
#include <WiFi.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "MappedInputManager.h"
#include "TodoUserStore.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/HttpDownloader.h"

namespace {

constexpr char DOWNLOAD_PATH[] = "/.crosspoint/todo/sync.tmp";
constexpr size_t MAX_SNAPSHOT_BYTES = 512 * 1024;
// Check-offs travel in the URL; ten keep it near 1 KB.
constexpr size_t CHECK_OFFS_PER_REQUEST = 10;

}  // namespace

void TodoSyncActivity::onEnter() {
  Activity::onEnter();
  httpStatus = 0;

  if (!TODO_USERS.getActive()) {
    state = State::NO_USER;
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

void TodoSyncActivity::onExit() {
  Activity::onExit();
  // Only tear down a connection this screen brought up.
  if (startedWifi && WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  }
}

void TodoSyncActivity::fail(const State reason) {
  Storage.remove(DOWNLOAD_PATH);
  RenderLock lock(*this);
  state = reason;
}

void TodoSyncActivity::runSync() {
  if (WiFi.status() != WL_CONNECTED) {
    fail(State::NO_WIFI);
    return;
  }

  const size_t userIndex = TODO_USERS.getActiveIndex();
  // Copied: the store may reload while a download blocks. Never log the URL; it holds the key.
  const std::string baseUrl = TODO_USERS.getActive()->url;
  if (!Storage.ensureDirectoryExists(TodoUserStore::DIRECTORY)) {
    LOG_ERR("TODO", "Could not create %s", TodoUserStore::DIRECTORY);
    fail(State::DOWNLOAD_FAILED);
    return;
  }

  todo::PendingSet pending;
  TodoUserStore::loadPending(userIndex, pending);
  const std::string cachePath = TodoUserStore::cachePath(userIndex);

  // One request per batch of check-offs, and at least one to fetch the list.
  // Every pass shrinks `pending`, so the loop ends.
  while (true) {
    if (ESP.getFreeHeap() < HttpDownloader::MIN_TLS_FREE_HEAP ||
        ESP.getMaxAllocHeap() < HttpDownloader::MIN_TLS_MAX_ALLOC) {
      LOG_ERR("TODO", "Low heap for sync (%u free, %u max block)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
      fail(State::LOW_MEMORY);
      return;
    }

    const size_t batchSize = std::min(pending.size(), CHECK_OFFS_PER_REQUEST);
    const std::vector<todo::PendingItem> batch(pending.items().begin(), pending.items().begin() + batchSize);
    const std::string url = todo::buildSyncUrl(baseUrl, batch, 0, batch.size());

    const HttpDownloader::DownloadError result = HttpDownloader::downloadToFile(url, DOWNLOAD_PATH);
    if (result != HttpDownloader::OK) {
      httpStatus = HttpDownloader::lastStatus();
      LOG_ERR("TODO", "Sync download failed (%d), HTTP %d", static_cast<int>(result), httpStatus);
      fail(State::DOWNLOAD_FAILED);
      return;
    }

    // Validate before replacing the cache: a sign-in page or an error reply must not erase good data.
    std::string json;
    todo::TodoData parsed;
    todo::ParseResult parseResult = todo::ParseResult::INVALID_JSON;
    if (Storage.readFileToString("TODO", DOWNLOAD_PATH, MAX_SNAPSHOT_BYTES, json)) {
      parseResult = todo::parseTodoJson(json.c_str(), json.size(), parsed);
    }
    if (parseResult != todo::ParseResult::OK) {
      LOG_ERR("TODO", "Sync reply rejected (%d), %u bytes", static_cast<int>(parseResult),
              static_cast<unsigned>(json.size()));
      fail(parseResult == todo::ParseResult::SERVER_ERROR ? State::SERVER_ERROR : State::BAD_REPLY);
      return;
    }

    if (!Storage.replaceFile(DOWNLOAD_PATH, cachePath.c_str())) {
      LOG_ERR("TODO", "Could not store %s", cachePath.c_str());
      fail(State::DOWNLOAD_FAILED);
      return;
    }
    LOG_INF("TODO", "Synced %u tasks, sent %u check-offs", static_cast<unsigned>(parsed.taskCount()),
            static_cast<unsigned>(batch.size()));

    if (batch.empty()) break;
    pending.remove(batch);
    if (!TodoUserStore::savePending(userIndex, pending)) {
      // The server already has them; resending later is harmless.
      LOG_ERR("TODO", "Could not update pending check-offs");
    }
    if (pending.empty()) break;
  }
  finish();
}

void TodoSyncActivity::loop() {
  if (state == State::SYNCING) {
    // Paint "Syncing..." first; the downloads below block this task.
    requestUpdateAndWait();
    runSync();
    requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finish();
  }
}

void TodoSyncActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect content = UITheme::getContentArea(renderer);
  const Rect bounds{content.x + metrics.contentSidePadding, content.y + content.height / 2 - 60,
                    content.width - 2 * metrics.contentSidePadding, 60};
  const Rect hintBounds{bounds.x, bounds.y + bounds.height + 10, bounds.width, 90};

  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight}, tr(STR_TODO));

  const char* title = tr(STR_SYNC_FAILED_MSG);
  const char* hint = nullptr;
  char statusLine[48];
  switch (state) {
    case State::SYNCING:
      title = tr(STR_TODO_SYNCING);
      break;
    case State::NO_USER:
      title = tr(STR_TODO_NO_USER);
      hint = tr(STR_TODO_NO_USER_HINT);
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
      hint = tr(STR_TODO_SYNC_BAD_REPLY);
      break;
    case State::SERVER_ERROR:
      hint = tr(STR_TODO_SYNC_SERVER_ERROR);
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
