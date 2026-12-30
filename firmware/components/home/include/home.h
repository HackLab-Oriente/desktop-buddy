#pragma once
// The owner's house, through Home Assistant: a sentence goes, and what it did or what it
// answers comes back. Only its own assistant is asked, which reaches nothing but what the
// owner exposed to it there. It publishes nothing: its answer leaves in brain.reply.
//
// Where it is and its key are `home` in docs/config-api.md. The key is never in a log, an
// event or an answer. It goes in clear, so config takes only addresses of a local network;
// https is for later.

#include <cstddef>
#include <string>

namespace buddy {

struct HomeAnswer {
  enum class State {
    kDone,     // it did what it was told
    kSaid,     // it did nothing that can be named: `text` is its answer
    kPartly,   // `text` has the names of what did not obey
    kRefused,  // it did not understand, or could not; `text` is its reason, if any
    kSilent,   // no answer. It may have done it
    kUnsent,   // nothing was sent: no memory, or another one is on its way
    kNoEntry,  // the key is not good
    kStrange,  // something answered, and not like Home Assistant
    kUnset,    // the owner has not connected one
  } state = State::kUnset;
  std::string text = {};
};

constexpr size_t kMaxHomeOrder = 200;   // bytes of a sentence

bool home_connected();

// What Claude has to know to write a sentence for it.
void home_prompt(std::string* out);

// Blocks: up to 3 s to connect and 8 more for the answer, and about 7 if its name is not
// found. Never sends anything twice, because the first one may have been done. One at a
// time: there is one socket for it. Not from httpd, whose stack is short.
HomeAnswer home_ask(const std::string& sentence);

// The same from a task of its own, for httpd. kSilent if that takes over 10 s.
HomeAnswer home_try(const std::string& sentence);

}  // namespace buddy
