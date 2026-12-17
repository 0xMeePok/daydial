#include "scene.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"

namespace {

using lgfx::IFont;
using lgfx::LovyanGFX;
using lgfx::textdatum_t;

constexpr int CX = 120;
constexpr int CY = 120;
constexpr int kTextR = 108;  // keep text inside this radius
constexpr time_t kMinValidTime = 1700000000;

// Colours are 0xRRGGBB. They must stay uint32_t: LovyanGFX reads a plain
// int as RGB565.
constexpr uint32_t kBlack = 0x000000;
constexpr uint32_t kWhite = 0xFFFFFF;
constexpr uint32_t kTrack = 0x1C1C1C;
constexpr uint32_t kSub = 0x9E9E9E;
constexpr uint32_t kAllDay = 0xD0D0D0;
constexpr uint32_t kDim = 0x5E5E5E;
constexpr uint32_t kRule = 0x2A2A2A;
constexpr uint32_t kAmber = 0xFFB300;
constexpr uint32_t kRed = 0xEF5350;
constexpr uint32_t kBlue = 0x42A5F5;
constexpr uint32_t kGreen = 0x4CAF50;
constexpr uint32_t kAccent = 0x9FC4E8;  // the date and event times: soft baby blue

const IFont* const kFont9 = &lgfx::fonts::FreeSans9pt7b;
const IFont* const kFont9B = &lgfx::fonts::FreeSansBold9pt7b;
const IFont* const kFont12 = &lgfx::fonts::FreeSans12pt7b;
const IFont* const kFont12B = &lgfx::fonts::FreeSansBold12pt7b;
// Agenda rows: 12 pt, a third larger than the 9 pt used elsewhere, so they
// read from about a metre away.
const IFont* const kFontRow = kFont12;
const IFont* const kFontRowB = kFont12B;
constexpr float kDateScale = 1.1f;   // the date, 10% over 9 pt
constexpr float kTitleScale = 0.9f;  // event names, 10% under the 12 pt times
constexpr int kRowHalfH = 11;

const char* const kWeekdays[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
const char* const kWeekdaysShort[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
const char* const kMonths[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                               "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};

uint32_t mix(uint32_t a, uint32_t b, float t) {
  uint32_t out = 0;
  for (int shift = 0; shift <= 16; shift += 8) {
    int x = (a >> shift) & 0xFF, y = (b >> shift) & 0xFF;
    out |= (uint32_t)lroundf(x + (y - x) * t) << shift;
  }
  return out;
}

// Draws into a band of the screen: every y is shifted by the band's origin.
struct Painter {
  LovyanGFX& g;
  int oy;
  int h;

  bool visible(int y0, int y1) const { return y1 >= oy && y0 < oy + h; }

  void circle(float x, float y, int r, uint32_t c) {
    if (visible(y - r, y + r)) g.fillCircle(lroundf(x), lroundf(y) - oy, r, c);
  }
  void rect(int x, int y, int w, int hh, uint32_t c) {
    if (visible(y, y + hh)) g.fillRect(x, y - oy, w, hh, c);
  }
  void line(float x0, float y0, float x1, float y1, uint32_t c) {
    g.drawLine(lroundf(x0), lroundf(y0) - oy, lroundf(x1), lroundf(y1) - oy, c);
  }
  void triangle(int x0, int y0, int x1, int y1, int x2, int y2, uint32_t c) {
    int top = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
    int bottom = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
    if (visible(top, bottom)) g.fillTriangle(x0, y0 - oy, x1, y1 - oy, x2, y2 - oy, c);
  }
  // Dial arc between two dial angles in degrees (0 = top, clockwise).
  void ring(int r0, int r1, float d0, float d1, uint32_t c) {
    g.fillArc(CX, CY - oy, r0, r1, d0 - 90.0f, d1 - 90.0f, c);
  }
  // Text scale for width() and text(): the fonts come in 9 and 12 pt only,
  // so in-between sizes are those fonts scaled.
  float scale = 1.0f;

  int width(const char* s, const IFont* f) {
    g.setFont(f);
    g.setTextSize(scale);
    return g.textWidth(s);
  }
  void text(const char* s, int x, int y, const IFont* f, uint32_t c,
            textdatum_t d = textdatum_t::middle_center) {
    if (!visible(y - 24, y + 24)) return;
    g.setFont(f);
    g.setTextSize(scale);
    g.setTextDatum(d);
    g.setTextColor(c);
    g.drawString(s, x, y - oy);
  }
};

struct Local {
  int year, mon, mday, wday, hour, min, sec;
  int64_t midnightUtc;  // unix time of local 00:00 today
};

Local toLocal(time_t utc, int32_t offsetMin) {
  time_t t = (time_t)((int64_t)utc + (int64_t)offsetMin * 60);
  struct tm tm;
  gmtime_r(&t, &tm);
  Local l{tm.tm_year + 1900, tm.tm_mon, tm.tm_mday, tm.tm_wday, tm.tm_hour, tm.tm_min, tm.tm_sec, 0};
  l.midnightUtc = (int64_t)utc - (tm.tm_hour * 3600 + tm.tm_min * 60 + tm.tm_sec);
  return l;
}

// "YYYY-MM-DD", as the calendar feed writes dates.
void isoDate(const Local& t, char* out, size_t n) {
  snprintf(out, n, "%04u-%02u-%02u", (unsigned)t.year % 10000u, (unsigned)(t.mon + 1) % 100u,
           (unsigned)t.mday % 100u);
}

void formatHM(int h, int m, bool h24, bool suffix, char* out, size_t n) {
  if (h24) {
    snprintf(out, n, "%02d:%02d", h, m);
    return;
  }
  int h12 = h % 12 ? h % 12 : 12;
  if (suffix) {
    snprintf(out, n, "%d:%02d%s", h12, m, h < 12 ? "am" : "pm");
  } else {
    snprintf(out, n, "%d:%02d", h12, m);
  }
}

// Width available for a line of text centred at y with the given half height.
int chord(int y, int halfH) {
  int dy = abs(y - CY) + halfH;
  if (dy >= kTextR) return 0;
  return 2 * (int)sqrtf((float)(kTextR * kTextR - dy * dy));
}

// Copies src to out, shortened with ".." so it fits in maxW pixels.
void fit(Painter& p, const IFont* f, const char* src, int maxW, char* out, size_t n) {
  strlcpy(out, src, n);
  if (p.width(out, f) <= maxW) return;
  size_t len = strlen(out);
  char tmp[72];
  while (len > 0) {
    out[--len] = 0;
    while (len > 0 && out[len - 1] == ' ') out[--len] = 0;
    snprintf(tmp, sizeof tmp, "%s..", out);
    if (p.width(tmp, f) <= maxW) {
      strlcpy(out, tmp, n);
      return;
    }
  }
  out[0] = 0;
}

void bell(Painter& p, int x, int y, uint32_t c) {
  p.circle(x, y - 8, 1, c);
  p.circle(x, y - 2, 5, c);
  p.rect(x - 5, y - 2, 11, 6, c);
  p.rect(x - 7, y + 3, 15, 2, c);
  p.circle(x, y + 7, 2, c);
}

// ---- text -----------------------------------------------------------------

// The alarm sits at the bottom of the circle, where the line is short.
void drawAlarm(Painter& p, const SceneInput& in, const Local& now, bool clockOk) {
  constexpr int y = 196;
  const Snapshot& s = *in.snap;
  const AlarmData& al = s.alarm;

  char main[16] = "--:--";
  char extra[20] = "";
  uint32_t iconColor = kDim, mainColor = kDim;
  const IFont* mainFont = kFont9B;

  bool upcoming = al.known && al.set && clockOk && al.epoch >= in.now - 15 * 60;
  if (upcoming) {
    Local a = toLocal((time_t)al.epoch, s.utcOffsetMin);
    formatHM(a.hour, a.min, in.clock24h, !in.clock24h, main, sizeof main);
    if (al.ringing || (al.epoch <= in.now && al.epoch > in.now - 60)) {
      strlcpy(extra, "now", sizeof extra);
      iconColor = mainColor = in.blinkOn ? kAmber : mix(kAmber, kBlack, 0.6f);
    } else {
      iconColor = mainColor = kAmber;
      int64_t secs = al.epoch - in.now;
      if (secs < 3600) {
        snprintf(extra, sizeof extra, "in %dm", (int)((secs + 59) / 60));
      } else if (secs < 86400) {  // whole hours: the bottom line is short
        snprintf(extra, sizeof extra, "in %dh", (int)((secs + 1800) / 3600));
      } else {
        strlcpy(extra, kWeekdaysShort[a.wday], sizeof extra);
      }
    }
  } else if (al.known && !al.set) {
    strlcpy(main, "No alarm", sizeof main);
    mainFont = kFont9;
    iconColor = mainColor = kSub;
  }

  int wMain = p.width(main, mainFont);
  int wExtra = extra[0] ? p.width(extra, kFont9) : 0;
  int total = 15 + 7 + wMain + (wExtra ? 8 + wExtra : 0);
  if (wExtra && total > chord(y, 8) - 4) {  // too wide: keep the time, drop "in ..."
    total -= 8 + wExtra;
    wExtra = 0;
  }
  int x = CX - total / 2;
  bell(p, x + 7, y - 1, iconColor);
  x += 15 + 7;
  p.text(main, x, y, mainFont, mainColor, textdatum_t::middle_left);
  if (wExtra) p.text(extra, x + wMain + 8, y, kFont9, kSub, textdatum_t::middle_left);
}

struct Row {
  const CalEvent* ev;
  bool current;
};

void drawEventRow(Painter& p, int y, const Row& r, const SceneInput& in) {
  const CalEvent& ev = *r.ev;
  char timeBuf[12] = "";
  uint32_t timeColor = kAccent, titleColor = kWhite;
  const IFont* timeFont = kFontRow;
  const IFont* titleFont = kFontRow;
  if (ev.allDay) {
    titleColor = kAllDay;
  } else if (r.current) {
    strlcpy(timeBuf, "now", sizeof timeBuf);
    timeColor = kWhite;
    timeFont = kFontRowB;
    titleFont = kFontRowB;
  } else {
    Local t = toLocal((time_t)ev.start, in.snap->utcOffsetMin);
    formatHM(t.hour, t.min, in.clock24h, !in.clock24h, timeBuf, sizeof timeBuf);
  }

  constexpr int kGap = 7;
  int maxW = chord(y, kRowHalfH) - 8;
  int wTime = timeBuf[0] ? p.width(timeBuf, timeFont) : 0;
  int avail = maxW - (wTime ? wTime + kGap : 0);
  if (wTime && avail < 66) {  // narrow row: the title matters more
    wTime = 0;
    avail = maxW;
  }
  char title[64];
  p.scale = kTitleScale;
  fit(p, titleFont, ev.title[0] ? ev.title : "(no title)", avail, title, sizeof title);
  int wTitle = p.width(title, titleFont);
  p.scale = 1.0f;
  int total = (wTime ? wTime + kGap : 0) + wTitle;
  int x = CX - total / 2;
  if (wTime) {
    p.text(timeBuf, x, y, timeFont, timeColor, textdatum_t::middle_left);
    x += wTime + kGap;
  }
  p.scale = kTitleScale;
  p.text(title, x, y, titleFont, titleColor, textdatum_t::middle_left);
  p.scale = 1.0f;
}

constexpr int kRowY[4] = {91, 118, 145, 172};
constexpr int kRows = 4;

void drawNote(Painter& p, int y, const char* msg, uint32_t c) {
  char buf[64];
  fit(p, kFontRow, msg, chord(y, kRowHalfH) - 8, buf, sizeof buf);
  p.text(buf, CX, y, kFontRow, c);
}

// Word-wraps msg over the rows starting at `row`; the last row gets "..".
void drawWrapped(Painter& p, int row, const char* msg, uint32_t c) {
  const char* rest = msg;
  while (*rest && row < kRows) {
    while (*rest == ' ') ++rest;
    int maxW = chord(kRowY[row], kRowHalfH) - 8;
    char line[64] = "";
    size_t take = 0;  // bytes of rest that fit on this line
    for (size_t i = 0;; ++i) {
      if (rest[i] == ' ' || rest[i] == 0) {
        char tmp[64];
        size_t n = i < sizeof tmp - 1 ? i : sizeof tmp - 1;
        memcpy(tmp, rest, n);
        tmp[n] = 0;
        if (p.width(tmp, kFontRow) > maxW) break;
        take = i;
        strlcpy(line, tmp, sizeof line);
        if (rest[i] == 0) break;
      }
    }
    if (take == 0 || row == kRows - 1) {  // one long word, or out of rows
      drawNote(p, kRowY[row], rest, c);
      return;
    }
    p.text(line, CX, kRowY[row], kFontRow, c);
    rest += take;
    ++row;
  }
}

void drawAgenda(Painter& p, const SceneInput& in, const Local& now, bool clockOk) {
  const Snapshot& s = *in.snap;
  const SyncStatus& st = s.status;

  if (!s.day.valid) {
    if (st.wifiFailed) {
      drawNote(p, kRowY[0], "Wi-Fi offline", kRed);
      drawNote(p, kRowY[1], "retrying in a minute", kSub);
    } else if (st.calError[0]) {
      const char* detail = st.calError;
      if (strncmp(detail, "Calendar: ", 10) == 0) detail += 10;
      drawNote(p, kRowY[0], "Calendar error", kRed);
      drawWrapped(p, 1, detail, kSub);
    } else {
      drawNote(p, kRowY[0], st.syncing ? "Syncing calendar..." : "Waiting for Wi-Fi...", kSub);
    }
    return;
  }

  char today[11];
  isoDate(now, today, sizeof today);
  bool sameDay = !clockOk || strcmp(today, s.day.date) == 0;

  // Order: what is happening now, then all-day events, then what is next.
  Row rows[kMaxEvents];
  int n = 0, timedLeft = 0;
  for (int i = 0; i < s.day.count; ++i) {
    const CalEvent& ev = s.day.events[i];
    if (!ev.allDay && clockOk && ev.start <= in.now && ev.end > in.now) rows[n++] = {&ev, true};
  }
  for (int i = 0; i < s.day.count; ++i) {
    const CalEvent& ev = s.day.events[i];
    if (ev.allDay && sameDay) rows[n++] = {&ev, false};
  }
  for (int i = 0; i < s.day.count; ++i) {
    const CalEvent& ev = s.day.events[i];
    if (ev.allDay || (clockOk && ev.end <= in.now)) continue;
    ++timedLeft;
    if (!(clockOk && ev.start <= in.now)) rows[n++] = {&ev, false};
  }

  int shown = n <= kRows ? n : kRows - 1;
  for (int i = 0; i < shown; ++i) drawEventRow(p, kRowY[i], rows[i], in);
  if (n > kRows) {
    char more[24];
    snprintf(more, sizeof more, "+%d more", n - shown);
    drawNote(p, kRowY[kRows - 1], more, kSub);
  } else if (timedLeft == 0 && n < kRows) {
    bool hadTimed = false;
    for (int i = 0; i < s.day.count; ++i) hadTimed |= !s.day.events[i].allDay;
    if (hadTimed && sameDay) {
      drawNote(p, kRowY[n], "Nothing else today", kSub);
    } else if (n == 0) {
      drawNote(p, kRowY[0], "No events today", kSub);
    }
  }
}

// Pages that take turns under the alarm, kAgendaPageS seconds each.
enum Page { kTodayOnly = -1, kToday = 0, kTomorrow = 1, kMarkets = 2 };

Page agendaPage(const SceneInput& in, const Local& now, bool clockOk) {
  const Snapshot& s = *in.snap;
  if (!clockOk || !s.day.valid) return kTodayOnly;
  Page pages[3];
  int n = 0;
  pages[n++] = kToday;
  char today[11];
  isoDate(now, today, sizeof today);
  // Past midnight, before the next sync, "tomorrow" is today: skip it.
  if (s.tomorrow.valid && strcmp(s.tomorrow.date, today) > 0) pages[n++] = kTomorrow;
  if (s.markets.valid) pages[n++] = kMarkets;
  if (n == 1) return kTodayOnly;
  return pages[(in.now / cfg::kAgendaPageS) % n];
}

// The divider above the agenda; it names the page when there are several.
void drawAgendaHeader(Painter& p, Page page) {
  constexpr int y = 63, kHalf = 60, kGap = 7;
  if (page == kTodayOnly) {
    p.rect(CX - 48, y, 96, 1, kRule);
    return;
  }
  if (page == kMarkets) {  // the prices speak for themselves
    p.rect(CX - 48, y, 96, 1, kRule);
    return;
  }
  const char* label = page == kTomorrow ? "Tomorrow" : "Today";
  int w = p.width(label, kFont9);
  int len = kHalf - w / 2 - kGap;
  p.rect(CX - kHalf, y, len, 1, kRule);
  p.rect(CX + w / 2 + kGap, y, len, 1, kRule);
  p.text(label, CX, y, kFont9, page == kToday ? kSub : kAllDay);
}

// Symbol colours on the prices page.
uint32_t symbolColor(const char* sym) {
  if (strcmp(sym, "BTC") == 0) return 0xF7931A;  // Bitcoin orange
  if (strcmp(sym, "ETH") == 0) return 0xB39DDB;  // light purple
  return kSub;                                   // WTI and anything else: grey
}

// "$97,532" from 1000 up, "$71.24" below.
void formatPrice(double v, char* out, size_t n) {
  if (v < 1000) {
    snprintf(out, n, "$%.2f", v);
    return;
  }
  char digits[16];
  snprintf(digits, sizeof digits, "%lld", (long long)llround(v));
  size_t len = strlen(digits), j = 0;
  char buf[24];
  buf[j++] = '$';
  for (size_t i = 0; i < len && j < sizeof buf - 2; ++i) {
    buf[j++] = digits[i];
    size_t left = len - 1 - i;
    if (left > 0 && left % 3 == 0) buf[j++] = ',';
  }
  buf[j] = 0;
  strlcpy(out, buf, n);
}

// One row per quote in three columns that line up: symbol, price (right
// aligned), and a green up or red down arrow with the 24-hour change.
void drawMarkets(Painter& p, const SceneInput& in) {
  const Markets& m = in.snap->markets;
  int n = m.count < kRows ? m.count : kRows;
  char price[kMaxQuotes][16], change[kMaxQuotes][12];
  int wSym = 0, wPrice = 0, wChange = 0, maxW = 240;
  for (int i = 0; i < n; ++i) {
    const Quote& q = m.quotes[i];
    formatPrice(q.price, price[i], sizeof price[i]);
    change[i][0] = 0;
    if (q.hasChange) snprintf(change[i], sizeof change[i], "%.1f%%", fabsf(q.change));
    int ws = p.width(q.symbol, kFont9B), wp = p.width(price[i], kFontRow);
    wSym = ws > wSym ? ws : wSym;
    wPrice = wp > wPrice ? wp : wPrice;
    int cw = chord(kRowY[i], kRowHalfH) - 8;
    maxW = cw < maxW ? cw : maxW;
  }
  constexpr int kGap = 8, kArrow = 11, kArrowGap = 4;
  // The change in the row font if it fits, else the small one.
  const IFont* changeFont = kFontRow;
  for (int pass = 0; pass < 2; ++pass) {
    wChange = 0;
    for (int i = 0; i < n; ++i) {
      int w = change[i][0] ? p.width(change[i], changeFont) : 0;
      wChange = w > wChange ? w : wChange;
    }
    int total = wSym + kGap + wPrice + (wChange ? kGap + kArrow + kArrowGap + wChange : 0);
    if (total <= maxW) break;
    changeFont = kFont9B;
  }
  int total = wSym + kGap + wPrice + (wChange ? kGap + kArrow + kArrowGap + wChange : 0);
  int x = CX - total / 2;
  for (int i = 0; i < n; ++i) {
    const Quote& q = m.quotes[i];
    int y = kRowY[i];
    p.text(q.symbol, x, y, kFont9B, symbolColor(q.symbol), textdatum_t::middle_left);
    int xp = x + wSym + kGap + wPrice;
    p.text(price[i], xp, y, kFontRow, kWhite, textdatum_t::middle_right);
    if (!change[i][0]) continue;
    int xa = xp + kGap;
    bool flat = fabsf(q.change) < 0.05f;
    bool up = q.change > 0;
    uint32_t c = flat ? kSub : (up ? kGreen : kRed);
    if (flat) {
      p.rect(xa, y - 1, kArrow, 3, c);
    } else if (up) {
      p.triangle(xa, y + 5, xa + kArrow - 1, y + 5, xa + kArrow / 2, y - 6, c);
    } else {
      p.triangle(xa, y - 5, xa + kArrow - 1, y - 5, xa + kArrow / 2, y + 6, c);
    }
    p.text(change[i], xa + kArrow + kArrowGap, y, changeFont, c, textdatum_t::middle_left);
  }
}

void drawTomorrow(Painter& p, const SceneInput& in) {
  const DayData& d = in.snap->tomorrow;
  if (d.count == 0) {
    drawNote(p, kRowY[0], "No events tomorrow", kSub);
    return;
  }
  int shown = d.count <= kRows ? d.count : kRows - 1;
  for (int i = 0; i < shown; ++i) drawEventRow(p, kRowY[i], Row{&d.events[i], false}, in);
  if (d.count > kRows) {
    char more[24];
    snprintf(more, sizeof more, "+%d more", d.count - shown);
    drawNote(p, kRowY[kRows - 1], more, kSub);
  }
}

// The status dot at the bottom. With a label (the prices page's "Updated
// 14:31"), the two move up to the free fourth row, where the line is wide
// enough, with the dot just left of the label.
void drawStatusDot(Painter& p, const SceneInput& in, const char* label = nullptr) {
  constexpr int kR = 3, kGap = 6;
  const int y = label && *label ? kRowY[kRows - 1] : 222;
  const SyncStatus& st = in.snap->status;
  uint32_t c = 0;
  if (st.syncing) {
    c = kBlue;
  } else if ((st.wifiFailed || st.calError[0]) && st.failedSyncs >= cfg::kRedAfterFailures) {
    c = kRed;
  } else if (st.lastCalOk && in.now - st.lastCalOk > (time_t)cfg::kStaleAfterS) {
    c = kAmber;
  }
  if (label && *label && c == kBlue) c = 0;  // no syncing dot beside "Updated"
  if (!label || !*label) {
    if (c) p.circle(CX, y, kR, c);
    return;
  }
  int w = p.width(label, kFont9);
  int total = w + (c ? 2 * kR + kGap : 0);
  int x = CX - total / 2;
  if (c) {
    p.circle(x + kR, y, kR, c);
    x += 2 * kR + kGap;
  }
  p.text(label, x, y, kFont9, kDim, textdatum_t::middle_left);
}

// "Updated 14:31": when the prices on screen were fetched.
void pricesUpdated(const SceneInput& in, char* out, size_t n) {
  out[0] = 0;
  const Markets& m = in.snap->markets;
  if (m.fetched <= kMinValidTime) return;
  Local t = toLocal((time_t)m.fetched, in.snap->utcOffsetMin);
  char hm[12];
  formatHM(t.hour, t.min, in.clock24h, !in.clock24h, hm, sizeof hm);
  snprintf(out, n, "Updated %s", hm);
}

}  // namespace

void drawScene(LovyanGFX& dst, int originY, const SceneInput& in) {
  Painter p{dst, originY, dst.height()};
  bool clockOk = in.now > kMinValidTime;
  Local now = toLocal(in.now, in.snap->utcOffsetMin);

  if (clockOk) {
    char date[24];
    snprintf(date, sizeof date, "%s %d %s", kWeekdays[now.wday], now.mday, kMonths[now.mon]);
    p.scale = kDateScale;
    p.text(date, CX, 39, kFont9, kAccent);
    p.scale = 1.0f;
  }
  drawAlarm(p, in, now, clockOk);
  Page page = agendaPage(in, now, clockOk);
  drawAgendaHeader(p, page);
  if (page == kTomorrow) {
    drawTomorrow(p, in);
  } else if (page == kMarkets) {
    drawMarkets(p, in);
  } else {
    drawAgenda(p, in, now, clockOk);
  }
  char updated[24] = "";
  if (page == kMarkets) pricesUpdated(in, updated, sizeof updated);
  drawStatusDot(p, in, updated);
}

void drawSetupScene(LovyanGFX& dst, int originY, const char* apName, bool firstTime) {
  Painter p{dst, originY, dst.height()};
  p.ring(118, 114, 0, 360, mix(kAmber, kBlack, 0.55f));
  p.text(firstTime ? "DayDial setup" : "Settings", CX, 62, kFont12B, kWhite);
  p.text("On your phone, join", CX, 96, kFont9, kSub);
  p.text("this Wi-Fi network:", CX, 116, kFont9, kSub);
  p.text(apName, CX, 142, kFont12B, kAmber);
  p.text("then open 192.168.4.1", CX, 170, kFont9, kSub);
  p.text("if no page pops up", CX, 190, kFont9, kDim);
}

void drawMessageScene(LovyanGFX& dst, int originY, const char* title, const char* line1,
                      const char* line2) {
  Painter p{dst, originY, dst.height()};
  p.ring(118, 114, 0, 360, kTrack);
  p.text(title, CX, 100, kFont12B, kWhite);
  if (line1) p.text(line1, CX, 132, kFont9, kSub);
  if (line2) p.text(line2, CX, 154, kFont9, kSub);
}
