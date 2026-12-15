// Offline test for Code.gs with fake Apps Script services.
// Run: node apps-script/test/feed.test.js
const assert = require('assert');
const fs = require('fs');
const path = require('path');
const vm = require('vm');

function formatDate(date, tz, pattern) {
  const parts = Object.fromEntries(
    new Intl.DateTimeFormat('en-CA', {
      timeZone: tz, year: 'numeric', month: '2-digit', day: '2-digit',
      timeZoneName: 'longOffset',
    }).formatToParts(date).map((p) => [p.type, p.value]));
  if (pattern === 'yyyy-MM-dd') return `${parts.year}-${parts.month}-${parts.day}`;
  if (pattern === 'Z') {
    const m = /GMT([+-])(\d\d):(\d\d)/.exec(parts.timeZoneName);
    return m ? `${m[1]}${m[2]}${m[3]}` : '+0000';
  }
  throw new Error('pattern not mocked: ' + pattern);
}

function makeEvent({ title, start, end, allDay = false, color = '', declined = false, scriptTz }) {
  return {
    getTitle: () => title,
    getStartTime: () => new Date(start),
    getEndTime: () => new Date(end),
    isAllDayEvent: () => allDay,
    getAllDayStartDate: () => new Date(start),
    getAllDayEndDate: () => new Date(end),
    getColor: () => color,
    getMyStatus: () => (declined ? 'NO' : 'YES'),
  };
}

function load(tz, events, secret = 'test-secret-123456') {
  const store = {};
  const props = {
    getProperty: (k) => (k in store ? store[k] : null),
    setProperty: (k, v) => { store[k] = String(v); },
  };
  const calendar = {
    getTimeZone: () => tz,
    getColor: () => '#9fc6e7',
    getEvents: (from, to) => events.filter((e) => e.getStartTime() < to && e.getEndTime() > from),
  };
  const ctx = {
    CalendarApp: {
      getDefaultCalendar: () => calendar,
      getCalendarById: () => null,
      GuestStatus: { NO: 'NO' },
    },
    Utilities: { formatDate, getUuid: () => '0' },
    Session: { getScriptTimeZone: () => tz },
    ContentService: {
      MimeType: { JSON: 'json' },
      createTextOutput: (text) => ({ setMimeType: () => ({ text }) }),
    },
    Logger: { log: () => {} },
    PropertiesService: { getScriptProperties: () => props },
  };
  vm.createContext(ctx);
  let src = fs.readFileSync(path.join(__dirname, '..', 'Code.gs'), 'utf8');
  src = src.replace("const SECRET_KEY = 'CHANGE-ME';", `const SECRET_KEY = '${secret}';`);
  vm.runInContext(src + '\nthis.buildDay_ = buildDay_; this.doGet = doGet; this.localMidnight_ = localMidnight_; this.doPost = doPost; this.nestTokens_ = nestTokens_;', ctx);
  return ctx;
}

// 1. A normal day in New York (UTC-5 in December).
{
  const tz = 'America/New_York';
  const ev = (o) => makeEvent({ ...o, scriptTz: tz });
  const events = [
    ev({ title: 'Climbing', start: '2026-12-16T00:00:00Z', end: '2026-12-16T02:00:00Z', color: '6' }),
    ev({ title: 'Team standup', start: '2026-12-15T14:00:00Z', end: '2026-12-15T14:30:00Z' }),
    ev({ title: "Sam’s birthday 🎂", start: '2026-12-15T05:00:00Z', end: '2026-12-16T05:00:00Z', allDay: true, color: '4' }),
    ev({ title: 'Tomorrow all-day', start: '2026-12-16T05:00:00Z', end: '2026-12-17T05:00:00Z', allDay: true }),
    ev({ title: 'Declined', start: '2026-12-15T16:00:00Z', end: '2026-12-15T17:00:00Z', declined: true }),
    ev({ title: 'Café — résumé review', start: '2026-12-15T18:00:00Z', end: '2026-12-15T19:00:00Z' }),
    ev({ title: 'Yesterday late', start: '2026-12-15T03:00:00Z', end: '2026-12-15T04:00:00Z' }),
  ];
  const ctx = load(tz, events);
  const day = ctx.buildDay_(new Date('2026-12-15T19:32:00Z'));
  assert.strictEqual(day.ok, true);
  assert.strictEqual(day.date, '2026-12-15');
  assert.strictEqual(day.offset, -300);
  const titles = Array.from(day.events, (e) => e.t); // this realm's Array
  assert.deepStrictEqual(titles, ["Sam's birthday", 'Team standup', 'Cafe - resume review', 'Climbing']);
  assert.strictEqual(day.events[0].ad, true);
  assert.strictEqual(day.events[0].c, '#e67c73');
  assert.strictEqual(day.events[1].c, '#9fc6e7'); // calendar colour
  assert.strictEqual(day.events[3].c, '#f4511e');
  assert.strictEqual(day.events[1].s, Date.parse('2026-12-15T14:00:00Z') / 1000);

  // web app entry point and key check
  assert.match(ctx.doGet({ parameter: { key: 'nope' } }).text, /wrong key/);
  assert.match(ctx.doGet({ parameter: { key: 'test-secret-123456' } }).text, /"ok":true/);
  assert.match(load(tz, [], 'CHANGE-ME').doGet({ parameter: { key: 'CHANGE-ME' } }).text, /set SECRET_KEY/);
}

// 2. Midnights on a DST change day and in a half-hour time zone.
{
  const ny = load('America/New_York', []);
  assert.strictEqual(ny.localMidnight_(new Date('2026-03-08T12:00:00Z'), 'America/New_York', 0).toISOString(), '2026-03-08T05:00:00.000Z');
  assert.strictEqual(ny.localMidnight_(new Date('2026-03-08T12:00:00Z'), 'America/New_York', 1).toISOString(), '2026-03-09T04:00:00.000Z');
  const kol = load('Asia/Kolkata', []);
  assert.strictEqual(kol.buildDay_(new Date('2026-12-15T20:00:00Z')).date, '2026-12-16');
  assert.strictEqual(kol.buildDay_(new Date('2026-12-15T20:00:00Z')).offset, 330);
  assert.strictEqual(kol.localMidnight_(new Date('2026-12-15T20:00:00Z'), 'Asia/Kolkata', 0).toISOString(), '2026-12-15T18:30:00.000Z');
}

// 3. Nest tokens: stored by doPost, served by doGet, dropped when too old.
{
  const ctx = load('America/New_York', []);
  const key = 'test-secret-123456';
  const post = (body, k = key) => JSON.parse(ctx.doPost({ parameter: { key: k }, postData: { contents: body } }).text);
  const get = () => JSON.parse(ctx.doGet({ parameter: { key } }).text);

  assert.strictEqual(get().nest, undefined);
  assert.strictEqual(post('{}', 'nope').error, 'wrong key');
  assert.strictEqual(post('not json').error, 'body is not JSON');
  assert.strictEqual(post('{"devices": [{"name": "Kitchen"}]}').ok, false);
  const devices = [{ name: 'Bedroom speaker', token: 'tok-1', hardware: 'Google Nest Mini' },
    { name: 'TV', token: 'tok-2' }, { name: 'No token', token: '' }];
  assert.deepStrictEqual(post(JSON.stringify({ devices })), { ok: true, saved: 2 });
  const nest = get().nest;
  assert.ok(nest.age >= 0 && nest.age < 5);
  assert.deepStrictEqual(Array.from(nest.devices, (d) => [d.n, d.t]), [['Bedroom speaker', 'tok-1'], ['TV', 'tok-2']]);

  // 37 hours later the tokens have expired, so they are not sent.
  const later = new Date(Date.now() + 37 * 3600 * 1000);
  assert.strictEqual(ctx.nestTokens_(later), null);
}

console.log('apps-script feed tests passed');
