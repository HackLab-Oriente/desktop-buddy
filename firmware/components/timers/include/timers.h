#pragma once
// Countdowns, and the time nobody has been here. It knows nothing of Claude or of
// the screen: it counts and says so on the bus.
//
// Consumes: touch.down · nfc.tag · voice.listening · brain.owner  (somebody is here)
// Emits:    timer.done   (how long it was, in seconds: "600")
//           timer.idle   (nobody for five minutes)
//           timer.active (somebody again, after a timer.idle)
//
// Nothing is kept in flash: a restart loses the countdowns.

#include <cstdint>
#include <vector>

#include "timer_set.h"

namespace buddy {

// After bus_start(). False if there is no memory for it, and then none can be added.
//
// `done` is called for each one that ends, before its event: a full bus drops events,
// and this is the one its owner is waiting for. It runs on esp_timer's task, so it
// must be quick.
bool timers_start(void (*done)(uint32_t seconds));

// The id, or 0 if it cannot be counted: too many, too long, or no memory at the
// start. From any task, like the rest.
uint32_t timers_add(uint32_t seconds);
bool timers_cancel(uint32_t id);
void timers_clear();
std::vector<TimerInfo> timers_list();

}  // namespace buddy
