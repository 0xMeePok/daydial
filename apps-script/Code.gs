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
 *     tomorrow: { date, events: [same as events] },
 *     nest: { age (seconds), devices: [{ n (speaker name), t (local token) }] },
 *     markets: { t, q: [{ s (symbol), p (USD), c (24 h change, %) }] } }
 *
 * "markets" (Bitcoin, Ethereum, WTI oil) comes from Markets.gs, a second file
 * in the same Apps Script project.
 *
 * "nest" is only there when refreshNest() fetched your speakers' local tokens
 * from Google in the last NEST_MAX_AGE_S seconds. It runs every
 * NEST_REFRESH_HOURS hours once your Google master token is stored, which
 * "python3 bridge/nest_alarm_bridge.py cloud" does once:
 *
 *   POST .../exec?key=<SECRET_KEY>
 *   body: {"google": {"username": "you@gmail.com", "master_token": "aas_et/..."}}
 *
 * The display uses a speaker's local token to read its alarms over your Wi-Fi.
 * The local token only works on your home network. The master token gives full
 * access to your Google account: it stays in this script's properties, which
 * only you can see.
 */

// Anyone with the web app URL *and* this key can read today's events.
// Replace it with a long random string (e.g. run makeKey() once and copy the log).
const SECRET_KEY = 'CHANGE-ME';

// Calendars to show. 'primary' is your main calendar; add others by their
// Calendar ID (Google Calendar > Settings > the calendar > Integrate calendar).
const CALENDAR_IDS = ['primary'];

const MAX_EVENTS = 16;      // the display keeps at most 16
const SKIP_DECLINED = true; // hide events you said "No" to

const NEST_REFRESH_HOURS = 6;     // 1, 2, 4, 6, 8 or 12
const NEST_MAX_AGE_S = 36 * 3600; // serve tokens at most this old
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
    const markets = marketPrices_();  // Markets.gs
    if (markets) day.markets = markets;
    return json_(day);
  } catch (err) {
    return json_({ ok: false, error: String(err).slice(0, 80) });
  }
}

// Stores your Google master token (sent once by "nest_alarm_bridge.py cloud"),
// starts the refresh timer and fetches the speaker tokens right away.
function doPost(e) {
  const keyError = keyError_(e);
  if (keyError) return json_({ ok: false, error: keyError });
  let google;
  try {
    google = JSON.parse(e.postData.contents).google || {};
  } catch (err) {
    return json_({ ok: false, error: 'body is not JSON' });
  }
  if (typeof google.username !== 'string' || !/^aas_et\//.test(google.master_token || '')) {
    return json_({ ok: false, error: 'need google.username and google.master_token (aas_et/...)' });
  }
  const props = PropertiesService.getScriptProperties();
  props.setProperty('googleUser', google.username);
  props.setProperty('googleMasterToken', google.master_token);
  try {
    startRefreshTimer_();
    return json_({ ok: true, speakers: refreshNest() });
  } catch (err) {
    return json_({ ok: false, stored: true, error: String(err).slice(0, 200) });
  }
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
  const cals = CALENDAR_IDS
    .map(function (id) { return id === 'primary' ? primary : CalendarApp.getCalendarById(id); })
    .filter(function (cal) { return cal; });
  const today = dayEvents_(cals, now, tz, 0);
  const tomorrow = dayEvents_(cals, now, tz, 1);
  return {
    ok: true,
    tz: tz,
    offset: offsetMinutes_(now, tz),
    date: today.date,
    now: Math.floor(now.getTime() / 1000),
    events: today.events,
    tomorrow: tomorrow,
  };
}

// Events of the local day `addDays` after the one containing `now`.
function dayEvents_(cals, now, tz, addDays) {
  const start = localMidnight_(now, tz, addDays);
  const end = localMidnight_(now, tz, addDays + 1);
  const date = Utilities.formatDate(start, tz, 'yyyy-MM-dd');
  const scriptTz = Session.getScriptTimeZone();
  const events = [];
  cals.forEach(function (cal) {
    const calColor = cal.getColor();
    cal.getEvents(start, end).forEach(function (ev) {
      if (SKIP_DECLINED && isDeclined_(ev)) return;
      const allDay = ev.isAllDayEvent();
      if (allDay && !coversDay_(ev, date, scriptTz)) return;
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
  return { date: date, events: events.slice(0, MAX_EVENTS) };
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

// ---- Nest speaker tokens ---------------------------------------------------

// Runs on a timer: trades the master token for each speaker's current local
// token. These are the requests the glocaltokens Python library makes.
function refreshNest() {
  const props = PropertiesService.getScriptProperties();
  const user = props.getProperty('googleUser');
  const master = props.getProperty('googleMasterToken');
  if (!user || !master) throw new Error('no master token yet: run "nest_alarm_bridge.py cloud" once');
  let androidId = props.getProperty('androidId');
  if (!androidId) {
    androidId = Utilities.getUuid().replace(/-/g, '').slice(0, 16);
    props.setProperty('androidId', androidId);
  }
  const devices = speakerTokens_(googleAccessToken_(user, master, androidId));
  if (!devices.length) throw new Error('Google listed no speakers with a local token');
  props.setProperty('nest', JSON.stringify({
    updated: Math.floor(Date.now() / 1000),
    devices: devices,
  }));
  return devices.map(function (d) { return d.n; });
}

function startRefreshTimer_() {
  const running = ScriptApp.getProjectTriggers().some(function (t) {
    return t.getHandlerFunction() === 'refreshNest';
  });
  if (!running) ScriptApp.newTrigger('refreshNest').timeBased().everyHours(NEST_REFRESH_HOURS).create();
}

function googleAccessToken_(user, master, androidId) {
  const res = UrlFetchApp.fetch('https://android.clients.google.com/auth', {
    method: 'post',
    headers: { 'User-Agent': 'GoogleAuth/1.4' },
    payload: {
      accountType: 'HOSTED_OR_GOOGLE', Email: user, has_permission: '1', EncryptedPasswd: master,
      service: 'oauth2:https://www.google.com/accounts/OAuthLogin', source: 'android',
      androidId: androidId, app: 'com.google.android.apps.chromecast.app',
      client_sig: '24bb24c05e47e0aefa68a58a766179d9b613a600',
      device_country: 'us', operatorCountry: 'us', lang: 'en', sdk_version: '17',
    },
    muteHttpExceptions: true,
  });
  const text = res.getContentText();
  const auth = /^Auth=(.+)$/m.exec(text);
  if (auth) return auth[1].trim();
  const error = /^Error=(.+)$/m.exec(text);
  throw new Error('Google sign-in failed (HTTP ' + res.getResponseCode() +
    (error ? ', ' + error[1].trim() : '') + '). If it says BadAuthentication, run the token command again.');
}

// Google Home's device list, as protobuf. The fields used:
// reply.home (2) > devices (7) > name (4), local token (28), hardware (17) > model (2).
function speakerTokens_(accessToken) {
  const res = UrlFetchApp.fetch('https://googlehomefoyer-pa.googleapis.com/$rpc/' +
      'google.internal.home.foyer.v1.StructuresService/GetHomeGraph', {
    method: 'post',
    contentType: 'application/x-protobuf',
    headers: { Authorization: 'Bearer ' + accessToken },
    muteHttpExceptions: true,
  });
  if (res.getResponseCode() !== 200) {
    throw new Error('Google Home device list failed (HTTP ' + res.getResponseCode() + ')');
  }
  const bytes = res.getContent().map(function (b) { return b & 255; });
  const devices = [];
  pbFields_(bytes, 0, bytes.length, function (field, s, e) {
    if (field !== 2) return;
    pbFields_(bytes, s, e, function (field, s, e) {
      if (field !== 7) return;
      const d = { n: '', t: '', model: '' };
      pbFields_(bytes, s, e, function (field, s, e) {
        if (field === 4) d.n = utf8_(bytes.slice(s, e));
        if (field === 28) d.t = utf8_(bytes.slice(s, e));
        if (field === 17) {
          pbFields_(bytes, s, e, function (field, s, e) {
            if (field === 2) d.model = utf8_(bytes.slice(s, e));
          });
        }
      });
      if (d.n && d.t) devices.push(d);
    });
  });
  // Speakers first: the display only keeps NEST_MAX_DEVICES tokens.
  const speaker = function (d) { return /nest|home|mini|audio|hub/i.test(d.model) ? 1 : 0; };
  devices.sort(function (a, b) { return speaker(b) - speaker(a); });
  return devices.slice(0, NEST_MAX_DEVICES).map(function (d) {
    return { n: d.n.slice(0, 60), t: d.t.slice(0, 250) };
  });
}

// Calls fn(field, start, end) for each length-delimited field of the protobuf
// message in bytes[start, end). Number fields are skipped.
function pbFields_(bytes, start, end, fn) {
  let i = start;
  while (i < end) {
    const key = pbVarint_(bytes, i);
    const type = key.value % 8;
    i = key.next;
    if (type === 0) {
      i = pbVarint_(bytes, i).next;
    } else if (type === 1) {
      i += 8;
    } else if (type === 5) {
      i += 4;
    } else if (type === 2) {
      const len = pbVarint_(bytes, i);
      i = len.next + len.value;
      if (i > end) throw new Error('protobuf: field runs past its message');
      fn(Math.floor(key.value / 8), len.next, i);
    } else {
      throw new Error('protobuf: unexpected wire type ' + type);
    }
  }
}

function pbVarint_(bytes, i) {
  let value = 0;
  let scale = 1;
  for (;;) {
    if (i >= bytes.length) throw new Error('protobuf: reply cut short');
    const b = bytes[i++];
    value += (b & 127) * scale;
    if (b < 128) return { value: value, next: i };
    scale *= 128;
  }
}

function utf8_(bytes) {
  return decodeURIComponent(bytes.map(function (b) { return (b < 16 ? '%0' : '%') + b.toString(16); }).join(''));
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
    ' (' + Math.round(nest.age / 60) + ' min old)' : 'No Nest tokens yet: run setupNest().');
}

// Run after "nest_alarm_bridge.py cloud" if it reported an error: starts the
// timer and fetches the speaker tokens now (asks for permission the first time).
function setupNest() {
  startRefreshTimer_();
  Logger.log('Speaker tokens for: ' + refreshNest().join(', '));
}
