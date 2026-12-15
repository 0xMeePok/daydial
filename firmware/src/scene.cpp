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
constexpr int kTextR = 108;  // keep text inside this radius (ring starts at 110)
constexpr time_t kMinValidTime = 1700000000;
constexpr float kRad = 3.14159265f / 180.0f;

// Colours are 0xRRGGBB. They must stay uint32_t: LovyanGFX reads a plain
// int as RGB565.
constexpr uint32_t kBlack = 0x000000;
constexpr uint32_t kWhite = 0xFFFFFF;
constexpr uint32_t kTrack = 0x1C1C1C;
constexpr uint32_t kElapsed = 0x3C3C3C;
constexpr uint32_t kTick = 0x8A8A8A;
constexpr uint32_t kSub = 0x9E9E9E;
constexpr uint32_t kAllDay = 0xD0D0D0;
constexpr uint32_t kDim = 0x5E5E5E;
constexpr uint32_t kRule = 0x2A2A2A;
constexpr uint32_t kAmber = 0xFFB300;
constexpr uint32_t kRed = 0xEF5350;
constexpr uint32_t kBlue = 0x42A5F5;

const IFont* const kFont9 = &lgfx::fonts::FreeSans9pt7b;
const IFont* const kFont9B = &lgfx::fonts::FreeSansBold9pt7b;
const IFont* const kFont12B = &lgfx::fonts::FreeSansBold12pt7b;
const IFont* const kFontClock = &lgfx::fonts::FreeSansBold24pt7b;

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
  // Dial arc between two dial angles in degrees (0 = top, clockwise).
  void ring(int r0, int r1, float d0, float d1, uint32_t c) {
    g.fillArc(CX, CY - oy, r0, r1, d0 - 90.0f, d1 - 90.0f, c);
  }
  int width(const char* s, const IFont* f) {
    g.setFont(f);
    return g.textWidth(s);
  }
  void text(const char* s, int x, int y, const IFont* f, uint32_t c,
            textdatum_t d = textdatum_t::middle_center) {
    if (!visible(y - 24, y + 24)) return;
    g.setFont(f);
    g.setTextColor(c);
    g.setTextDatum(d);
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

// ---- 24-hour ring: day progress, events, alarm, now ------------------------

void drawRing(Painter& p, const SceneInput& in, const Local& now, bool clockOk) {
  const Snapshot& s = *in.snap;
  p.ring(116, 112, 0, 360, kTrack);
  float nowMin = clockOk ? now.hour * 60 + now.min + now.sec / 60.0f : 0;
  if (nowMin >= 2) p.ring(116, 112, 0, nowMin / 4.0f, kElapsed);  // 4 min per degree
  for (int h = 0; h < 24; h += 6) p.ring(118, 110, h * 15 - 0.8f, h * 15 + 0.8f, kTick);
  if (!clockOk) return;

  if (s.day.valid) {
    for (int i = 0; i < s.day.count; ++i) {
      const CalEvent& ev = s.day.events[i];
      if (ev.allDay) continue;
      float m0 = (ev.start - now.midnightUtc) / 60.0f;
      float m1 = (ev.end - now.midnightUtc) / 60.0f;
      if (m0 < 0) m0 = 0;
      if (m1 > 1440) m1 = 1440;
      if (m1 <= m0) continue;
      if (m1 - m0 < 8) m1 = m0 + 8;  // keep short events visible
      uint32_t c = ev.end <= in.now ? mix(ev.rgb, kBlack, 0.6f) : ev.rgb;
      p.ring(118, 110, m0 / 4.0f, m1 / 4.0f, c);
    }
  }

  const AlarmData& al = s.alarm;
  if (al.known && al.set && al.epoch >= in.now && al.epoch < in.now + 86400) {
    Local a = toLocal((time_t)al.epoch, s.utcOffsetMin);
    float ang = ((a.hour * 60 + a.min) / 4.0f - 90) * kRad;
    float x = CX + cosf(ang) * 114, y = CY + sinf(ang) * 114;
    p.circle(x, y, 6, kBlack);
    p.circle(x, y, 4, kAmber);
  }

  float ang = (nowMin / 4.0f - 90) * kRad;
  float x = CX + cosf(ang) * 114, y = CY + sinf(ang) * 114;
  p.circle(x, y, 6, kBlack);
  p.circle(x, y, 4, kWhite);
}

// ---- centre ---------------------------------------------------------------

void drawClock(Painter& p, const SceneInput& in, const Local& now, bool clockOk) {
  constexpr int y = 73;
  if (!clockOk) {
    p.text("-- --", CX, y, kFontClock, kDim);
    return;
  }
  char hm[8];
  formatHM(now.hour, now.min, in.clock24h, false, hm, sizeof hm);
  if (in.clock24h) {
    p.text(hm, CX, y, kFontClock, kWhite);
    return;
  }
  const char* suffix = now.hour < 12 ? "AM" : "PM";
  int w = p.width(hm, kFontClock), ws = p.width(suffix, kFont9B);
  int x = CX - (w + 4 + ws) / 2;
  p.text(hm, x, y, kFontClock, kWhite, textdatum_t::middle_left);
  p.text(suffix, x + w + 4, y + 9, kFont9B, kSub, textdatum_t::middle_left);
}

void drawAlarm(Painter& p, const SceneInput& in, const Local& now, bool clockOk) {
  constexpr int y = 105;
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
      strlcpy(extra, "ALARM", sizeof extra);
      iconColor = mainColor = in.blinkOn ? kAmber : mix(kAmber, kBlack, 0.6f);
    } else {
      iconColor = mainColor = kAmber;
      int64_t secs = al.epoch - in.now;
      if (secs < 3600) {
        snprintf(extra, sizeof extra, "in %dm", (int)((secs + 59) / 60));
      } else if (secs < 86400) {
        int mins = (int)((secs + 59) / 60);
        snprintf(extra, sizeof extra, "in %dh %02dm", mins / 60, mins % 60);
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
  uint32_t timeColor = kSub, titleColor = kWhite;
  const IFont* timeFont = kFont9;
  const IFont* titleFont = kFont9;
  if (ev.allDay) {
    titleColor = kAllDay;
  } else if (r.current) {
    strlcpy(timeBuf, "now", sizeof timeBuf);
    timeColor = mix(ev.rgb, kWhite, 0.35f);
    timeFont = kFont9B;
    titleFont = kFont9B;
  } else {
    Local t = toLocal((time_t)ev.start, in.snap->utcOffsetMin);
    formatHM(t.hour, t.min, in.clock24h, !in.clock24h, timeBuf, sizeof timeBuf);
  }

  constexpr int kDot = 8, kGap = 6;
  int maxW = chord(y, 8) - 8;
  int wTime = timeBuf[0] ? p.width(timeBuf, timeFont) : 0;
  int avail = maxW - kDot - kGap - (wTime ? wTime + kGap : 0);
  if (wTime && avail < 56) {  // narrow bottom row: the title matters more
    wTime = 0;
    avail = maxW - kDot - kGap;
  }
  char title[64];
  fit(p, titleFont, ev.title[0] ? ev.title : "(no title)", avail, title, sizeof title);
  int total = kDot + kGap + (wTime ? wTime + kGap : 0) + p.width(title, titleFont);
  int x = CX - total / 2;
  p.circle(x + kDot / 2, y, 4, ev.rgb);
  x += kDot + kGap;
  if (wTime) {
    p.text(timeBuf, x, y, timeFont, timeColor, textdatum_t::middle_left);
    x += wTime + kGap;
  }
  p.text(title, x, y, titleFont, titleColor, textdatum_t::middle_left);
}

constexpr int kRowY[4] = {139, 160, 181, 202};
constexpr int kRows = 4;

void drawNote(Painter& p, int y, const char* msg, uint32_t c) {
  char buf[64];
  fit(p, kFont9, msg, chord(y, 8) - 8, buf, sizeof buf);
  p.text(buf, CX, y, kFont9, c);
}

// Word-wraps msg over the rows starting at `row`; the last row gets "..".
void drawWrapped(Painter& p, int row, const char* msg, uint32_t c) {
  const char* rest = msg;
  while (*rest && row < kRows) {
    while (*rest == ' ') ++rest;
    int maxW = chord(kRowY[row], 8) - 8;
    char line[64] = "";
    size_t take = 0;  // bytes of rest that fit on this line
    for (size_t i = 0;; ++i) {
      if (rest[i] == ' ' || rest[i] == 0) {
        char tmp[64];
        size_t n = i < sizeof tmp - 1 ? i : sizeof tmp - 1;
        memcpy(tmp, rest, n);
        tmp[n] = 0;
        if (p.width(tmp, kFont9) > maxW) break;
        take = i;
        strlcpy(line, tmp, sizeof line);
        if (rest[i] == 0) break;
      }
    }
    if (take == 0 || row == kRows - 1) {  // one long word, or out of rows
      drawNote(p, kRowY[row], rest, c);
      return;
    }
    p.text(line, CX, kRowY[row], kFont9, c);
    rest += take;
    ++row;
  }
}

void drawAgenda(Painter& p, const SceneInput& in, const Local& now, bool clockOk) {
  const Snapshot& s = *in.snap;
  const SyncStatus& st = s.status;

  if (!s.day.valid) {
    if (st.wifiFailed) {
      drawNote(p, kRowY[0], "Wi-Fi not connected", kRed);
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

// Agenda page: -1 = today only (no tomorrow data yet), 0 = today, 1 = tomorrow.
int agendaPage(const SceneInput& in, const Local& now, bool clockOk) {
  const Snapshot& s = *in.snap;
  if (!clockOk || !s.day.valid || !s.tomorrow.valid) return -1;
  char today[11];
  isoDate(now, today, sizeof today);
  if (strcmp(s.tomorrow.date, today) <= 0) return -1;  // past midnight, before the next sync
  return (int)((in.now / cfg::kAgendaPageS) % 2);
}

// The divider under the alarm; it names the page when there are two.
void drawAgendaHeader(Painter& p, int page) {
  constexpr int y = 122, kHalf = 60, kGap = 7;
  if (page < 0) {
    p.rect(CX - 48, y, 96, 1, kRule);
    return;
  }
  const char* label = page ? "Tomorrow" : "Today";
  int w = p.width(label, kFont9);
  int len = kHalf - w / 2 - kGap;
  p.rect(CX - kHalf, y, len, 1, kRule);
  p.rect(CX + w / 2 + kGap, y, len, 1, kRule);
  p.text(label, CX, y, kFont9, page ? kAllDay : kSub);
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

void drawStatusDot(Painter& p, const SceneInput& in) {
  const SyncStatus& st = in.snap->status;
  uint32_t c = 0;
  if (st.syncing) {
    c = kBlue;
  } else if (st.wifiFailed || st.calError[0]) {
    c = kRed;
  } else if (st.lastCalOk && in.now - st.lastCalOk > (time_t)cfg::kStaleAfterS) {
    c = kAmber;
  }
  if (c) p.circle(CX, 222, 3, c);
}

}  // namespace

void drawScene(LovyanGFX& dst, int originY, const SceneInput& in) {
  Painter p{dst, originY, dst.height()};
  bool clockOk = in.now > kMinValidTime;
  Local now = toLocal(in.now, in.snap->utcOffsetMin);

  drawRing(p, in, now, clockOk);
  if (clockOk) {
    char date[24];
    snprintf(date, sizeof date, "%s %d %s", kWeekdays[now.wday], now.mday, kMonths[now.mon]);
    p.text(date, CX, 39, kFont9, kSub);
  }
  drawClock(p, in, now, clockOk);
  drawAlarm(p, in, now, clockOk);
  int page = agendaPage(in, now, clockOk);
  drawAgendaHeader(p, page);
  if (page == 1) {
    drawTomorrow(p, in);
  } else {
    drawAgenda(p, in, now, clockOk);
  }
  drawStatusDot(p, in);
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
