#include "brain_reply.h"

#include <cstring>

namespace buddy {

namespace {
bool is(const cJSON* item, const char* value) {
  return cJSON_IsString(item) && strcmp(item->valuestring, value) == 0;
}
}  // namespace

BrainReply read_reply(const cJSON* resp) {
  BrainReply out;
  const cJSON* block = nullptr;
  cJSON_ArrayForEach(block, cJSON_GetObjectItem(resp, "content")) {
    const cJSON* type = cJSON_GetObjectItem(block, "type");
    if (is(type, "thinking") || is(type, "redacted_thinking")) out.reasoned = true;
    const cJSON* text = cJSON_GetObjectItem(block, "text");
    if (!out.text && cJSON_IsString(text)) out.text = text->valuestring;
  }
  out.finished = is(cJSON_GetObjectItem(resp, "stop_reason"), "end_turn");
  return out;
}

}  // namespace buddy
