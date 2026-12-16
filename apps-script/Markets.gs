/**
 * Market prices for the display's third page, served with the calendar feed.
 *
 * No API keys or accounts: Coinbase's public market stats for Bitcoin and
 * Ethereum (CoinGecko refuses Google's servers), and Yahoo Finance's chart API for WTI crude oil (the front-month NYMEX
 * future, CL=F). Prices are cached for MARKETS_CACHE_S seconds. A source that
 * fails is left out and the others still show.
 *
 * Adds to the feed:
 *   markets: { t (unix seconds fetched),
 *              q: [{ s (symbol), p (price in USD), c (24 h change in %, or null) }] }
 */

const MARKETS_CACHE_S = 60;

function marketPrices_() {
  let cache = null;
  try {
    cache = CacheService.getScriptCache();
    const hit = cache.get('markets');
    if (hit) return JSON.parse(hit);
  } catch (err) {
    cache = null;  // no cache today: fetch every time
  }
  const quotes = [];
  try {
    quotes.push.apply(quotes, cryptoQuotes_());
  } catch (err) {
    console.warn('crypto prices: ' + err);
  }
  try {
    quotes.push(wtiQuote_());
  } catch (err) {
    console.warn('WTI price: ' + err);
  }
  if (!quotes.length) return null;
  const out = { t: Math.floor(Date.now() / 1000), q: quotes };
  if (cache) cache.put('markets', JSON.stringify(out), MARKETS_CACHE_S);
  return out;
}

function cryptoQuotes_() {
  return [['BTC', 'BTC-USD'], ['ETH', 'ETH-USD']].map(function (pair) {
    const res = UrlFetchApp.fetch(
        'https://api.exchange.coinbase.com/products/' + pair[1] + '/stats',
        { muteHttpExceptions: true, headers: { 'User-Agent': 'DayDial' } });
    if (res.getResponseCode() !== 200) throw new Error(pair[0] + ' HTTP ' + res.getResponseCode());
    const stats = JSON.parse(res.getContentText());
    const last = parseFloat(stats.last), open = parseFloat(stats.open);  // open: 24 h ago
    if (!(last > 0)) throw new Error('no ' + pair[0] + ' price');
    return { s: pair[0], p: last, c: open > 0 ? round1_((last / open - 1) * 100) : null };
  });
}

function wtiQuote_() {
  const res = UrlFetchApp.fetch(
      'https://query1.finance.yahoo.com/v8/finance/chart/CL=F?range=1d&interval=1d',
      { muteHttpExceptions: true });
  if (res.getResponseCode() !== 200) throw new Error('HTTP ' + res.getResponseCode());
  const meta = JSON.parse(res.getContentText()).chart.result[0].meta;
  const price = meta.regularMarketPrice;
  if (typeof price !== 'number') throw new Error('no price');
  const prev = meta.chartPreviousClose || meta.previousClose;
  const change = typeof meta.regularMarketChangePercent === 'number'
      ? meta.regularMarketChangePercent
      : (prev ? (price / prev - 1) * 100 : null);
  return { s: 'WTI', p: price, c: round1_(change) };
}

function round1_(x) {
  return typeof x === 'number' && isFinite(x) ? Math.round(x * 10) / 10 : null;
}
