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
  return out;
}

std::string cut_text(const std::string& text, size_t max) {
  if (text.size() <= max) return text;
  while (max > 0 && (static_cast<unsigned char>(text[max]) & 0xC0) == 0x80) max--;
  return text.substr(0, max);
}

bool take_actions(const char* text, const std::function<std::string(const cJSON*)>& act,
                  OwnerReply* out) {
  cJSON* reply = cJSON_Parse(text);
  const cJSON* theirs = cJSON_GetObjectItemCaseSensitive(reply, "utterance");
  if (!cJSON_IsString(theirs) || !theirs->valuestring[strspn(theirs->valuestring, " \t\r\n")]) {
    cJSON_Delete(reply);
    return false;
  }
  cJSON* actions = cJSON_DetachItemFromObjectCaseSensitive(reply, "actions");
  cJSON* waits = cJSON_DetachItemFromObjectCaseSensitive(reply, "waits");
  out->waits = cJSON_IsTrue(waits);
  if (cJSON_GetArraySize(actions) > 0) {
    const std::string failed = act(actions);
    if (!failed.empty()) {
      cJSON_DeleteItemFromObjectCaseSensitive(reply, "utterance");
      cJSON_AddStringToObject(reply, "utterance", failed.c_str());
      out->waits = false;   // those were other words
    }
  }
  const cJSON* words = cJSON_GetObjectItemCaseSensitive(reply, "utterance");
  out->words = cJSON_IsString(words) ? words->valuestring : "";
  const auto print = [reply] {
    char* printed = cJSON_PrintUnformatted(reply);
    const std::string text = printed ? printed : "";
    cJSON_free(printed);
    return text;
  };
  out->event = print();
  if (waits && !cJSON_AddItemToObject(reply, "waits", waits)) cJSON_Delete(waits);
  if (!actions || cJSON_AddItemToObject(reply, "actions", actions)) out->turn = print();
  else cJSON_Delete(actions);
  cJSON_Delete(reply);
  // Done by now, even if there was no memory to print it: a false would do it twice.
  return true;
}

}  // namespace buddy
