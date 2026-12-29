#pragma once
// What the owner asked to be told at an hour of some day. They survive a restart: in
// NVS and not in /flash, as the notes and for the same reasons (notes.h). One whose
// hour passed with the buddy off is told when it is back and knows what time it is.
//
// What they say does not go by the bus, which every pack can hear.
//
// Emits: timer.reminder (some are due; which ones, is not said)

#include <cstdint>
#include <string>
#include <vector>

#include "wall_time.h"

namespace buddy {

struct Reminder {
  uint32_t id;
  WallMinutes when;
  std::string text;
};

enum class ReminderResult {
  kSaved,      // also when it was there already
  kBad,        // empty, too long, or not plain text
  kPast,       // that hour is gone
  kNoClock,    // it does not know what time it is
  kFull,
  kNotFound,
  kNotSaved,   // the flash said no, and nothing changed
};

// Reads what was saved. Without PSRAM, or if NVS cannot be read, there are none and
// none is ever taken.
void reminders_load();

// From here on they are told: when there is a face, and a voice, to do it. `tell` runs
// on the bus task, once for each one; `late` when its hour was over five minutes ago.
void reminders_start(void (*tell)(const Reminder& reminder, bool late));

// From any task, all of them. The next one comes first.
std::vector<Reminder> reminders_list();
ReminderResult reminders_add(WallMinutes when, const std::string& text);
ReminderResult reminders_replace(uint32_t id, WallMinutes when, const std::string& text);
ReminderResult reminders_cancel(uint32_t id);

// What Claude has to know: how to set one, and the ones there are. Added at the end of
// `out`, and no longer than reminders_prompt_size().
void reminders_prompt(std::string* out);
size_t reminders_prompt_size();

}  // namespace buddy
