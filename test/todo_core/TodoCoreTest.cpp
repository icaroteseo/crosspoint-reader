#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "CalendarDate.h"
#include "TodoData.h"

namespace {

using calendar::daysFromCivil;
using todo::ParseResult;
using todo::PendingItem;
using todo::PendingSet;
using todo::Row;
using todo::TodoData;

ParseResult parse(const std::string& json, TodoData& out) {
  return todo::parseTodoJson(json.c_str(), json.size(), out);
}

// Two lists: Home (a parent with two subtasks, plus dated tasks) and Work.
const char* const SAMPLE = R"({"v":1,"gen":1796472000,"tz":"America/Mexico_City","lists":[
  {"id":"L1","n":"Home","t":[
    {"id":"a","t":"Buy groceries","d":"2026-12-05"},
    {"id":"a1","t":"Milk","p":"a"},
    {"id":"a2","t":"Coffee","p":"a"},
    {"id":"b","t":"Renew passport","d":"2026-12-01","n":"Bring two photos"},
    {"id":"c","t":"Read a book"}
  ]},
  {"id":"L2","n":"Work","t":[
    {"id":"w1","t":"Send report","d":"2026-12-05"},
    {"id":"w2","t":"Plan offsite","d":"2026-12-09"},
    {"id":"w3","t":"Old invoice","d":"2026-11-20"}
  ]},
  {"id":"L3","n":"Empty","t":[]}
]})";

TodoData sample() {
  TodoData data;
  EXPECT_EQ(parse(SAMPLE, data), ParseResult::OK);
  return data;
}

std::vector<std::string> describe(const TodoData& data, const std::vector<Row>& rows) {
  std::vector<std::string> out;
  for (const Row& row : rows) {
    switch (row.kind) {
      case Row::Kind::OVERDUE_HEADER:
        out.push_back("#overdue");
        break;
      case Row::Kind::TODAY_HEADER:
        out.push_back("#today");
        break;
      case Row::Kind::LIST_HEADER:
        out.push_back("#" + data.lists[row.list].name);
        break;
      case Row::Kind::TASK:
        out.push_back((row.indented ? "  " : "") + data.lists[row.list].tasks[row.task].title);
        break;
    }
  }
  return out;
}

TEST(TodoParse, ReadsListsTasksAndFields) {
  const TodoData data = sample();
  EXPECT_EQ(data.generated, 1796472000);
  EXPECT_EQ(data.tz, "America/Mexico_City");
  ASSERT_EQ(data.lists.size(), 3u);
  EXPECT_EQ(data.lists[0].id, "L1");
  EXPECT_EQ(data.lists[0].name, "Home");
  ASSERT_EQ(data.lists[0].tasks.size(), 5u);
  EXPECT_EQ(data.taskCount(), 8u);

  const todo::Task& groceries = data.lists[0].tasks[0];
  EXPECT_EQ(groceries.id, "a");
  EXPECT_EQ(groceries.title, "Buy groceries");
  EXPECT_TRUE(groceries.hasDue());
  EXPECT_EQ(groceries.dueDay, daysFromCivil(2026, 12, 5));
  EXPECT_FALSE(groceries.isSubtask());

  EXPECT_TRUE(data.lists[0].tasks[1].isSubtask());
  EXPECT_EQ(data.lists[0].tasks[3].notes, "Bring two photos");
  EXPECT_FALSE(data.lists[0].tasks[4].hasDue());
}

TEST(TodoParse, RejectsBadInput) {
  TodoData data;
  EXPECT_EQ(parse("", data), ParseResult::INVALID_JSON);
  EXPECT_EQ(parse("<html>Sign in</html>", data), ParseResult::INVALID_JSON);
  EXPECT_EQ(parse("[1,2]", data), ParseResult::INVALID_JSON);
  EXPECT_EQ(parse(R"({"v":2,"lists":[]})", data), ParseResult::WRONG_VERSION);
  EXPECT_EQ(parse(R"({"v":1,"error":"bad key"})", data), ParseResult::SERVER_ERROR);
  EXPECT_TRUE(data.lists.empty());
}

TEST(TodoParse, CalendarSnapshotIsNotTaskData) {
  // An old script ignores ?what=tasks and answers with calendar events.
  TodoData data;
  EXPECT_EQ(parse(R"({"v":1,"gen":1,"tz":"UTC","from":"2026-12-01","to":"2027-01-31","ev":[]})", data),
            ParseResult::INVALID_JSON);
}

TEST(TodoParse, EmptyAccountIsValid) {
  TodoData data;
  EXPECT_EQ(parse(R"({"v":1,"gen":5,"lists":[]})", data), ParseResult::OK);
  EXPECT_EQ(data.taskCount(), 0u);
}

TEST(TodoParse, SkipsTasksWithoutIdAndIgnoresBadDates) {
  TodoData data;
  ASSERT_EQ(parse(R"({"v":1,"lists":[{"id":"L","n":"x","t":[{"t":"no id"},{"id":"k","t":"ok","d":"soon"}]}]})", data),
            ParseResult::OK);
  ASSERT_EQ(data.lists[0].tasks.size(), 1u);
  EXPECT_EQ(data.lists[0].tasks[0].title, "ok");
  EXPECT_FALSE(data.lists[0].tasks[0].hasDue());
}

TEST(TodoParse, GroupsSubtasksUnderTheirParent) {
  // The server may send subtasks away from their parent; orphans become top-level.
  TodoData data;
  ASSERT_EQ(parse(R"({"v":1,"lists":[{"id":"L","n":"x","t":[
      {"id":"s2","t":"child of b","p":"b"},
      {"id":"a","t":"A"},
      {"id":"o","t":"orphan","p":"gone"},
      {"id":"b","t":"B"},
      {"id":"s1","t":"child of a","p":"a"}]}]})",
                  data),
            ParseResult::OK);
  std::vector<Row> rows;
  todo::buildAllRows(data, rows);
  EXPECT_EQ(describe(data, rows), (std::vector<std::string>{"#x", "A", "  child of a", "orphan", "B", "  child of b"}));
  EXPECT_FALSE(data.lists[0].tasks[2].isSubtask());
}

TEST(TodoRows, AllGroupsByListAndSkipsEmptyLists) {
  const TodoData data = sample();
  std::vector<Row> rows;
  todo::buildAllRows(data, rows);
  EXPECT_EQ(describe(data, rows),
            (std::vector<std::string>{"#Home", "Buy groceries", "  Milk", "  Coffee", "Renew passport", "Read a book",
                                      "#Work", "Send report", "Plan offsite", "Old invoice"}));
}

TEST(TodoRows, TodayShowsOverdueOldestFirstThenToday) {
  const TodoData data = sample();
  std::vector<Row> rows;
  todo::buildTodayRows(data, daysFromCivil(2026, 12, 5), rows);
  EXPECT_EQ(describe(data, rows), (std::vector<std::string>{"#overdue", "Old invoice", "Renew passport", "#today",
                                                            "Buy groceries", "Send report"}));
}

TEST(TodoRows, TodayLeavesOutEmptyGroups) {
  const TodoData data = sample();
  std::vector<Row> rows;
  todo::buildTodayRows(data, daysFromCivil(2026, 11, 20), rows);
  EXPECT_EQ(describe(data, rows), (std::vector<std::string>{"#today", "Old invoice"}));

  todo::buildTodayRows(data, daysFromCivil(2026, 11, 1), rows);
  EXPECT_TRUE(rows.empty());

  todo::buildTodayRows(data, daysFromCivil(2026, 12, 6), rows);
  EXPECT_EQ(describe(data, rows),
            (std::vector<std::string>{"#overdue", "Old invoice", "Renew passport", "Buy groceries", "Send report"}));
}

TEST(TodoPending, ToggleChecksAndUnchecks) {
  const TodoData data = sample();
  PendingSet pending;
  pending.toggle(data, 0, 4);
  EXPECT_TRUE(pending.contains("L1", "c"));
  EXPECT_EQ(pending.size(), 1u);
  pending.toggle(data, 0, 4);
  EXPECT_TRUE(pending.empty());
}

TEST(TodoPending, SameTaskIdInAnotherListIsSeparate) {
  PendingSet pending;
  const TodoData data = sample();
  pending.toggle(data, 1, 0);
  EXPECT_TRUE(pending.contains("L2", "w1"));
  EXPECT_FALSE(pending.contains("L1", "w1"));
}

TEST(TodoPending, CheckingParentChecksSubtasks) {
  const TodoData data = sample();
  PendingSet pending;
  pending.toggle(data, 0, 2);  // Coffee, already checked on its own
  pending.toggle(data, 0, 0);  // Buy groceries
  EXPECT_TRUE(pending.contains("L1", "a"));
  EXPECT_TRUE(pending.contains("L1", "a1"));
  EXPECT_TRUE(pending.contains("L1", "a2"));
  EXPECT_EQ(pending.size(), 3u);
}

TEST(TodoPending, UncheckingParentUnchecksSubtasks) {
  const TodoData data = sample();
  PendingSet pending;
  pending.toggle(data, 0, 0);
  pending.toggle(data, 0, 0);
  EXPECT_TRUE(pending.empty());
}

TEST(TodoPending, UncheckingSubtaskUnchecksParentOnly) {
  const TodoData data = sample();
  PendingSet pending;
  pending.toggle(data, 0, 0);
  pending.toggle(data, 0, 1);  // Milk
  EXPECT_FALSE(pending.contains("L1", "a"));
  EXPECT_FALSE(pending.contains("L1", "a1"));
  EXPECT_TRUE(pending.contains("L1", "a2"));
}

TEST(TodoPending, ToggleOutOfRangeIsIgnored) {
  const TodoData data = sample();
  PendingSet pending;
  pending.toggle(data, 9, 0);
  pending.toggle(data, 0, 99);
  EXPECT_TRUE(pending.empty());
}

TEST(TodoPending, SerializeRoundTrips) {
  const TodoData data = sample();
  PendingSet pending;
  pending.toggle(data, 0, 4);
  pending.toggle(data, 1, 1);
  const std::string json = pending.serialize();
  EXPECT_EQ(json, R"({"done":[["L1","c"],["L2","w2"]]})");

  PendingSet loaded;
  EXPECT_TRUE(loaded.parse(json.c_str(), json.size()));
  EXPECT_EQ(loaded.items(), pending.items());
}

TEST(TodoPending, ParseRejectsGarbageAndSkipsBadEntries) {
  PendingSet pending;
  EXPECT_FALSE(pending.parse("not json", 8));
  EXPECT_TRUE(pending.empty());

  const std::string mixed = R"({"done":[["L","t"],["only one"],["","x"],7,["L","t"]]})";
  EXPECT_TRUE(pending.parse(mixed.c_str(), mixed.size()));
  EXPECT_EQ(pending.items(), (std::vector<PendingItem>{{"L", "t"}}));
}

TEST(TodoPending, RemoveForgetsOnlySentEntries) {
  const TodoData data = sample();
  PendingSet pending;
  pending.toggle(data, 0, 4);
  pending.toggle(data, 1, 0);
  pending.toggle(data, 1, 1);
  pending.remove({{"L1", "c"}, {"L2", "w2"}, {"L9", "never there"}});
  EXPECT_EQ(pending.items(), (std::vector<PendingItem>{{"L2", "w1"}}));
}

TEST(TodoSyncUrl, PlainFetchAsksForTasks) {
  EXPECT_EQ(todo::buildSyncUrl("https://x/exec?k=KEY", {}, 0, 10), "https://x/exec?k=KEY&what=tasks");
  EXPECT_EQ(todo::buildSyncUrl("https://x/exec", {}, 0, 10), "https://x/exec?what=tasks");
}

TEST(TodoSyncUrl, AddsCheckOffsInBatches) {
  const std::vector<PendingItem> items{{"L1", "a"}, {"L1", "b"}, {"L2", "c"}};
  EXPECT_EQ(todo::buildSyncUrl("https://x/exec?k=K", items, 0, 2), "https://x/exec?k=K&what=tasks&done=L1:a,L1:b");
  EXPECT_EQ(todo::buildSyncUrl("https://x/exec?k=K", items, 2, 2), "https://x/exec?k=K&what=tasks&done=L2:c");
  EXPECT_EQ(todo::buildSyncUrl("https://x/exec?k=K", items, 3, 2), "https://x/exec?k=K&what=tasks");
}

TEST(TodoSyncUrl, PercentEncodesIds) {
  const std::vector<PendingItem> items{{"MTY_z-9.~", "a b&c=d/e+f"}};
  EXPECT_EQ(todo::buildSyncUrl("https://x/exec?k=K", items, 0, 5),
            "https://x/exec?k=K&what=tasks&done=MTY_z-9.~:a%20b%26c%3Dd%2Fe%2Bf");
}

}  // namespace
