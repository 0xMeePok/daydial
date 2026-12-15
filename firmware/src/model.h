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
  bool timeValid = false;
  bool alarmConfigured = false;
  time_t lastCalOk = 0;
  time_t lastAlarmOk = 0;
  char calError[40] = {};
  char alarmError[40] = {};
};

// Everything the UI needs, copied out of the sync task under a lock.
struct Snapshot {
  DayData day;
  DayData tomorrow;  // invalid until a feed with "tomorrow" arrives
  AlarmData alarm;
  SyncStatus status;
  int32_t utcOffsetMin = 0;  // calendar time zone offset
  uint32_t version = 0;      // bumps whenever anything above changes
};
