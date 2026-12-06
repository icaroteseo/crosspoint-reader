// Google Apps Script web app that serves one Google account's data to the
// CrossPoint reader as compact JSON snapshots (format v1):
//   .../exec?k=KEY                 calendar events, for the Calendar screen
//   .../exec?k=KEY&what=tasks      open Google Tasks, for the To-do screen
//   ...&what=tasks&done=LIST:TASK,LIST:TASK   also marks those tasks completed
//
// Deploy one copy per Google account. See README.md next to this file.
// Tasks need the "Tasks API" advanced service (editor sidebar: Services > +).

const FORMAT_VERSION = 1;
const TITLE_LIMIT = 120;
const LOCATION_LIMIT = 120;
const DESCRIPTION_LIMIT = 400;
const LIST_NAME_LIMIT = 60;
const TASK_PAGE_SIZE = 100;

function doGet(e) {
  const expectedKey = PropertiesService.getScriptProperties().getProperty('KEY');
  const params = e && e.parameter ? e.parameter : {};
  if (!expectedKey || params.k !== expectedKey) {
    return respond({ v: FORMAT_VERSION, error: 'bad key' });
  }
  if (params.what === 'tasks') {
    try {
      if (params.done) completeTasks(params.done);
      return respond(buildTaskSnapshot(new Date()));
    } catch (err) {
      // Most often the Tasks API service has not been added to the project.
      return respond({ v: FORMAT_VERSION, error: 'tasks: ' + err.message });
    }
  }
  return respond(buildSnapshot(new Date()));
}

// Window: first day of the current month through the last day of the next one,
// in the script's time zone (Project Settings > Time zone).
function buildSnapshot(now) {
  const tz = Session.getScriptTimeZone();
  const from = new Date(now.getFullYear(), now.getMonth(), 1);
  const until = new Date(now.getFullYear(), now.getMonth() + 2, 1); // exclusive
  const lastDay = new Date(now.getFullYear(), now.getMonth() + 2, 0);

  const seen = {};
  const events = [];
  CalendarApp.getAllCalendars().forEach(function (calendar) {
    // Mirror the Google Calendar sidebar: skip calendars the user unchecked or hid.
    if (calendar.isHidden() || !calendar.isSelected()) return;
    const calendarName = calendar.getName();
    calendar.getEvents(from, until).forEach(function (event) {
      if (event.getMyStatus() === CalendarApp.GuestStatus.NO) return;
      const allDay = event.isAllDayEvent();
      const start = allDay ? event.getAllDayStartDate() : event.getStartTime();
      const end = allDay ? event.getAllDayEndDate() : event.getEndTime();
      // The same event can appear in several calendars of one account.
      const identity = event.getId() + '|' + start.getTime();
      if (seen[identity]) return;
      seen[identity] = true;

      const item = {
        s: stamp(start, tz, allDay),
        e: stamp(end, tz, allDay),
        a: allDay ? 1 : 0,
        t: clip(event.getTitle(), TITLE_LIMIT),
      };
      const location = clip(event.getLocation(), LOCATION_LIMIT);
      if (location) item.l = location;
      const description = clip(plainText(event.getDescription()), DESCRIPTION_LIMIT);
      if (description) item.d = description;
      if (calendarName) item.c = calendarName;
      events.push(item);
    });
  });

  events.sort(function (a, b) {
    return a.s < b.s ? -1 : a.s > b.s ? 1 : 0;
  });

  return {
    v: FORMAT_VERSION,
    gen: Math.floor(now.getTime() / 1000),
    tz: tz,
    from: stamp(from, tz, true),
    to: stamp(lastDay, tz, true),
    ev: events,
  };
}

// Every open task of the account, grouped by task list. Completed, hidden and
// untitled tasks are left out.
function buildTaskSnapshot(now) {
  const lists = [];
  (Tasks.Tasklists.list({ maxResults: 100 }).items || []).forEach(function (taskList) {
    const tasks = [];
    openTasks(taskList.id).forEach(function (task) {
      const title = clip(task.title, TITLE_LIMIT);
      if (!title) return;
      const item = { id: task.id, t: title };
      // Google stores only the date of a due time, as midnight UTC.
      if (task.due) item.d = String(task.due).slice(0, 10);
      const notes = clip(task.notes, DESCRIPTION_LIMIT);
      if (notes) item.n = notes;
      if (task.parent) item.p = task.parent;
      tasks.push(item);
    });
    lists.push({ id: taskList.id, n: clip(taskList.title, LIST_NAME_LIMIT), t: tasks });
  });

  return {
    v: FORMAT_VERSION,
    gen: Math.floor(now.getTime() / 1000),
    tz: Session.getScriptTimeZone(),
    lists: lists,
  };
}

// Open tasks of one list in the order Google shows them. Subtasks carry their
// parent's id and are ordered among their siblings; the reader regroups them.
function openTasks(listId) {
  const tasks = [];
  let pageToken;
  do {
    const page = Tasks.Tasks.list(listId, {
      showCompleted: false,
      showHidden: false,
      maxResults: TASK_PAGE_SIZE,
      pageToken: pageToken,
    });
    (page.items || []).forEach(function (task) {
      if (!task.deleted && task.status !== 'completed') tasks.push(task);
    });
    pageToken = page.nextPageToken;
  } while (pageToken);
  tasks.sort(function (a, b) {
    return a.position < b.position ? -1 : a.position > b.position ? 1 : 0;
  });
  return tasks;
}

// `done` is "LISTID:TASKID,LISTID:TASKID". Each named task is marked completed,
// along with its open subtasks. A task that no longer exists is skipped, so the
// reader can safely send the same check-off twice.
function completeTasks(done) {
  const openByList = {};
  String(done)
    .split(',')
    .forEach(function (pair) {
      const cut = pair.indexOf(':');
      if (cut <= 0 || cut === pair.length - 1) return;
      const listId = pair.slice(0, cut);
      const taskId = pair.slice(cut + 1);
      try {
        if (!openByList[listId]) openByList[listId] = openTasks(listId);
        openByList[listId].forEach(function (task) {
          if (task.parent === taskId) Tasks.Tasks.patch({ status: 'completed' }, listId, task.id);
        });
        Tasks.Tasks.patch({ status: 'completed' }, listId, taskId);
      } catch (err) {
        console.log('Could not complete ' + pair + ': ' + err.message);
      }
    });
}

function stamp(date, tz, dateOnly) {
  return Utilities.formatDate(date, tz, dateOnly ? 'yyyy-MM-dd' : "yyyy-MM-dd'T'HH:mm");
}

function plainText(html) {
  if (!html) return '';
  return html
    .replace(/<br\s*\/?>/gi, '\n')
    .replace(/<\/(p|div|li)>/gi, '\n')
    .replace(/<[^>]+>/g, '')
    .replace(/&nbsp;/g, ' ')
    .replace(/&amp;/g, '&')
    .replace(/&lt;/g, '<')
    .replace(/&gt;/g, '>')
    .replace(/&quot;/g, '"')
    .replace(/&#39;/g, "'")
    .replace(/[ \t]+/g, ' ')
    .replace(/\n\s*\n+/g, '\n')
    .trim();
}

function clip(text, limit) {
  if (!text) return '';
  const trimmed = String(text).trim();
  return trimmed.length > limit ? trimmed.slice(0, limit - 1) + '…' : trimmed;
}

function respond(payload) {
  return ContentService.createTextOutput(JSON.stringify(payload)).setMimeType(ContentService.MimeType.JSON);
}

// Run this from the editor to preview the snapshot in the execution log
// and to trigger the calendar permission prompt before deploying.
function previewSnapshot() {
  const snapshot = buildSnapshot(new Date());
  console.log(snapshot.ev.length + ' events, ' + JSON.stringify(snapshot).length + ' bytes');
  console.log(JSON.stringify(snapshot, null, 1).slice(0, 3000));
}

// Run this from the editor to preview the task snapshot and to trigger the
// tasks permission prompt before deploying.
function previewTasks() {
  const snapshot = buildTaskSnapshot(new Date());
  let count = 0;
  snapshot.lists.forEach(function (list) {
    count += list.t.length;
  });
  console.log(snapshot.lists.length + ' lists, ' + count + ' tasks, ' + JSON.stringify(snapshot).length + ' bytes');
  console.log(JSON.stringify(snapshot, null, 1).slice(0, 3000));
}
