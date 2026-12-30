#include "home_wire.h"

#include <cstring>

#include "cJSON.h"
#include "utf8.h"

namespace buddy {
namespace {

// It is said out loud, and stays in the conversation with Claude.
constexpr size_t kMaxText = 400;

// cJSON recurses up to a thousand times, and a task's stack takes far less. A real answer
// goes five deep.
bool too_deep(const char* json) {
  int depth = 0;
  bool in_string = false;
  for (const char* p = json; *p; p++) {
    if (in_string) {
      if (*p == '\\' && p[1]) p++;
      else if (*p == '"') in_string = false;
    } else if (*p == '"') {
      in_string = true;
    } else if (*p == '[' || *p == '{') {
      if (++depth > 12) return true;
    } else if (*p == ']' || *p == '}') {
      depth--;
    }
  }
  return false;
}

// One line. Nothing at all if it is not UTF-8: Claude's API would refuse every question
// that has it in the conversation.
std::string tidy(const char* text) {
  if (!utf8_ok(text)) return "";
  std::string out;
  for (const char* p = text; *p && out.size() < kMaxText + 4; p++) {   // room for a whole letter
    const unsigned char c = *p;
    if (c > 0x20 && c != 0x7F) out += *p;
    else if (!out.empty() && out.back() != ' ') out += ' ';
  }
  if (!out.empty() && out.back() == ' ') out.pop_back();
  if (out.size() > kMaxText) {
    size_t end = kMaxText;
    while ((static_cast<unsigned char>(out[end]) & 0xC0) == 0x80) end--;
    out.resize(end);
  }
  return out;
}

const cJSON* get(const cJSON* from, const char* name) {
  return cJSON_GetObjectItemCaseSensitive(from, name);
}

}  // namespace

std::string home_request(const std::string& sentence, const std::string& language) {
  cJSON* root = cJSON_CreateObject();
  cJSON_AddStringToObject(root, "text", sentence.c_str());
  cJSON_AddStringToObject(root, "language", language.c_str());
  char* text = cJSON_PrintUnformatted(root);
  const std::string out = text ? text : "";
  cJSON_free(text);
  cJSON_Delete(root);
  return out;
}

HomeAnswer home_answer(const char* json) {
  using State = HomeAnswer::State;
  cJSON* root = too_deep(json) ? nullptr : cJSON_Parse(json);
  const cJSON* response = get(root, "response");
  const cJSON* type = get(response, "response_type");
  const cJSON* data = get(response, "data");
  const cJSON* speech = get(get(get(response, "speech"), "plain"), "speech");

  HomeAnswer out{State::kStrange};
  if (cJSON_IsString(speech)) out.text = tidy(speech->valuestring);
  const std::string kind = cJSON_IsString(type) ? type->valuestring : "";
  if (kind == "error") {
    out.state = State::kRefused;
  } else if (kind == "query_answer") {
    out.state = out.text.empty() ? State::kRefused : State::kSaid;
  } else if (kind == "action_done") {
    std::string names;
    const cJSON* target;
    cJSON_ArrayForEach(target, get(data, "failed")) {
      const cJSON* name = get(target, "name");
      if (!cJSON_IsString(name) || names.size() > kMaxText) continue;
      if (!names.empty()) names += ", ";
      names += name->valuestring;
    }
    if (cJSON_GetArraySize(get(data, "failed")) > 0) {
      out = {State::kPartly, tidy(names.c_str())};
    } else {
      // Some answers come as an order that was done, like the ones of a sentence that the
      // owner wrote there: with nothing named, the words are what there is to tell.
      const bool named = cJSON_GetArraySize(get(data, "success")) > 0;
      out.state = named || out.text.empty() ? State::kDone : State::kSaid;
    }
  } else {
    out.text.clear();
  }
  cJSON_Delete(root);
  return out;
}

}  // namespace buddy
