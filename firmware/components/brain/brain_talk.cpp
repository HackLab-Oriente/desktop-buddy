#include "brain_talk.h"

#include <cstring>

namespace buddy {
namespace {

// Whole or not at all: half a message would be refused with every question.
void add(cJSON* messages, const char* role, const char* content) {
  cJSON* message = cJSON_CreateObject();
  if (!cJSON_AddStringToObject(message, "role", role) ||
      !cJSON_AddStringToObject(message, "content", content) ||
      !cJSON_AddItemToArray(messages, message))
    cJSON_Delete(message);
}

size_t text_bytes(const cJSON* messages) {
  size_t bytes = 0;
  const cJSON* message = nullptr;
  cJSON_ArrayForEach(message, messages) {
    const cJSON* content = cJSON_GetObjectItem(message, "content");
    if (cJSON_IsString(content)) bytes += strlen(content->valuestring);
  }
  return bytes;
}

}  // namespace

const cJSON* Talk::ask(const std::string& question) {
  if (!messages_) messages_ = cJSON_CreateArray();
  int count = cJSON_GetArraySize(messages_);
  if (count % 2) cJSON_DeleteItemFromArray(messages_, --count);   // never answered
  while (count > 0 && (count / 2 > kTalkTurns ||
                       text_bytes(messages_) + question.size() > kTalkBytes)) {
    cJSON_DeleteItemFromArray(messages_, 0);
    cJSON_DeleteItemFromArray(messages_, 0);
    count -= 2;
  }
  add(messages_, "user", question.c_str());
  return messages_;
}

void Talk::answered(const std::string& reply) {
  // The API refuses a message with no words, and would with every question after it.
  if (!reply.empty()) add(messages_, "assistant", reply.c_str());
}

void Talk::forget() {
  cJSON_Delete(messages_);
  messages_ = nullptr;
}

}  // namespace buddy
