#include "CalendarAccountStore.h"

#include <Logging.h>

#include <algorithm>
#include <cstdio>

void CalendarAccountStore::toJson(JsonDocument& doc) const {
  doc["active"] = active;
  JsonArray list = doc["accounts"].to<JsonArray>();
  for (const CalendarAccount& account : accounts) {
    JsonObject item = list.add<JsonObject>();
    item["name"] = account.name;
    item["url"] = account.url;
  }
}

bool CalendarAccountStore::fromJson(JsonVariantConst doc) {
  accounts.clear();
  const JsonArrayConst list = doc["accounts"].as<JsonArrayConst>();
  accounts.reserve(std::min(list.size(), MAX_ACCOUNTS));
  for (const JsonObjectConst item : list) {
    if (accounts.size() >= MAX_ACCOUNTS) break;
    CalendarAccount account;
    account.name = item["name"] | "";
    account.url = item["url"] | "";
    // A hand-edited file may hold an entry without a URL; it could never sync.
    if (account.url.empty()) continue;
    if (account.name.empty()) account.name = "Calendar";
    accounts.push_back(std::move(account));
  }
  active = doc["active"] | 0U;
  if (active >= accounts.size()) active = 0;
  LOG_DBG("CAL", "Loaded %zu calendar accounts", accounts.size());
  return true;
}

bool CalendarAccountStore::setActive(const size_t index) {
  if (index >= accounts.size()) return false;
  active = index;
  return saveToFile();
}

std::string CalendarAccountStore::cachePath(const size_t index) {
  char path[48];
  snprintf(path, sizeof(path), "%s/cache_%u.json", DIRECTORY, static_cast<unsigned>(index));
  return path;
}
