#pragma once
// What the buddy remembers of the conversation. Apart from the transport so that
// host_test/test_brain_talk.cpp can hold one.
//
// It is only the last few turns, in RAM: a restart forgets them. When else it starts
// over is brain_cloud.cpp's to say.

#include <cstddef>
#include <string>

#include "cJSON.h"

namespace buddy {

// Starting points, for the group to try out.
constexpr int kTalkTurns = 6;             // question and answer, besides the one being asked
// Of text. A normal chat fits whole. What is sent waits in WiFi buffers, which are
// internal RAM: seven long questions left 21 KB of it free with no memory at all,
// 20 with 2048 and 14-16 with 4096.
constexpr size_t kTalkBytes = 2048;

class Talk {
 public:
  Talk() = default;
  ~Talk() { cJSON_Delete(messages_); }
  Talk(const Talk&) = delete;
  Talk& operator=(const Talk&) = delete;

  // The `messages` of the request: what is remembered and, last, the question.
  // Good until the next call.
  const cJSON* ask(const std::string& question);

  // A question that never gets here is forgotten by the next one: the API wants
  // the turns in pairs, and one it refused would be refused for ever.
  void answered(const std::string& reply);

  void forget();

 private:
  cJSON* messages_ = nullptr;
};

}  // namespace buddy
