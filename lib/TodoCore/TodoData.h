#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// To-do lists mirrored from Google Tasks: the snapshot parser, the set of
// check-offs waiting to be sent, and the row lists the screen draws.
// Free of device headers so it builds and runs in host tests.
namespace todo {

// Tasks without a due date carry this instead of a day number.
constexpr int32_t NO_DUE = INT32_MIN;

struct Task {
  std::string id;
  std::string title;
  std::string notes;
  // Id of the task this one is a subtask of; empty for a top-level task.
  std::string parent;
  int32_t dueDay = NO_DUE;  // days since 1970-01-01

  bool hasDue() const { return dueDay != NO_DUE; }
  bool isSubtask() const { return !parent.empty(); }
};

struct TaskList {
  std::string id;
  std::string name;
  // Open tasks in Google's order, each top-level task followed by its subtasks.
  std::vector<Task> tasks;
};

// One synced snapshot of a user's open tasks.
struct TodoData {
  int64_t generated = 0;  // epoch seconds when the server built the snapshot
  std::string tz;
  std::vector<TaskList> lists;

  void clear();
  size_t taskCount() const;
};

enum class ParseResult { OK, INVALID_JSON, WRONG_VERSION, SERVER_ERROR, OUT_OF_MEMORY };

// Parses the v1 task snapshot produced by tools/apps-script/Code.gs (?what=tasks).
// `out` is cleared first and stays empty unless the result is OK.
ParseResult parseTodoJson(const char* json, size_t length, TodoData& out);

struct PendingItem {
  std::string list;
  std::string task;

  bool operator==(const PendingItem& other) const { return list == other.list && task == other.task; }
};

// Tasks checked off on the device and not yet reported to Google.
class PendingSet {
  std::vector<PendingItem> entries;

  void add(const std::string& list, const std::string& task);
  void drop(const std::string& list, const std::string& task);

 public:
  const std::vector<PendingItem>& items() const { return entries; }
  size_t size() const { return entries.size(); }
  bool empty() const { return entries.empty(); }
  void clear() { entries.clear(); }
  bool contains(const std::string& list, const std::string& task) const;

  // Checks or unchecks one task. A checked parent always has all its subtasks
  // checked, because completing it in Google completes them too: checking a
  // parent checks its subtasks, and unchecking a subtask unchecks its parent.
  void toggle(const TodoData& data, size_t listIndex, size_t taskIndex);

  // Forgets entries the server has been told about.
  void remove(const std::vector<PendingItem>& sent);

  // {"done":[["listId","taskId"],...]}. parse() leaves the set empty on bad input.
  bool parse(const char* json, size_t length);
  std::string serialize() const;
};

// The user's script URL extended to ask for tasks and to report up to `count`
// check-offs starting at `first`:
//   <base>&what=tasks&done=LIST:TASK,LIST:TASK
// Ids are percent-encoded. `base` normally ends in "?k=KEY".
std::string buildSyncUrl(const std::string& base, const std::vector<PendingItem>& items, size_t first, size_t count);

// One line of a task screen.
struct Row {
  enum class Kind : uint8_t { OVERDUE_HEADER, TODAY_HEADER, LIST_HEADER, TASK };
  Kind kind;
  bool indented;  // a subtask drawn under its parent
  uint16_t list;  // index into TodoData::lists (LIST_HEADER and TASK)
  uint16_t task;  // index into that list's tasks (TASK)

  bool selectable() const { return kind == Kind::TASK; }
};

// Overdue tasks, oldest first, then the tasks due on `today`; each group under
// its own heading, and a group with no tasks is left out.
void buildTodayRows(const TodoData& data, int32_t today, std::vector<Row>& out);

// Every task grouped by list, in the snapshot's order. Empty lists are left out.
void buildAllRows(const TodoData& data, std::vector<Row>& out);

}  // namespace todo
