#include "TodoUserStore.h"

#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cstdio>

namespace {

constexpr size_t MAX_PENDING_BYTES = 64 * 1024;

std::string indexedPath(const char* prefix, const size_t index) {
  char path[48];
  snprintf(path, sizeof(path), "%s/%s_%u.json", TodoUserStore::DIRECTORY, prefix, static_cast<unsigned>(index));
  return path;
}

}  // namespace

void TodoUserStore::toJson(JsonDocument& doc) const {
  doc["active"] = active;
  JsonArray list = doc["users"].to<JsonArray>();
  for (const TodoUser& user : users) {
    JsonObject item = list.add<JsonObject>();
    item["name"] = user.name;
    item["url"] = user.url;
  }
}

bool TodoUserStore::fromJson(JsonVariantConst doc) {
  users.clear();
  const JsonArrayConst list = doc["users"].as<JsonArrayConst>();
  users.reserve(std::min(list.size(), MAX_USERS));
  for (const JsonObjectConst item : list) {
    if (users.size() >= MAX_USERS) break;
    TodoUser user;
    user.name = item["name"] | "";
    user.url = item["url"] | "";
    // A hand-edited file may hold an entry without a URL; it could never sync.
    if (user.url.empty()) continue;
    if (user.name.empty()) user.name = "User";
    users.push_back(std::move(user));
  }
  active = doc["active"] | 0U;
  if (active >= users.size()) active = 0;
  LOG_DBG("TODO", "Loaded %zu to-do users", users.size());
  return true;
}

bool TodoUserStore::setActive(const size_t index) {
  if (index >= users.size()) return false;
  active = index;
  return saveToFile();
}

std::string TodoUserStore::cachePath(const size_t index) { return indexedPath("cache", index); }

std::string TodoUserStore::pendingPath(const size_t index) { return indexedPath("pending", index); }

void TodoUserStore::loadPending(const size_t index, todo::PendingSet& out) {
  out.clear();
  const std::string path = pendingPath(index);
  if (!Storage.exists(path.c_str())) return;
  std::string json;
  if (!Storage.readFileToString("TODO", path, MAX_PENDING_BYTES, json) || !out.parse(json.c_str(), json.size())) {
    LOG_ERR("TODO", "Could not read %s", path.c_str());
  }
}

bool TodoUserStore::savePending(const size_t index, const todo::PendingSet& pending) {
  const std::string path = pendingPath(index);
  if (pending.empty()) {
    return !Storage.exists(path.c_str()) || Storage.remove(path.c_str());
  }
  if (!Storage.ensureDirectoryExists(DIRECTORY)) return false;
  // Written beside the target and moved over it, so a power cut keeps the old set.
  const std::string tmpPath = path + ".tmp";
  if (!Storage.writeFile(tmpPath.c_str(), String(pending.serialize().c_str()))) return false;
  return Storage.replaceFile(tmpPath.c_str(), path.c_str());
}
