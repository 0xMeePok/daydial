#pragma once
#include "model.h"
#include "settings.h"

// Background sync on core 0. Every few minutes it switches Wi-Fi on, sets the
// clock (NTP), downloads today's calendar and the next Nest alarm, then
// switches Wi-Fi off again so the photoresistor (ADC2) can be read.
namespace netsync {

void init();                        // call once, before light::begin()
void start(const Settings& s);      // starts the sync task
void requestNow();                  // sync as soon as possible
void stop();                        // wait for a running sync, then stop syncing

bool radioOn();                     // true while Wi-Fi is on
bool adcTryLock();                  // non-blocking; false while Wi-Fi is on
void adcUnlock();

uint32_t version();                 // changes whenever new data is published
void snapshot(Snapshot& out);

}  // namespace netsync
