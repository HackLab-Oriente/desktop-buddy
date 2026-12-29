#pragma once
// What the buddy can do when its owner asks. Claude proposes, in the "actions" of a
// reply; here it is checked against a closed list and done.
//
// They do not come by the bus, where any reflex could publish one: the brain hands
// them over by call, and only from a question of the owner's. What they do to the
// screen does go by it, and a pack may do the same.
//
// Emits: face.clock ("on" or "off")

#include <cstdint>
#include <string>
#include <vector>

#include "cJSON.h"

namespace buddy {

struct Action {
  enum class Do { kTimer, kCancel, kClock, kRemember, kForget, kReminder, kUnremind } what;
  // Seconds, 0 to cancel them all; the id of the one to cancel; or whether to show
  // the clock; or the number of the note to forget or of the reminder to cancel; or when
  // to remind, as in wall_time.h.
  uint32_t value;
  std::string text = {};   // the note to take, or what to remind
};

constexpr size_t kMaxActions = 4;   // to change two countdowns; actions_prompt() says it too

// The names Claude may use, for the schema of the reply.
std::vector<std::string> actions_names();

// All or nothing: false if any of them is not one of ours, and `out` is empty.
bool actions_parse(const cJSON* list, std::vector<Action>* out);

// What Claude has to know to propose them: how each one is written, the time,
// the countdowns and reminders there are and the notes about the owner.
std::string actions_prompt();

// Does them in order, up to the first that fails. Empty if all went well, or what
// the buddy says instead of Claude's words.
std::string actions_run(const cJSON* list);

}  // namespace buddy
