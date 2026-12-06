#pragma once
#include <ArduinoJson.h>
#include <PersistableStore.h>
#include <TodoData.h>

#include <string>
#include <vector>

struct TodoUser {
  std::string name;
  // Apps Script web-app URL including its ?k= key; it can read the user's
  // tasks and mark them completed, so it must never be logged.
  std::string url;
};

// People whose Google Tasks the To-do screen shows, one active at a time.
// Stored as plain JSON so the file can be edited on a computer:
//   {"active": 0, "users": [{"name": "Ana", "url": "https://script.google.com/..."}]}
class TodoUserStore : public PersistableStore<TodoUserStore> {
  std::vector<TodoUser> users;
  size_t active = 0;

  TodoUserStore() = default;
  friend class PersistableStore<TodoUserStore>;

 public:
  static constexpr size_t MAX_USERS = 6;
  static constexpr char DIRECTORY[] = "/.crosspoint/todo";

  static const char* getFilePath() { return "/.crosspoint/todo/users.json"; }
  void toJson(JsonDocument& doc) const;
  bool fromJson(JsonVariantConst doc);

  const std::vector<TodoUser>& getUsers() const { return users; }
  size_t getActiveIndex() const { return active; }
  // nullptr when no user is configured.
  const TodoUser* getActive() const { return active < users.size() ? &users[active] : nullptr; }
  bool setActive(size_t index);

  // Each user keeps their own snapshot so switching back needs no sync.
  static std::string cachePath(size_t index);
  // Check-offs made on the device and not yet sent, per user.
  static std::string pendingPath(size_t index);
  // A missing or unreadable file yields an empty set.
  static void loadPending(size_t index, todo::PendingSet& out);
  static bool savePending(size_t index, const todo::PendingSet& pending);
};

#define TODO_USERS TodoUserStore::getInstance()
