// Google Apps Script web app that serves one Google account's calendar events
// to the CrossPoint calendar screen as a compact JSON snapshot (format v1).
//
// Deploy one copy per Google account. See README.md next to this file.

const FORMAT_VERSION = 1;
const TITLE_LIMIT = 120;
const LOCATION_LIMIT = 120;
const DESCRIPTION_LIMIT = 400;

function doGet(e) {
  const expectedKey = PropertiesService.getScriptProperties().getProperty('KEY');
  const givenKey = e && e.parameter ? e.parameter.k : '';
  if (!expectedKey || givenKey !== expectedKey) {
    return respond({ v: FORMAT_VERSION, error: 'bad key' });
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
