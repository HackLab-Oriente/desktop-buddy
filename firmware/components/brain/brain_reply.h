#pragma once
// What a Messages response holds, apart from the transport so that
// host_test/test_brain_reply.cpp can feed it bytes.

#include "cJSON.h"

namespace buddy {

struct BrainReply {
  const char* text = nullptr;  // first text block, or null; points into resp
  // It holds a thinking block. Only the fact: Claude leaves the text of the
  // thinking out by default.
  bool reasoned = false;
  // Claude finished what it was saying. Cut short, or a refusal, it is no turn
  // of a conversation.
  bool finished = false;
};

BrainReply read_reply(const cJSON* resp);

}  // namespace buddy
