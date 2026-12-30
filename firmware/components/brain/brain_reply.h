#pragma once
// What a Messages response holds, apart from the transport so that
// host_test/test_brain_reply.cpp can feed it bytes.

#include <functional>
#include <string>

#include "cJSON.h"

namespace buddy {

struct BrainReply {
  const char* text = nullptr;  // first text block, or null; points into resp
  // It holds a thinking block. Only the fact: Claude leaves the text of the
  // thinking out by default.
  bool reasoned = false;
};

BrainReply read_reply(const cJSON* resp);

// No longer than that many bytes, and never half a character.
std::string cut_text(const std::string& text, size_t max);

// The answer to a question of the owner's: does its actions, and gives back what
// brain.reply may carry, without them. The words are the ones to say: Claude's, or
// what `act` returned when something could not be done. False if it is not our JSON
// or has no words, and then nothing was done.
struct OwnerReply {
  std::string event;
  std::string words;
  bool waits = false;   // Claude expects them to go on: of no use to a pack, so not in the event
  // What to remember of it: the event with its actions back. Without them, Claude
  // would learn from its own answers to announce a timer and not set it. Empty when there was no memory for it.
  std::string turn;
};
bool take_actions(const char* text, const std::function<std::string(const cJSON*)>& act,
                  OwnerReply* out);

}  // namespace buddy
