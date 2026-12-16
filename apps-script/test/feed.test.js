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
    Utilities: { formatDate, getUuid: () => '0123abcd-4567-89ef-0123-456789abcdef' },
    Session: { getScriptTimeZone: () => tz },
    ContentService: {
      MimeType: { JSON: 'json' },
      createTextOutput: (text) => ({ setMimeType: () => ({ text }) }),
    },
    Logger: { log: () => {} },
    console: { warn: (m) => fake.warnings.push(m), log: () => {} },
    CacheService: { getScriptCache: () => ({
      get: (k) => (k in fake.cache ? fake.cache[k] : null),
      put: (k, v, s) => { fake.cache[k] = v; fake.cacheTtl = s; },
    }) },
    PropertiesService: { getScriptProperties: () => props },
    UrlFetchApp: { fetch: (url, opts) => fake.fetch(url, opts) },
    ScriptApp: {
      getProjectTriggers: () => fake.triggers.map((t) => ({ getHandlerFunction: () => t.split('/')[0] })),
      newTrigger: (name) => ({ timeBased: () => ({ everyHours: (h) => ({ create: () => fake.triggers.push(name + '/' + h) }) }) }),
    },
  };
  const fake = { triggers: [], requests: [], warnings: [], cache: {},
                 fetch: () => { throw new Error('no network in tests'); } };
  ctx.fake = fake;
  vm.createContext(ctx);
  let src = fs.readFileSync(path.join(__dirname, '..', 'Code.gs'), 'utf8');
  src = src.replace("const SECRET_KEY = 'CHANGE-ME';", `const SECRET_KEY = '${secret}';`);
  src += '\n' + fs.readFileSync(path.join(__dirname, '..', 'Markets.gs'), 'utf8');
  vm.runInContext(src + '\nthis.marketPrices_ = marketPrices_; this.buildDay_ = buildDay_; this.doGet = doGet; this.localMidnight_ = localMidnight_; this.doPost = doPost; this.nestTokens_ = nestTokens_; this.refreshNest = refreshNest; this.pbFields_ = pbFields_;', ctx);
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
  // Tomorrow: its all-day event only (today's evening event ends before midnight).
  assert.strictEqual(day.tomorrow.date, '2026-12-16');
  assert.deepStrictEqual(Array.from(day.tomorrow.events, (e) => e.t), ['Tomorrow all-day']);
  assert.strictEqual(day.tomorrow.events[0].ad, true);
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

// 3. Nest tokens: master token stored by doPost, speaker tokens fetched from
//    Google (faked here), served by doGet, dropped when too old.
{
  // Minimal protobuf writer for the fake Google Home reply.
  const varint = (n) => { const out = []; while (n >= 128) { out.push((n % 128) + 128); n = Math.floor(n / 128); } out.push(n); return out; };
  const field = (num, bytes) => [...varint(num * 8 + 2), ...varint(bytes.length), ...bytes];
  const str = (num, text) => field(num, [...Buffer.from(text, 'utf8')]);
  const device = (name, token, model) => field(7, [
    ...varint(6 * 8 + 0), ...varint(300),          // a number field (skipped)
    ...str(4, name),
    ...(model ? field(17, [...str(1, 'Google'), ...str(2, model)]) : []),
    ...[1 * 8 + 1, 1, 2, 3, 4, 5, 6, 7, 8],        // a fixed64 field (skipped)
    ...(token ? str(28, token) : []),
  ]);
  const longToken = 'x'.repeat(200);
  const reply = [
    ...varint(1 * 8 + 0), ...varint(1765800000123), // timestamp (skipped)
    ...field(2, [
      ...str(1, 'home-1'),
      ...device('Back light', 'light-tok', 'Smart bulb'),
      ...device('Küche speaker', longToken, 'Google Nest Mini'),
      ...device('Old speaker', '', 'Google Home'),
    ]),
  ];
  const javaBytes = reply.map((b) => (b > 127 ? b - 256 : b)); // getContent() gives signed bytes

  const ctx = load('America/New_York', []);
  const key = 'test-secret-123456';
  const post = (body, k = key) => JSON.parse(ctx.doPost({ parameter: { key: k }, postData: { contents: body } }).text);
  const get = () => JSON.parse(ctx.doGet({ parameter: { key } }).text);
  const google = { google: { username: 'me@example.com', master_token: 'aas_et/secret' } };
  let authReply = 'SID=x\nAuth=ya29.access\nExpiry=1\n';
  ctx.fake.fetch = (url, opts) => {
    if (/coinbase|yahoo/.test(url)) throw new Error('offline');  // prices: block 4
    ctx.fake.requests.push({ url, opts });
    if (url === 'https://android.clients.google.com/auth') {
      return { getContentText: () => authReply, getResponseCode: () => (authReply.includes('Auth=') ? 200 : 403) };
    }
    assert.ok(url.endsWith('/$rpc/google.internal.home.foyer.v1.StructuresService/GetHomeGraph'));
    assert.strictEqual(opts.headers.Authorization, 'Bearer ya29.access');
    return { getResponseCode: () => 200, getContent: () => javaBytes };
  };

  assert.strictEqual(get().nest, undefined);
  assert.strictEqual(post('{}', 'nope').error, 'wrong key');
  assert.strictEqual(post('not json').error, 'body is not JSON');
  assert.match(post('{"google": {"username": "me@example.com", "master_token": "nope"}}').error, /master_token/);
  assert.strictEqual(ctx.fake.requests.length, 0);

  assert.deepStrictEqual(post(JSON.stringify(google)), { ok: true, speakers: ['Küche speaker', 'Back light'] });
  const auth = ctx.fake.requests[0].opts.payload;
  assert.strictEqual(auth.Email, 'me@example.com');
  assert.strictEqual(auth.EncryptedPasswd, 'aas_et/secret');
  assert.strictEqual(auth.androidId, '0123abcd456789ef');
  assert.deepStrictEqual(ctx.fake.triggers, ['refreshNest/6']);
  const nest = get().nest;
  assert.ok(nest.age >= 0 && nest.age < 5);
  assert.deepStrictEqual(Array.from(nest.devices, (d) => [d.n, d.t]),
    [['Küche speaker', longToken], ['Back light', 'light-tok']]);

  // Sending the token again keeps a single timer.
  post(JSON.stringify(google));
  assert.deepStrictEqual(ctx.fake.triggers, ['refreshNest/6']);

  // A revoked master token: stored, but the error says what to do.
  authReply = 'Error=BadAuthentication\n';
  const failed = post(JSON.stringify(google));
  assert.strictEqual(failed.ok, false);
  assert.strictEqual(failed.stored, true);
  assert.match(failed.error, /HTTP 403, BadAuthentication.*token command/);

  // A cut-off reply is an error, not an empty list.
  assert.throws(() => ctx.pbFields_(reply.slice(0, 40), 0, 40, () => {}), /protobuf/);

  // 37 hours later the tokens have expired, so they are not sent.
  const later = new Date(Date.now() + 37 * 3600 * 1000);
  assert.strictEqual(ctx.nestTokens_(later), null);
}

// 4. Market prices: both sources, one failing, cache, and the feed field.
{
  const ctx = load('Asia/Singapore', []);
  const reply = (code, body) => ({ getResponseCode: () => code, getContentText: () => JSON.stringify(body) });
  const coinbase = { 'BTC-USD': { last: '97532.4', open: '98720.0' }, 'ETH-USD': { last: '3412.05', open: '3341.6' } };
  const crypto = (url) => reply(200, coinbase[/products\/([A-Z-]+)\/stats/.exec(url)[1]]);
  const yahoo = { chart: { result: [{ meta: { regularMarketPrice: 71.24, chartPreviousClose: 70.0 } }] } };
  let calls = 0;
  ctx.fake.fetch = (url) => {
    calls++;
    if (url.includes('coinbase')) return crypto(url);
    if (url.includes('yahoo')) return reply(200, yahoo);
    throw new Error('unexpected ' + url);
  };
  const m = ctx.marketPrices_();
  assert.deepStrictEqual(JSON.parse(JSON.stringify(m.q)), [
    { s: 'BTC', p: 97532.4, c: -1.2 },
    { s: 'ETH', p: 3412.05, c: 2.1 },
    { s: 'WTI', p: 71.24, c: 1.8 },
  ]);
  assert.strictEqual(calls, 3);
  assert.strictEqual(ctx.fake.cacheTtl, 60);
  ctx.marketPrices_();
  assert.strictEqual(calls, 3, 'second call comes from the cache');

  // The feed carries it.
  const feed = JSON.parse(ctx.doGet({ parameter: { key: 'test-secret-123456' } }).text);
  assert.strictEqual(feed.markets.q.length, 3);

  // Yahoo down: crypto still shows. Everything down: no field at all.
  ctx.fake.cache = {};
  ctx.fake.fetch = (url) => (url.includes('coinbase') ? crypto(url) : reply(429, {}));
  assert.deepStrictEqual(Array.from(ctx.marketPrices_().q, (q) => q.s), ['BTC', 'ETH']);
  assert.match(ctx.fake.warnings.pop(), /WTI price: Error: HTTP 429/);
  ctx.fake.cache = {};
  ctx.fake.fetch = () => { throw new Error('offline'); };
  assert.strictEqual(ctx.marketPrices_(), null);
  const bare = JSON.parse(ctx.doGet({ parameter: { key: 'test-secret-123456' } }).text);
  assert.strictEqual(bare.ok, true);
  assert.strictEqual(bare.markets, undefined);
}

console.log('apps-script feed tests passed');
