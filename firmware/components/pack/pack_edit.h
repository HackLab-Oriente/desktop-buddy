#pragma once
// One change to a pack, as the web UI sends it, and the files it turns into.
// Header-only and free of ESP dependencies, like pack_parse.h.
//
//   {"system_prompt": "..."}
//   {"expression": "happy", "lines": "One.\nTwo.", "use_markov": true}
//
// What the files say besides that is kept, also what this firmware does not
// know: a pack may be for a newer one.
#include "pack_lines.h"

#include <optional>
#include <string>

namespace buddy {
namespace packparse {

constexpr size_t kMaxBankBytes = 64 * 1024;
constexpr size_t kMaxEditBytes = 72 * 1024;   // a bank, its escapes and the rest

struct PackEdit {
  std::optional<std::string> system_prompt;
  std::string expression;
  std::optional<std::string> lines;   // normalized; empty is no sentences
  std::optional<bool> use_markov;
};

// The text of a bank, or why not.
inline const char* bank_error(const std::string& text) {
  if (text.size() > kMaxBankBytes) return "lines.size";
  if (!utf8_ok(text)) return "lines";
  for (const char c : text)
    if (static_cast<unsigned char>(c) < 0x20 && !std::strchr("\t\r\n", c)) return "lines";
  std::string copy = text;
  return normalize_bank(copy) > 0 ? "lines.long" : nullptr;
}

// Null, or the name of what is wrong.
inline const char* parse_edit(const std::string& body, PackEdit* out) {
  // cJSON hands out C strings, so a NUL would cut a text short without a word.
  if (body.find('\0') != std::string::npos || body.find("\\u0000") != std::string::npos ||
      !depth_ok(body.c_str(), 2))
    return "json";
  cJSON* root = cJSON_ParseWithOpts(body.c_str(), nullptr, true);
  const char* wrong = cJSON_IsObject(root) ? nullptr : "json";
  for (const cJSON* it = wrong ? nullptr : root->child; it && !wrong; it = it->next) {
    const std::string key = it->string;
    if (key == "system_prompt" && cJSON_IsString(it)) out->system_prompt = it->valuestring;
    else if (key == "expression" && cJSON_IsString(it)) out->expression = it->valuestring;
    else if (key == "lines" && cJSON_IsString(it)) out->lines = it->valuestring;
    else if (key == "use_markov" && cJSON_IsBool(it)) out->use_markov = cJSON_IsTrue(it) != 0;
    else wrong = "json";
  }
  cJSON_Delete(root);
  if (wrong) return wrong;
  const bool about_face = out->lines || out->use_markov;
  if (about_face == out->expression.empty()) return "expression";
  if (about_face == out->system_prompt.has_value()) return "json";   // one thing at a time
  if (out->lines) {
    if ((wrong = bank_error(*out->lines))) return wrong;
    normalize_bank(*out->lines);
    // Whoever has none borrows these.
    if (out->lines->empty() && out->expression == "neutral") return "lines.neutral";
  }
  return nullptr;
}

// {"expression": "happy", "text": "Hi."}: the same answer as parse_edit().
inline const char* parse_try(const std::string& body, std::string* expression,
                             std::string* text) {
  if (body.find('\0') != std::string::npos || body.find("\\u0000") != std::string::npos ||
      !depth_ok(body.c_str(), 2))
    return "json";
  cJSON* root = cJSON_ParseWithOpts(body.c_str(), nullptr, true);
  const cJSON* e = cJSON_GetObjectItemCaseSensitive(root, "expression");
  const cJSON* t = cJSON_GetObjectItemCaseSensitive(root, "text");
  const char* wrong = !cJSON_IsObject(root) ? "json" : !cJSON_IsString(e) ? "expression" : nullptr;
  if (!wrong) {
    *expression = e->valuestring;
    if (cJSON_IsString(t)) *text = t->valuestring;
    bool plain = text->size() <= kMaxLineBytes && utf8_ok(*text);
    for (const char c : *text) plain &= static_cast<unsigned char>(c) >= 0x20;
    if (!plain) wrong = "text";
  }
  cJSON_Delete(root);
  return wrong;
}

// Edits a document, or returns "" if it is not an object or `edit` says no.
template <class Edit>
std::string rewrite(const std::string& json, Edit edit) {
  cJSON* root = parse_object(json);
  if (!root) return "";
  char* text = edit(root) ? cJSON_Print(root) : nullptr;
  cJSON_Delete(root);
  std::string out = text ? text : "";
  cJSON_free(text);
  if (!out.empty()) out += '\n';
  return out;
}

inline bool set_member(cJSON* o, const char* key, cJSON* value) {
  if (!value) return false;
  if (cJSON_GetObjectItemCaseSensitive(o, key))
    return cJSON_ReplaceItemInObjectCaseSensitive(o, key, value);
  return cJSON_AddItemToObject(o, key, value);
}

inline std::string with_system_prompt(const std::string& manifest, const std::string& prompt) {
  return rewrite(manifest, [&](cJSON* root) {
    cJSON* brain = cJSON_GetObjectItemCaseSensitive(root, "brain");
    if (!cJSON_IsObject(brain)) {
      brain = cJSON_CreateObject();
      if (!set_member(root, "brain", brain)) return false;
    }
    return set_member(brain, "system_prompt", cJSON_CreateString(prompt.c_str()));
  });
}

inline std::string with_use_markov(const std::string& map, const std::string& expression,
                                   bool on) {
  return rewrite(map, [&](cJSON* root) {
    cJSON* e = cJSON_GetObjectItemCaseSensitive(root, expression.c_str());
    return cJSON_IsObject(e) && set_member(e, "use_markov", cJSON_CreateBool(on));
  });
}

inline std::string with_identity(const std::string& manifest, const std::string& id,
                                 const std::string& name) {
  return rewrite(manifest, [&](cJSON* root) {
    return set_member(root, "id", cJSON_CreateString(id.c_str())) &&
           set_member(root, "name", cJSON_CreateString(name.c_str()));
  });
}

// `text` as the inside of a JSON string.
inline std::string json_escape(const std::string& text) {
  static const char kHex[] = "0123456789abcdef";
  std::string out;
  out.reserve(text.size() + text.size() / 16 + 2);
  for (const char c : text) {
    const unsigned char u = c;
    if (c == '"' || c == '\\') { out += '\\'; out += c; }
    else if (c == '\n') out += "\\n";
    else if (u < 0x20) { out += "\\u00"; out += kHex[u >> 4]; out += kHex[u & 15]; }
    else out += c;
  }
  return out;
}

}  // namespace packparse
}  // namespace buddy
