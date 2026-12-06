#include "TodoData.h"

#include <ArduinoJson.h>
#include <CalendarDate.h>

#include <algorithm>

namespace todo {

namespace {

constexpr int FORMAT_VERSION = 1;
// Row indices are uint16_t; real accounts stay far below these.
constexpr size_t MAX_LISTS = 100;
constexpr size_t MAX_TASKS_PER_LIST = 2000;
constexpr size_t MAX_PENDING = 500;

bool readTask(JsonObjectConst source, Task& task) {
  task.id = source["id"] | "";
  if (task.id.empty()) return false;
  task.title = source["t"] | "";
  task.notes = source["n"] | "";
  task.parent = source["p"] | "";
  int16_t unusedMinute = 0;
  if (!calendar::parseLocalDateTime(source["d"] | static_cast<const char*>(nullptr), task.dueDay, unusedMinute)) {
    task.dueDay = NO_DUE;
  }
  return true;
}

// Puts each subtask right after its parent. A task whose parent is missing, or
// is itself a subtask, becomes top-level so it can never be lost from the list.
void groupSubtasks(std::vector<Task>& tasks) {
  const auto isTopLevelId = [&tasks](const std::string& id) {
    for (const Task& task : tasks) {
      if (task.id == id) return task.parent.empty();
    }
    return false;
  };
  bool anySubtask = false;
  for (Task& task : tasks) {
    if (task.parent.empty()) continue;
    if (task.parent == task.id || !isTopLevelId(task.parent)) {
      task.parent.clear();
    } else {
      anySubtask = true;
    }
  }
  if (!anySubtask) return;

  // Decided up front: moving a task out below empties the strings it is judged by.
  std::vector<bool> isSubtask(tasks.size());
  for (size_t i = 0; i < tasks.size(); ++i) isSubtask[i] = !tasks[i].parent.empty();

  std::vector<Task> ordered;
  ordered.reserve(tasks.size());
  for (size_t i = 0; i < tasks.size(); ++i) {
    if (isSubtask[i]) continue;
    const std::string parentId = tasks[i].id;
    ordered.push_back(std::move(tasks[i]));
    for (size_t c = 0; c < tasks.size(); ++c) {
      if (isSubtask[c] && tasks[c].parent == parentId) ordered.push_back(std::move(tasks[c]));
    }
  }
  tasks = std::move(ordered);
}

void appendEncoded(std::string& out, const std::string& text) {
  static constexpr char HEX_DIGITS[] = "0123456789ABCDEF";
  for (const char raw : text) {
    const auto c = static_cast<unsigned char>(raw);
    const bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
                            c == '_' || c == '.' || c == '~';
    if (unreserved) {
      out.push_back(raw);
    } else {
      out.push_back('%');
      out.push_back(HEX_DIGITS[c >> 4]);
      out.push_back(HEX_DIGITS[c & 0x0F]);
    }
  }
}

}  // namespace

void TodoData::clear() {
  generated = 0;
  tz.clear();
  lists.clear();
}

size_t TodoData::taskCount() const {
  size_t count = 0;
  for (const TaskList& list : lists) count += list.tasks.size();
  return count;
}

ParseResult parseTodoJson(const char* json, const size_t length, TodoData& out) {
  out.clear();
  if (!json || length == 0) return ParseResult::INVALID_JSON;

  JsonDocument doc;
  const DeserializationError error = deserializeJson(doc, json, length);
  if (error == DeserializationError::NoMemory) return ParseResult::OUT_OF_MEMORY;
  if (error || !doc.is<JsonObjectConst>()) return ParseResult::INVALID_JSON;

  if ((doc["v"] | 0) != FORMAT_VERSION) return ParseResult::WRONG_VERSION;
  if (!doc["error"].isNull()) return ParseResult::SERVER_ERROR;
  // A script that predates task support answers with calendar events instead.
  if (!doc["lists"].is<JsonArrayConst>()) return ParseResult::INVALID_JSON;

  out.generated = doc["gen"] | static_cast<int64_t>(0);
  out.tz = doc["tz"] | "";

  const JsonArrayConst lists = doc["lists"];
  out.lists.reserve(std::min(lists.size(), MAX_LISTS));
  for (const JsonObjectConst source : lists) {
    if (out.lists.size() >= MAX_LISTS) break;
    TaskList list;
    list.id = source["id"] | "";
    if (list.id.empty()) continue;
    list.name = source["n"] | "";

    const JsonArrayConst tasks = source["t"];
    list.tasks.reserve(std::min(tasks.size(), MAX_TASKS_PER_LIST));
    for (const JsonObjectConst item : tasks) {
      if (list.tasks.size() >= MAX_TASKS_PER_LIST) break;
      Task task;
      if (readTask(item, task)) list.tasks.push_back(std::move(task));
    }
    groupSubtasks(list.tasks);
    out.lists.push_back(std::move(list));
  }
  return ParseResult::OK;
}

bool PendingSet::contains(const std::string& list, const std::string& task) const {
  for (const PendingItem& item : entries) {
    if (item.list == list && item.task == task) return true;
  }
  return false;
}

void PendingSet::add(const std::string& list, const std::string& task) {
  if (entries.size() >= MAX_PENDING || contains(list, task)) return;
  entries.push_back(PendingItem{list, task});
}

void PendingSet::drop(const std::string& list, const std::string& task) {
  entries.erase(std::remove_if(entries.begin(), entries.end(),
                               [&](const PendingItem& item) { return item.list == list && item.task == task; }),
                entries.end());
}

void PendingSet::toggle(const TodoData& data, const size_t listIndex, const size_t taskIndex) {
  if (listIndex >= data.lists.size()) return;
  const TaskList& list = data.lists[listIndex];
  if (taskIndex >= list.tasks.size()) return;
  const Task& task = list.tasks[taskIndex];

  if (contains(list.id, task.id)) {
    drop(list.id, task.id);
    if (task.isSubtask()) {
      drop(list.id, task.parent);
    } else {
      for (const Task& other : list.tasks) {
        if (other.parent == task.id) drop(list.id, other.id);
      }
    }
    return;
  }

  add(list.id, task.id);
  if (task.isSubtask()) return;
  for (const Task& other : list.tasks) {
    if (other.parent == task.id) add(list.id, other.id);
  }
}

void PendingSet::remove(const std::vector<PendingItem>& sent) {
  for (const PendingItem& item : sent) drop(item.list, item.task);
}

bool PendingSet::parse(const char* json, const size_t length) {
  entries.clear();
  if (!json || length == 0) return false;
  JsonDocument doc;
  if (deserializeJson(doc, json, length) || !doc["done"].is<JsonArrayConst>()) return false;
  for (const JsonArrayConst pair : doc["done"].as<JsonArrayConst>()) {
    if (pair.size() != 2) continue;
    const char* list = pair[0] | "";
    const char* task = pair[1] | "";
    if (list[0] == '\0' || task[0] == '\0') continue;
    add(list, task);
  }
  return true;
}

std::string PendingSet::serialize() const {
  JsonDocument doc;
  JsonArray done = doc["done"].to<JsonArray>();
  for (const PendingItem& item : entries) {
    JsonArray pair = done.add<JsonArray>();
    pair.add(item.list);
    pair.add(item.task);
  }
  std::string out;
  serializeJson(doc, out);
  return out;
}

std::string buildSyncUrl(const std::string& base, const std::vector<PendingItem>& items, const size_t first,
                         const size_t count) {
  std::string url = base;
  url += base.find('?') == std::string::npos ? '?' : '&';
  url += "what=tasks";
  const size_t end = std::min(items.size(), first + count);
  for (size_t i = first; i < end; ++i) {
    url += i == first ? "&done=" : ",";
    appendEncoded(url, items[i].list);
    url += ':';
    appendEncoded(url, items[i].task);
  }
  return url;
}

void buildAllRows(const TodoData& data, std::vector<Row>& out) {
  out.clear();
  out.reserve(data.taskCount() + data.lists.size());
  for (size_t l = 0; l < data.lists.size(); ++l) {
    const TaskList& list = data.lists[l];
    if (list.tasks.empty()) continue;
    out.push_back(Row{Row::Kind::LIST_HEADER, false, static_cast<uint16_t>(l), 0});
    for (size_t t = 0; t < list.tasks.size(); ++t) {
      out.push_back(
          Row{Row::Kind::TASK, list.tasks[t].isSubtask(), static_cast<uint16_t>(l), static_cast<uint16_t>(t)});
    }
  }
}

void buildTodayRows(const TodoData& data, const int32_t today, std::vector<Row>& out) {
  out.clear();
  std::vector<Row> overdue;
  std::vector<Row> dueToday;
  for (size_t l = 0; l < data.lists.size(); ++l) {
    const TaskList& list = data.lists[l];
    for (size_t t = 0; t < list.tasks.size(); ++t) {
      const Task& task = list.tasks[t];
      if (!task.hasDue() || task.dueDay > today) continue;
      const Row row{Row::Kind::TASK, false, static_cast<uint16_t>(l), static_cast<uint16_t>(t)};
      (task.dueDay < today ? overdue : dueToday).push_back(row);
    }
  }
  std::stable_sort(overdue.begin(), overdue.end(), [&data](const Row& left, const Row& right) {
    return data.lists[left.list].tasks[left.task].dueDay < data.lists[right.list].tasks[right.task].dueDay;
  });

  out.reserve(overdue.size() + dueToday.size() + 2);
  if (!overdue.empty()) {
    out.push_back(Row{Row::Kind::OVERDUE_HEADER, false, 0, 0});
    out.insert(out.end(), overdue.begin(), overdue.end());
  }
  if (!dueToday.empty()) {
    out.push_back(Row{Row::Kind::TODAY_HEADER, false, 0, 0});
    out.insert(out.end(), dueToday.begin(), dueToday.end());
  }
}

}  // namespace todo
