#pragma once
#include <stdint.h>
#include <time.h>

constexpr int kMaxEvents = 16;

struct CalEvent {
  int64_t start = 0;  // unix seconds
  int64_t end = 0;
  bool allDay = false;
  uint32_t rgb = 0x4285F4;  // 0xRRGGBB
  char title[56] = {};
};

struct DayData {
  bool valid = false;
  char date[11] = {};  // calendar-local date, "YYYY-MM-DD"
  uint8_t count = 0;
  CalEvent events[kMaxEvents];
};

struct AlarmData {
  bool known = false;   // the bridge answered (now or before a reboot)
  bool set = false;     // an upcoming alarm exists
  bool ringing = false;
  int64_t epoch = 0;    // unix seconds of the next alarm
  char label[32] = {};
};

struct SyncStatus {
  bool syncing = false;
  bool wifiFailed = false;
  uint8_t failedSyncs = 0;  // failed syncs in a row (0 after a good one)
  bool timeValid = false;
  bool alarmConfigured = false;
  time_t lastCalOk = 0;
  time_t lastAlarmOk = 0;
  char calError[40] = {};
  char alarmError[40] = {};
};

// Market prices from the calendar feed's "markets" field.
constexpr int kMaxQuotes = 4;

struct Quote {
  char symbol[6] = {};   // "BTC", "ETH", "WTI"
  double price = 0;      // USD
  float change = 0;      // 24 h change in %
  bool hasChange = false;
};

struct Markets {
  bool valid = false;
  int64_t fetched = 0;   // unix seconds, when the script got the prices
  uint8_t count = 0;
  Quote quotes[kMaxQuotes];
};

// Everything the UI needs, copied out of the sync task under a lock.
struct Snapshot {
  DayData day;
  DayData tomorrow;  // invalid until a feed with "tomorrow" arrives
  Markets markets;   // invalid until a feed with "markets" arrives
  AlarmData alarm;
  SyncStatus status;
  int32_t utcOffsetMin = 0;  // calendar time zone offset
  uint32_t version = 0;      // bumps whenever anything above changes
};
