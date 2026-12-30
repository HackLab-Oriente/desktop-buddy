#pragma once
// One change to a pack, as the web UI sends it, and the files it turns into.
// Header-only and free of ESP dependencies, like pack_parse.h.
//
//   {"system_prompt": "..."}
//   {"voice": {"elevenlabs": "AbCd0123", "openai": ""}}
//   {"expression": "happy", "lines": "One.\nTwo.", "use_markov": true}
//   {"expression": "happy", "face": {...}, "lights": {...}}
//   {"expression": "happy", "remove": true}
//
// Of `voice`, what is left out stays, and an empty one goes back to the owner's.
// `face` is an expression as in the expressions file, whole: what it leaves out
// goes back to its default. With a name that is not there it is a new one.
// `lights` is a mood as in pack.json, for this expression alone. All those that
// are about an expression can go in the same change, except `remove`.
//
// What the files say besides that is kept, also what this firmware does not
// know: a pack may be for a newer one.
#include "pack_lines.h"

#include <cstdio>
#include <optional>
#include <string>

namespace buddy {
namespace packparse {

constexpr size_t kMaxBankBytes = 64 * 1024;
// The root, the face, and its eye or the colours of its lights.
constexpr int kEditDepth = 3;

struct PackEdit {
  std::optional<std::string> system_prompt;
  std::optional<std::string> elevenlabs_voice, openai_voice;   // empty takes it away
  std::string expression;
  std::optional<std::string> lines;   // normalized; empty is no sentences
  std::optional<bool> use_markov;
  std::optional<Emotion> face;        // its values already within their ranges
  std::optional<Mood> lights;
  bool remove = false;
};

// The mood of an expression's own lights. Its own, because the others are shared.
inline std::string own_mood(const std::string& expression) { return "face:" + expression; }

// The text of a bank, or why not.
inline const char* bank_error(const std::string& text) {
  if (!utf8_ok(text)) return "lines";
  for (const char c : text)
    if (static_cast<unsigned char>(c) < 0x20 && !std::strchr("\t\r\n", c)) return "lines";
  std::string copy = text;
  if (normalize_bank(copy) > 0) return "lines.long";
  return copy.size() > kMaxBankBytes ? "lines.size" : nullptr;   // as it will be saved
}

inline const char* parse_voice_edit(const cJSON* voice, PackEdit* out) {
  for (const cJSON* it = voice->child; it; it = it->next) {
    const std::string key = it->string;
    if (!cJSON_IsString(it) || (key != "elevenlabs" && key != "openai")) return "json";
    if (!voice_ok(it->valuestring)) return "voice";
    (key == "openai" ? out->openai_voice : out->elevenlabs_voice) = it->valuestring;
  }
  return voice->child ? nullptr : "json";
}

// Null, or the name of what is wrong.
inline const char* parse_edit(const std::string& body, PackEdit* out) {
  // cJSON hands out C strings, so a NUL would cut a text short without a word.
  if (body.find('\0') != std::string::npos || body.find("\\u0000") != std::string::npos ||
      !depth_ok(body.c_str(), kEditDepth))
    return "json";
  cJSON* root = cJSON_ParseWithOpts(body.c_str(), nullptr, true);
  const char* wrong = cJSON_IsObject(root) ? nullptr : "json";
  for (const cJSON* it = wrong ? nullptr : root->child; it && !wrong; it = it->next) {
    const std::string key = it->string;
    if (key == "system_prompt" && cJSON_IsString(it)) out->system_prompt = it->valuestring;
    else if (key == "voice" && cJSON_IsObject(it)) wrong = parse_voice_edit(it, out);
    else if (key == "expression" && cJSON_IsString(it)) out->expression = it->valuestring;
    else if (key == "lines" && cJSON_IsString(it)) out->lines = it->valuestring;
    else if (key == "use_markov" && cJSON_IsBool(it)) out->use_markov = cJSON_IsTrue(it) != 0;
    else if (key == "face" && cJSON_IsObject(it)) parse_face(it, out->face.emplace());
    else if (key == "lights" && cJSON_IsObject(it)) parse_mood(it, out->lights.emplace());
    else if (key == "remove" && cJSON_IsTrue(it)) out->remove = true;
    else wrong = "json";
  }
  cJSON_Delete(root);
  if (wrong) return wrong;
  const bool changes = out->lines || out->use_markov || out->face || out->lights;
  if (changes && out->remove) return "json";
  const bool about_face = changes || out->remove;
  if (about_face == out->expression.empty()) return "expression";
  const bool voice = out->elevenlabs_voice || out->openai_voice;
  if (about_face + out->system_prompt.has_value() + voice != 1) return "json";   // one thing at a time
  if (out->remove && out->expression == "neutral") return "expression";   // it has to be there
  if (out->lines) {
    if ((wrong = bank_error(*out->lines))) return wrong;
    normalize_bank(*out->lines);
    // Whoever has none borrows these.
    if (out->lines->empty() && out->expression == "neutral") return "lines.neutral";
  }
  return nullptr;
}

// What to do with a whole pack:
//   {"use": "mi-buddy"}   {"remove": "mi-buddy"}
//   {"copy": "zero", "name": "Mi gato"}   {"rename": "mi-gato", "name": "Otro"}
struct PackOrder {
  enum class Kind { kUse, kRemove, kCopy, kRename } kind = Kind::kUse;
  std::string id;
  std::string name;
};

// The name people see. It is only ever shown, so accents and spaces are fine.
inline bool pack_name_ok(const std::string& name) {
  if (name.empty() || name.size() > kMaxName || !utf8_ok(name)) return false;
  for (const char c : name)
    if (static_cast<unsigned char>(c) < 0x20) return false;
  return name.front() != ' ' && name.back() != ' ';
}

// Null, or the name of what is wrong.
inline const char* parse_order(const std::string& body, PackOrder* out) {
  if (body.find('\0') != std::string::npos || body.find("\\u0000") != std::string::npos ||
      !depth_ok(body.c_str(), 1))
    return "json";
  cJSON* root = cJSON_ParseWithOpts(body.c_str(), nullptr, true);
  int orders = 0;
  bool named = false, known = cJSON_IsObject(root);
  static constexpr const char* kKinds[] = {"use", "remove", "copy", "rename"};
  for (const cJSON* it = known ? root->child : nullptr; it; it = it->next) {
    const std::string key = it->string;
    bool one = false;
    if (key == "name" && cJSON_IsString(it)) {
      out->name = it->valuestring;
      one = named = true;
    }
    for (int k = 0; k < 4; k++)
      if (key == kKinds[k] && cJSON_IsString(it)) {
        out->kind = static_cast<PackOrder::Kind>(k);
        out->id = it->valuestring;
        one = true;
        orders++;
      }
    known &= one;
  }
  cJSON_Delete(root);
  const bool needs_name = out->kind == PackOrder::Kind::kCopy || out->kind == PackOrder::Kind::kRename;
  if (!known || orders != 1 || named != needs_name) return "json";
  return needs_name && !pack_name_ok(out->name) ? "name" : nullptr;
}

// {"expression": "happy", "text": "Hi."}, and `face` and `lights` if they are not
// the ones saved: the same answer as parse_edit().
inline const char* parse_try(const std::string& body, PackEdit* out, std::string* text) {
  if (body.find('\0') != std::string::npos || body.find("\\u0000") != std::string::npos ||
      !depth_ok(body.c_str(), kEditDepth))
    return "json";
  cJSON* root = cJSON_ParseWithOpts(body.c_str(), nullptr, true);
  const cJSON* e = cJSON_GetObjectItemCaseSensitive(root, "expression");
  const cJSON* t = cJSON_GetObjectItemCaseSensitive(root, "text");
  const char* wrong = !cJSON_IsObject(root) ? "json" : !cJSON_IsString(e) ? "expression" : nullptr;
  if (!wrong) {
    out->expression = e->valuestring;
    const cJSON* face = cJSON_GetObjectItemCaseSensitive(root, "face");
    const cJSON* lights = cJSON_GetObjectItemCaseSensitive(root, "lights");
    if (cJSON_IsObject(face)) parse_face(face, out->face.emplace());
    if (cJSON_IsObject(lights)) parse_mood(lights, out->lights.emplace());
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

inline std::string with_voices(const std::string& manifest, const PackEdit& edit) {
  return rewrite(manifest, [&](cJSON* root) {
    // A name can be there twice. cJSON reads the first and a browser the last, so
    // whatever is left behind would speak, or show, instead.
    const auto drop = [](cJSON* o, const char* key) {
      while (cJSON_GetObjectItemCaseSensitive(o, key)) cJSON_DeleteItemFromObjectCaseSensitive(o, key);
    };
    cJSON* voice = cJSON_DetachItemFromObjectCaseSensitive(root, "voice");
    drop(root, "voice");
    if (!cJSON_IsObject(voice)) {
      cJSON_Delete(voice);
      voice = cJSON_CreateObject();
    }
    if (!voice || !cJSON_AddItemToObject(root, "voice", voice)) {
      cJSON_Delete(voice);
      return false;
    }
    const auto put = [&](const char* key, const std::optional<std::string>& id) {
      if (!id) return true;
      drop(voice, key);
      return id->empty() || set_member(voice, key, cJSON_CreateString(id->c_str()));
    };
    if (!put("elevenlabs", edit.elevenlabs_voice) || !put("openai", edit.openai_voice)) return false;
    if (!voice->child) cJSON_DeleteItemFromObjectCaseSensitive(root, "voice");
    return true;
  });
}

inline std::string with_use_markov(const std::string& map, const std::string& expression,
                                   bool on) {
  return rewrite(map, [&](cJSON* root) {
    cJSON* e = cJSON_GetObjectItemCaseSensitive(root, expression.c_str());
    return cJSON_IsObject(e) && set_member(e, "use_markov", cJSON_CreateBool(on));
  });
}

inline cJSON* color_json(uint8_t r, uint8_t g, uint8_t b) {
  char text[8];
  std::snprintf(text, sizeof text, "#%02x%02x%02x", r, g, b);
  return cJSON_CreateString(text);
}

// A member that is written only when it is not the default.
inline bool set_or_drop(cJSON* o, const char* key, bool wanted, cJSON* value) {
  if (wanted) return set_member(o, key, value);
  cJSON_Delete(value);
  cJSON_DeleteItemFromObjectCaseSensitive(o, key);
  return true;
}

inline bool write_face(cJSON* o, const Emotion& e) {
  const Emotion base;
  cJSON* eye = cJSON_GetObjectItemCaseSensitive(o, "eye");
  if (!cJSON_IsObject(eye)) {
    eye = cJSON_CreateObject();
    if (!set_member(o, "eye", eye)) return false;
  }
  const auto number = [](cJSON* to, const char* key, int v, int usual) {
    return set_or_drop(to, key, v != usual, cJSON_CreateNumber(v));
  };
  const auto word = [](cJSON* to, const char* key, const char* const* words, int v) {
    return set_or_drop(to, key, v != 0, cJSON_CreateString(words[v]));
  };
  const EyeStyle &s = e.eye, &d = base.eye;
  return set_member(eye, "width", cJSON_CreateNumber(s.width)) &&
         set_member(eye, "height", cJSON_CreateNumber(s.height)) &&
         set_member(eye, "openness", cJSON_CreateNumber(s.openness)) &&
         number(eye, "lift", s.lift, d.lift) && number(eye, "brow", s.brow, d.brow) &&
         word(eye, "shape", kShapes, static_cast<int>(s.shape)) &&
         number(eye, "corner", s.corner, d.corner) && number(eye, "count", s.count, d.count) &&
         number(eye, "gap", s.gap, d.gap) && number(eye, "y", s.y, d.y) &&
         number(eye, "tilt", s.tilt, d.tilt) && number(eye, "second", s.second, d.second) &&
         set_member(o, "blink_ms", cJSON_CreateNumber(e.blink_period_ms)) &&
         set_member(o, "color", color_json(e.r, e.g, e.b)) &&
         set_or_drop(o, "mood", !e.mood.empty(), cJSON_CreateString(e.mood.c_str())) &&
         word(o, "fill", kFills, static_cast<int>(e.fill)) &&
         set_or_drop(o, "color2", e.fill == Fill::Two, color_json(e.r2, e.g2, e.b2)) &&
         set_or_drop(o, "flow", e.flow, cJSON_CreateTrue()) &&
         word(o, "mouth", kMouths, static_cast<int>(e.mouth)) &&
         set_or_drop(o, "cheeks", e.cheeks, cJSON_CreateTrue()) &&
         word(o, "pupil", kPupils, static_cast<int>(e.pupil)) &&
         number(o, "pupil_size", e.pupil_size, base.pupil_size) &&
         word(o, "gesture", kGestures, static_cast<int>(e.gesture));
}

inline std::string with_face(const std::string& map, const std::string& expression,
                             const Emotion& face) {
  return rewrite(map, [&](cJSON* root) {
    cJSON* e = cJSON_GetObjectItemCaseSensitive(root, expression.c_str());
    if (!cJSON_IsObject(e)) {
      e = cJSON_CreateObject();
      if (!set_member(root, expression.c_str(), e)) return false;
    }
    return write_face(e, face);
  });
}

inline std::string without_member(const std::string& json, const std::string& key) {
  return rewrite(json, [&](cJSON* root) {
    cJSON_DeleteItemFromObjectCaseSensitive(root, key.c_str());
    return true;
  });
}

inline bool write_mood(cJSON* moods, const std::string& name, const Mood& m) {
  cJSON* o = cJSON_CreateObject();
  cJSON* colors = m.colors.empty() ? nullptr : cJSON_CreateArray();
  for (const Rgb& c : m.colors) cJSON_AddItemToArray(colors, color_json(c.r, c.g, c.b));
  return set_member(moods, name.c_str(), o) &&
         set_member(o, "anim", cJSON_CreateString(kAnims[static_cast<int>(m.anim)])) &&
         set_member(o, "period_ms", cJSON_CreateNumber(m.period_ms)) &&
         // In thousandths, or 0.06 is written with all the digits of a float.
         set_member(o, "floor", cJSON_CreateNumber(std::round(m.floor * 1000.0) / 1000.0)) &&
         set_or_drop(o, "dir", m.dir < 0, cJSON_CreateString("ccw")) &&
         set_or_drop(o, "spread", m.spread, cJSON_CreateTrue()) &&
         (!colors || set_member(o, "colors", colors));
}

// `instead` are the moods of a pack that declares none: with one of its own it
// would lose them.
inline std::string with_mood(const std::string& manifest, const std::string& name, const Mood& m,
                             const std::vector<Mood>& instead) {
  return rewrite(manifest, [&](cJSON* root) {
    cJSON* moods = cJSON_GetObjectItemCaseSensitive(root, "moods");
    if (!moods) {
      moods = cJSON_CreateObject();
      if (!set_member(root, "moods", moods)) return false;
      for (const Mood& b : instead)
        if (!write_mood(moods, b.name, b)) return false;
    }
    return cJSON_IsObject(moods) && write_mood(moods, name, m);
  });
}

inline std::string without_mood(const std::string& manifest, const std::string& name) {
  return rewrite(manifest, [&](cJSON* root) {
    cJSON* moods = cJSON_GetObjectItemCaseSensitive(root, "moods");
    cJSON_DeleteItemFromObjectCaseSensitive(moods, name.c_str());
    // The loader takes an empty section for a broken pack.
    if (cJSON_IsObject(moods) && !moods->child) cJSON_DeleteItemFromObjectCaseSensitive(root, "moods");
    return true;
  });
}

inline std::string with_identity(const std::string& manifest, const std::string& id,
                                 const std::string& name) {
  return rewrite(manifest, [&](cJSON* root) {
    return set_member(root, "id", cJSON_CreateString(id.c_str())) &&
           set_member(root, "name", cJSON_CreateString(name.c_str()));
  });
}

// The API its reflexes were written for. One that is not said is the first.
constexpr int kApiLevel = 1;
inline bool too_new(const std::string& manifest) {
  cJSON* root = parse_object(manifest);
  const cJSON* it = cJSON_GetObjectItemCaseSensitive(root, "api_level");
  const bool yes = cJSON_IsNumber(it) && it->valuedouble > kApiLevel;
  cJSON_Delete(root);
  return yes;
}

// The name a manifest says, or `instead`.
inline std::string pack_name(const std::string& manifest, const std::string& instead) {
  cJSON* root = parse_object(manifest);
  const cJSON* it = cJSON_GetObjectItemCaseSensitive(root, "name");
  const std::string name = cJSON_IsString(it) ? it->valuestring : "";
  cJSON_Delete(root);
  return pack_name_ok(name) ? name : instead;
}

// A directory name out of one for people: `Mi gata Ñoña` -> mi-gata-nona.
inline std::string id_from(const std::string& name) {
  std::string out;
  for (size_t i = 0; i < name.size() && out.size() < 24;) {
    size_t n = 1;
    while (i + n < name.size() && (name[i + n] & 0xC0) == 0x80) n++;
    const unsigned char first = name[i];
    const std::string plain = n == 1 ? name.substr(i, 1) : bank_file(name.substr(i, n));
    char c = plain.empty() ? '-' : plain[0];
    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out += c;
    else if (first != 0xCC && first != 0xCD &&   // an accent on its own
             !out.empty() && out.back() != '-') out += '-';
    i += n;
  }
  while (!out.empty() && out.back() == '-') out.pop_back();
  return out.empty() ? "pack" : out;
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
