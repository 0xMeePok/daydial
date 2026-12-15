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
 *     events: [{ s, e (unix seconds), ad (all-day), t (title), c ("#rrggbb") }],
 *     nest: { age (seconds), devices: [{ n (speaker name), t (local token) }] } }
 *
 * "nest" is only there when the GitHub Action (.github/workflows/nest-token.yml)
 * has stored your speakers' local tokens in the last NEST_MAX_AGE_S seconds:
 *
 *   POST .../exec?key=<SECRET_KEY>   body: {"devices": [{"name": "...", "token": "..."}]}
 *
 * The display uses the token to read alarms from the speaker on your Wi-Fi.
 * The token only works on your home network.
 */

// Anyone with the web app URL *and* this key can read today's events.
// Replace it with a long random string (e.g. run makeKey() once and copy the log).
const SECRET_KEY = 'CHANGE-ME';

// Calendars to show. 'primary' is your main calendar; add others by their
// Calendar ID (Google Calendar > Settings > the calendar > Integrate calendar).
const CALENDAR_IDS = ['primary'];

const MAX_EVENTS = 16;      // the display keeps at most 16
const SKIP_DECLINED = true; // hide events you said "No" to

const NEST_MAX_AGE_S = 36 * 3600; // speaker tokens last about a day
const NEST_MAX_DEVICES = 6;

// Google Calendar's event colour palette (event colour id -> hex).
const EVENT_COLORS = {
  '1': '#7986cb', '2': '#33b679', '3': '#8e24aa', '4': '#e67c73',
  '5': '#f6bf26', '6': '#f4511e', '7': '#039be5', '8': '#616161',
  '9': '#3f51b5', '10': '#0b8043', '11': '#d50000',
};

function doGet(e) {
  const keyError = keyError_(e);
  if (keyError) return json_({ ok: false, error: keyError });
  try {
    const now = new Date();
    const day = buildDay_(now);
    const nest = nestTokens_(now);
    if (nest) day.nest = nest;
    return json_(day);
  } catch (err) {
    return json_({ ok: false, error: String(err).slice(0, 80) });
  }
}

// Called by the GitHub Action with the speakers' current local tokens.
function doPost(e) {
  const keyError = keyError_(e);
  if (keyError) return json_({ ok: false, error: keyError });
  let body;
  try {
    body = JSON.parse(e.postData.contents);
  } catch (err) {
    return json_({ ok: false, error: 'body is not JSON' });
  }
  const devices = (Array.isArray(body.devices) ? body.devices : [])
    .filter(function (d) { return d && typeof d.name === 'string' && typeof d.token === 'string' && d.token; })
    .slice(0, NEST_MAX_DEVICES)
    .map(function (d) { return { n: d.name.slice(0, 60), t: d.token.slice(0, 250) }; });
  if (!devices.length) return json_({ ok: false, error: 'no devices with a token' });
  PropertiesService.getScriptProperties().setProperty('nest', JSON.stringify({
    updated: Math.floor(Date.now() / 1000),
    devices: devices,
  }));
  return json_({ ok: true, saved: devices.length });
}

function keyError_(e) {
  const params = (e && e.parameter) || {};
  if (SECRET_KEY === 'CHANGE-ME' || SECRET_KEY.length < 12) return 'set SECRET_KEY in Code.gs';
  if (params.key !== SECRET_KEY) return 'wrong key';
  return '';
}

function nestTokens_(now) {
  const raw = PropertiesService.getScriptProperties().getProperty('nest');
  if (!raw) return null;
  const saved = JSON.parse(raw);
  const age = Math.floor(now.getTime() / 1000) - saved.updated;
  if (age > NEST_MAX_AGE_S) return null;
  return { age: age, devices: saved.devices };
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

// The display's fonts cover plain ASCII. Accents are folded (e acute -> e),
// common punctuation is mapped, anything else is dropped.
function asciiTitle_(title) {
  const s = String(title || '')
    .normalize('NFD').replace(/[\u0300-\u036f]/g, '')
    .replace(/[\u2018\u2019\u201a\u2032]/g, "'")
    .replace(/[\u201c\u201d\u201e\u2033]/g, '"')
    .replace(/[\u2013\u2014\u2212]/g, '-')
    .replace(/\u2026/g, '...')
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
  const nest = nestTokens_(new Date());
  Logger.log(nest ? 'Nest tokens for: ' + nest.devices.map(function (d) { return d.n; }).join(', ') +
    ' (' + Math.round(nest.age / 60) + ' min old)' : 'No Nest tokens yet (the GitHub Action stores them).');
}
