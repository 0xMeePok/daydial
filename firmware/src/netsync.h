#pragma once
#include "model.h"
#include "settings.h"

// Background sync on core 0. Every minute it reads the next Nest alarm; every
// 2 minutes it also sets the clock (NTP) and downloads the calendar and
// prices. Wi-Fi stays connected and is joined again only if it drops.
namespace netsync {

void init();                        // call once, before light::begin()
void start(const Settings& s);      // starts the sync task
void requestNow();                  // sync as soon as possible
void stop();                        // wait for a running sync, then stop syncing

bool radioOn();                     // true while Wi-Fi is connected

uint32_t version();                 // changes whenever new data is published
void snapshot(Snapshot& out);

}  // namespace netsync
