/**
 * DayDial calendar feed (Google Apps Script web app).
 *
 * Returns today's events from your Google Calendar as small JSON for the
 * ESP32. Setup steps: docs/SETUP.md, section "Calendar feed".
 *
 *   GET https://script.google.com/macros/s/<id>/exec?key=<SECRET_KEY>
 *
 * Reply:
 *   { ok, tz, offset (minutes from UTC), date ("YYYY-MM-DD"), now,
 *     events: [{ s, e (unix seconds), ad (all-day), t (title), c ("#rrggbb") }] }
 */

// Anyone with the web app URL *and* this key can read today's events.
// Replace it with a long random string (e.g. run makeKey() once and copy the log).
const SECRET_KEY = 'CHANGE-ME';

// Calendars to show. 'primary' is your main calendar; add others by their
// Calendar ID (Google Calendar > Settings > the calendar > Integrate calendar).
const CALENDAR_IDS = ['primary'];

const MAX_EVENTS = 16;      // the display keeps at most 16
const SKIP_DECLINED = true; // hide events you said "No" to

// Google Calendar's event colour palette (event colour id -> hex).
const EVENT_COLORS = {
  '1': '#7986cb', '2': '#33b679', '3': '#8e24aa', '4': '#e67c73',
  '5': '#f6bf26', '6': '#f4511e', '7': '#039be5', '8': '#616161',
  '9': '#3f51b5', '10': '#0b8043', '11': '#d50000',
};

function doGet(e) {
  const params = (e && e.parameter) || {};
  if (SECRET_KEY === 'CHANGE-ME' || SECRET_KEY.length < 12) {
    return json_({ ok: false, error: 'set SECRET_KEY in Code.gs' });
  }
  if (params.key !== SECRET_KEY) {
    return json_({ ok: false, error: 'wrong key' });
  }
  try {
    return json_(buildDay_(new Date()));
  } catch (err) {
    return json_({ ok: false, error: String(err).slice(0, 80) });
  }
}

function buildDay_(now) {
  const primary = CalendarApp.getDefaultCalendar();
  const tz = primary.getTimeZone();
  const start = localMidnight_(now, tz, 0);
  const end = localMidnight_(now, tz, 1);
  const today = Utilities.formatDate(now, tz, 'yyyy-MM-dd');
  const scriptTz = Session.getScriptTimeZone();

  const events = [];
  CALENDAR_IDS.forEach(function (id) {
    const cal = id === 'primary' ? primary : CalendarApp.getCalendarById(id);
    if (!cal) return;
    const calColor = cal.getColor();
    cal.getEvents(start, end).forEach(function (ev) {
      if (SKIP_DECLINED && isDeclined_(ev)) return;
      const allDay = ev.isAllDayEvent();
      if (allDay && !coversDay_(ev, today, scriptTz)) return;
      events.push({
        s: Math.floor(ev.getStartTime().getTime() / 1000),
        e: Math.floor(ev.getEndTime().getTime() / 1000),
        ad: allDay,
        t: asciiTitle_(ev.getTitle()),
        c: EVENT_COLORS[ev.getColor()] || calColor || '#4285f4',
      });
    });
  });

  events.sort(function (a, b) {
    if (a.ad !== b.ad) return a.ad ? -1 : 1;
    return a.s - b.s || a.e - b.e;
  });

  return {
    ok: true,
    tz: tz,
    offset: offsetMinutes_(now, tz),
    date: today,
    now: Math.floor(now.getTime() / 1000),
    events: events.slice(0, MAX_EVENTS),
  };
}

function isDeclined_(ev) {
  try {
    return ev.getMyStatus() === CalendarApp.GuestStatus.NO;
  } catch (err) {
    return false;
  }
}

// All-day dates are midnight in the script's time zone.
function coversDay_(ev, today, scriptTz) {
  const first = Utilities.formatDate(ev.getAllDayStartDate(), scriptTz, 'yyyy-MM-dd');
  const after = Utilities.formatDate(ev.getAllDayEndDate(), scriptTz, 'yyyy-MM-dd');
  return first <= today && today < after;
}

// The display's fonts cover plain ASCII. Accents are folded (Café -> Cafe),
// common punctuation is mapped, anything else is dropped.
function asciiTitle_(title) {
  const s = String(title || '')
    .normalize('NFD').replace(/[̀-ͯ]/g, '')
    .replace(/[‘’‚′]/g, "'")
    .replace(/[“”„″]/g, '"')
    .replace(/[–—−]/g, '-')
    .replace(/…/g, '...')
    .replace(/[^\x20-\x7E]/g, '')
    .replace(/\s+/g, ' ')
    .trim();
  return (s || '(event)').slice(0, 55);
}

function offsetMinutes_(date, tz) {
  const z = Utilities.formatDate(date, tz, 'Z'); // e.g. +0800, -0500
  const sign = z.charAt(0) === '-' ? -1 : 1;
  return sign * (parseInt(z.substr(1, 2), 10) * 60 + parseInt(z.substr(3, 2), 10));
}

// Local midnight of `date` (+ addDays) in time zone tz, as a Date.
function localMidnight_(date, tz, addDays) {
  const p = Utilities.formatDate(date, tz, 'yyyy-MM-dd').split('-').map(Number);
  const utcGuess = new Date(Date.UTC(p[0], p[1] - 1, p[2] + addDays));
  let t = new Date(utcGuess.getTime() - offsetMinutes_(utcGuess, tz) * 60000);
  const off = offsetMinutes_(t, tz); // correct across a DST change
  t = new Date(utcGuess.getTime() - off * 60000);
  return t;
}

function json_(obj) {
  return ContentService.createTextOutput(JSON.stringify(obj))
    .setMimeType(ContentService.MimeType.JSON);
}

// ---- helpers to run from the Apps Script editor ---------------------------

// Run once: prints a random key to paste into SECRET_KEY.
function makeKey() {
  Logger.log(Utilities.getUuid().replace(/-/g, '') + Utilities.getUuid().replace(/-/g, ''));
}

// Run to check what the display will receive (also triggers the Calendar
// permission prompt the first time).
function testFeed() {
  Logger.log(JSON.stringify(buildDay_(new Date()), null, 2));
}
