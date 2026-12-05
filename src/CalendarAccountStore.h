#pragma once
#include <ArduinoJson.h>
#include <PersistableStore.h>

#include <string>
#include <vector>

struct CalendarAccount {
  std::string name;
  // Apps Script web-app URL including its ?k= key; it grants read access to the
  // account's events, so it must never be logged.
  std::string url;
};

// Google Calendar accounts shown by CalendarActivity, one active at a time.
// Stored as plain JSON so the file can be edited on a computer:
//   {"active": 0, "accounts": [{"name": "Personal", "url": "https://script.google.com/..."}]}
class CalendarAccountStore : public PersistableStore<CalendarAccountStore> {
  std::vector<CalendarAccount> accounts;
  size_t active = 0;

  CalendarAccountStore() = default;
  friend class PersistableStore<CalendarAccountStore>;

 public:
  static constexpr size_t MAX_ACCOUNTS = 6;
  static constexpr char DIRECTORY[] = "/.crosspoint/calendar";

  static const char* getFilePath() { return "/.crosspoint/calendar/accounts.json"; }
  void toJson(JsonDocument& doc) const;
  bool fromJson(JsonVariantConst doc);

  const std::vector<CalendarAccount>& getAccounts() const { return accounts; }
  size_t getActiveIndex() const { return active; }
  // nullptr when no account is configured.
  const CalendarAccount* getActive() const { return active < accounts.size() ? &accounts[active] : nullptr; }
  bool setActive(size_t index);

  // Each account keeps its own snapshot so switching back needs no sync.
  static std::string cachePath(size_t index);
};

#define CALENDAR_ACCOUNTS CalendarAccountStore::getInstance()
