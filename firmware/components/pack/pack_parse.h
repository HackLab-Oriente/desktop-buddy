#pragma once
// JSON -> expression/mood tables. Header-only and free of ESP dependencies so
// it can be exercised on the host under sanitizers, which is where the NDEF
// decoder's out-of-bounds read was caught.
//
// Everything here treats the pack as UNTRUSTED. Packs get shared, mailed and
// tapped in from stickers, so a hostile or merely sloppy one must produce a
// dull face, never a crash and never a renderer fed nonsense. The rules:
//   - a missing field takes the default
//   - a field of the wrong type is ignored, not coerced
//   - every number is clamped to a range the renderer can survive
//   - collections are capped, and so is every string
//   - the document's nesting depth is checked BEFORE it is parsed
#include "cJSON.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include "face_model.h"
#include "mood_model.h"

namespace buddy {
namespace packparse {

constexpr size_t kMaxEntries = 64;  // expressions or moods in one pack
constexpr size_t kMaxColors = 8;    // colour stops in one mood

// A name becomes a filename (lines/<expression>.txt) and a log argument, so it
// is capped and screened, not just non-empty. 48 bytes is generous next to a
// 240 px screen. Over-long is REJECTED rather than truncated: cutting at a
// byte would split a UTF-8 sequence, and accented names are the point.
constexpr size_t kMaxName = 48;

// cJSON_Parse is recursive and costs ~96 bytes of stack per level, measured
// against the vendored copy. The main task gets 8192 bytes, so a document
// around 85 levels deep panics inside the parser -- before face_start(), with
// a pack that persists across reboots. That is a permanent boot loop from a
// 200-byte file, which is exactly the brick a pack must not be able to cause.
// Its own CJSON_NESTING_LIMIT of 1000 is two orders of magnitude too generous
// for this stack, so the depth is counted here first.
constexpr int kMaxDepth = 20;

// Counts nesting without allocating or recursing. Strings are skipped so that
// a bracket inside a string literal cannot inflate the count.
inline bool depth_ok(const char* json, int max_depth = kMaxDepth) {
  if (!json) return false;
  int depth = 0;
  bool in_string = false;
  for (const char* p = json; *p; p++) {
    if (in_string) {
      if (*p == '\\' && p[1]) p++;       // skip the escaped byte, whatever it is
      else if (*p == '"') in_string = false;
      continue;
    }
    if (*p == '"') in_string = true;
    else if (*p == '[' || *p == '{') { if (++depth > max_depth) return false; }
    else if (*p == ']' || *p == '}') { if (depth > 0) depth--; }
  }
  return true;
}

// Rejected outright rather than sanitised: a name ends up in a path. Accents are
// fine here; bank_file() in pack_lines.h drops them from the file name.
inline bool name_ok(const std::string& n) {
  if (n.empty() || n.size() > kMaxName) return false;
  for (const char c : n) {
    if (c == '/' || c == '\\') return false;
    if (static_cast<unsigned char>(c) < 0x20) return false;   // controls, NUL
  }
  return n != "." && n != ".." && n.find("..") == std::string::npos;
}

// 1e999 is valid JSON syntax and cJSON stores it as +inf with type Number, so
// this runs on real input. Collapsing a non-finite to `lo` regardless of sign
// INVERTS the clamp: "impossibly large" used to come out as the smallest legal
// value, which for period_ms is the strobe the range exists to forbid. NaN has
// no side, so it takes the default end.
inline int clamp_int(double v, int lo, int hi) {
  if (std::isnan(v)) return lo;
  if (v < lo) return lo;
  if (v > hi) return hi;      // catches +inf
  return static_cast<int>(v);
}

inline float clamp_float(double v, float lo, float hi) {
  if (std::isnan(v)) return lo;
  if (v < lo) return lo;
  if (v > hi) return hi;
  return static_cast<float>(v);
}

// Reads an integer member, clamped. Absent or non-numeric leaves `out` alone.
inline void get_int(const cJSON* o, const char* key, int& out, int lo, int hi) {
  const cJSON* it = cJSON_GetObjectItemCaseSensitive(o, key);
  if (cJSON_IsNumber(it)) out = clamp_int(it->valuedouble, lo, hi);
}

inline void get_float(const cJSON* o, const char* key, float& out, float lo, float hi) {
  const cJSON* it = cJSON_GetObjectItemCaseSensitive(o, key);
  if (cJSON_IsNumber(it)) out = clamp_float(it->valuedouble, lo, hi);
}

// Capped: `mood` reaches a log format string and would otherwise let a pack
// print 60 KB from the ring task.
inline void get_string(const cJSON* o, const char* key, std::string& out,
                       size_t max_len = kMaxName) {
  const cJSON* it = cJSON_GetObjectItemCaseSensitive(o, key);
  if (!cJSON_IsString(it) || !it->valuestring) return;
  const std::string v = it->valuestring;
  if (v.size() <= max_len) out = v;
}

// "#rrggbb" or "rrggbb". Anything else leaves `out` untouched and returns
// false — a typo in one colour must not take the whole mood down with it.
inline bool parse_hex_color(const char* s, Rgb& out) {
  if (!s) return false;
  if (*s == '#') s++;
  if (std::strlen(s) != 6) return false;
  uint32_t v = 0;
  for (int i = 0; i < 6; i++) {
    const char c = s[i];
    int d;
    if (c >= '0' && c <= '9') d = c - '0';
    else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
    else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
    else return false;
    v = (v << 4) | static_cast<uint32_t>(d);
  }
  out.r = static_cast<uint8_t>((v >> 16) & 0xFF);
  out.g = static_cast<uint8_t>((v >> 8) & 0xFF);
  out.b = static_cast<uint8_t>(v & 0xFF);
  return true;
}

inline Anim parse_anim(const std::string& s) {
  if (s == "solid") return Anim::Solid;
  if (s == "spin") return Anim::Spin;
  if (s == "pulse") return Anim::Pulse;
  if (s == "flow") return Anim::Flow;
  if (s == "off") return Anim::Off;
  return Anim::Breathe;  // the safe default: something visible, nothing fast
}

// Whether a document declares a given object member at all, regardless of its
// type. Lets the loader tell an OMITTED section (member absent: the pack chose
// not to customise that table, keep the built-in) from a MALFORMED one (member
// present but unusable: reject the whole pack, so a good half never installs
// beside a built-in half that references names the good half need not define).
inline bool has_object_member(const char* json, const char* key) {
  if (!json || !depth_ok(json)) return false;
  cJSON* root = cJSON_Parse(json);
  if (!root) return false;
  const bool present = cJSON_IsObject(root) &&
                       cJSON_GetObjectItemCaseSensitive(root, key) != nullptr;
  cJSON_Delete(root);
  return present;
}

// Sent with every question, and held in internal RAM several times over while
// one is in flight. Measured on an S3 after three asks, least free: 13.8 KB with
// 229 bytes, 7 KB with 1024, 2.6 KB with 2048.
constexpr size_t kMaxSystemPrompt = 1024;

// Strict: no overlong forms, no surrogates, nothing past U+10FFFF.
inline bool utf8_ok(const std::string& s) {
  for (size_t i = 0; i < s.size();) {
    const unsigned char c = s[i++];
    if (c < 0x80) continue;
    int more;
    unsigned char lo = 0x80, hi = 0xBF;   // range of the second byte
    if (c >= 0xC2 && c <= 0xDF) more = 1;
    else if (c >= 0xE0 && c <= 0xEF) {
      more = 2;
      if (c == 0xE0) lo = 0xA0;
      if (c == 0xED) hi = 0x9F;
    } else if (c >= 0xF0 && c <= 0xF4) {
      more = 3;
      if (c == 0xF0) lo = 0x90;
      if (c == 0xF4) hi = 0x8F;
    } else return false;
    for (; more > 0; more--, lo = 0x80, hi = 0xBF) {
      if (i >= s.size()) return false;
      const unsigned char d = s[i++];
      if (d < lo || d > hi) return false;
    }
  }
  return true;
}

// brain.system_prompt of the manifest, or empty if there is none that can be
// used. `problem` is what the author has to know, or null.
inline std::string parse_system_prompt(const std::string& manifest,
                                       const char** problem) {
  *problem = nullptr;
  if (manifest.empty()) return "";
  cJSON* root = depth_ok(manifest.c_str()) ? cJSON_Parse(manifest.c_str()) : nullptr;
  if (!cJSON_IsObject(root)) {
    cJSON_Delete(root);
    *problem = "is not a JSON object";
    return "";
  }
  std::string out;
  const cJSON* brain = cJSON_GetObjectItemCaseSensitive(root, "brain");
  const cJSON* p = cJSON_GetObjectItemCaseSensitive(brain, "system_prompt");
  const bool guardrails = cJSON_GetObjectItemCaseSensitive(brain, "guardrails");
  if (brain && !cJSON_IsObject(brain)) *problem = "brain is not an object";
  else if (p && !cJSON_IsString(p)) *problem = "brain.system_prompt is not text";
  else if (p) out = p->valuestring;
  const bool present = p != nullptr;
  cJSON_Delete(root);
  if (*problem) return "";

  // cJSON hands out C strings, so a NUL would cut the text short without a word.
  bool control = present && manifest.find("\\u0000") != std::string::npos;
  // The other control characters travel as six bytes each.
  for (const char c : out)
    control |= static_cast<unsigned char>(c) < 0x20 && !std::strchr("\t\r\n", c);
  if (control)
    *problem = "brain.system_prompt has a control character";
  else if (out.size() > kMaxSystemPrompt)
    *problem = "brain.system_prompt is over 1024 bytes";
  // A file saved as Latin-1 parses, and then the API refuses every question.
  else if (!utf8_ok(out))
    *problem = "brain.system_prompt is not UTF-8";
  if (*problem || out.find_first_not_of(" \t\r\n") == std::string::npos) out.clear();
  // A buddy facing the public would look restricted without being it.
  if (!*problem && guardrails)
    *problem = "brain.guardrails is not read yet: write it in system_prompt";
  return out;
}

// "language" in pack.json: two lowercase letters, as in ISO 639-1, or empty. Nothing
// else gets by: it is written as it is into a request.
inline std::string parse_language(const std::string& manifest) {
  std::string out;
  cJSON* root = depth_ok(manifest.c_str()) ? cJSON_Parse(manifest.c_str()) : nullptr;
  get_string(root, "language", out);
  cJSON_Delete(root);
  const auto letter = [](char c) { return c >= 'a' && c <= 'z'; };
  if (out.size() != 2 || !letter(out[0]) || !letter(out[1])) out.clear();
  return out;
}

// "voice" in pack.json: the voice to speak with, one for each provider because their
// names mean nothing to the other. Empty: the owner's.
struct Voices {
  std::string elevenlabs;
  std::string openai;
  bool ignored = false;   // it brings one that is not used
};

// One goes into a URL and the other into a request, as they are. The same rule as
// voice_ok() in config.cpp.
constexpr size_t kMaxVoice = 64;

inline bool voice_ok(const std::string& id) {
  // An API key pasted in the wrong place: packs are shared, and anyone on the network reads them.
  if (id.compare(0, 3, "sk_") == 0 || id.compare(0, 3, "sk-") == 0) return false;
  for (const char c : id)
    if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '-' || c == '_'))
      return false;
  return id.size() <= kMaxVoice;
}

inline Voices parse_voices(const std::string& manifest) {
  Voices out;
  cJSON* root = depth_ok(manifest.c_str()) ? cJSON_Parse(manifest.c_str()) : nullptr;
  const cJSON* voice = cJSON_GetObjectItemCaseSensitive(root, "voice");
  const bool brings = voice != nullptr;
  get_string(voice, "elevenlabs", out.elevenlabs, kMaxVoice);
  get_string(voice, "openai", out.openai, kMaxVoice);
  cJSON_Delete(root);
  for (std::string* v : {&out.elevenlabs, &out.openai})
    if (!voice_ok(*v)) v->clear();
  out.ignored = brings && out.elevenlabs.empty() && out.openai.empty();
  return out;
}

// The faces for what the buddy is doing, by their names. Empty: the pack does not say.
struct Moments {
  std::string thinking;
  std::string listening;
  std::string timer;
};

inline Moments parse_moments(const std::string& manifest) {
  Moments out;
  cJSON* root = depth_ok(manifest.c_str()) ? cJSON_Parse(manifest.c_str()) : nullptr;
  const cJSON* moments = cJSON_GetObjectItemCaseSensitive(root, "moments");
  get_string(moments, "thinking", out.thinking);
  get_string(moments, "listening", out.listening);
  get_string(moments, "timer", out.timer);
  cJSON_Delete(root);
  return out;
}

// What the firmware itself has to say, in the pack's own words. Same order as Phrase.
constexpr const char* kPhrases[] = {"timer", "cannot", "timers_full", "no_clock"};
constexpr size_t kPhraseCount = sizeof kPhrases / sizeof *kPhrases;
constexpr size_t kMaxPhrase = 120;
struct Phrases {
  std::string text[kPhraseCount];   // empty: the pack does not say
};

inline Phrases parse_phrases(const std::string& manifest) {
  Phrases out;
  cJSON* root = depth_ok(manifest.c_str()) ? cJSON_Parse(manifest.c_str()) : nullptr;
  const cJSON* phrases = cJSON_GetObjectItemCaseSensitive(root, "phrases");
  for (size_t i = 0; i < kPhraseCount; i++) {
    const cJSON* it = cJSON_GetObjectItemCaseSensitive(phrases, kPhrases[i]);
    if (cJSON_IsString(it) && strlen(it->valuestring) <= kMaxPhrase && utf8_ok(it->valuestring))
      out.text[i] = it->valuestring;
  }
  cJSON_Delete(root);
  return out;
}

// The words of the format, in the order of each enum. An unknown one is the first.
constexpr const char* kShapes[] = {"round", "heart", "star", "cross", "arc"};
constexpr const char* kFills[] = {"shade", "two", "rainbow"};
constexpr const char* kMouths[] = {"none", "smile", "sad", "flat", "open", "cat", "teeth"};
constexpr const char* kPupils[] = {"none", "round", "slit", "shine"};
constexpr const char* kAnims[] = {"solid", "breathe", "spin", "pulse", "flow", "off"};

template <class E, size_t N>
void get_word(const cJSON* o, const char* key, const char* const (&words)[N], E& out) {
  std::string v;
  get_string(o, key, v);
  for (size_t i = 0; i < N; i++)
    if (v == words[i]) out = static_cast<E>(i);
}

inline void get_bool(const cJSON* o, const char* key, bool& out) {
  const cJSON* it = cJSON_GetObjectItemCaseSensitive(o, key);
  if (cJSON_IsBool(it)) out = cJSON_IsTrue(it) != 0;
}

inline bool get_color(const cJSON* o, const char* key, Rgb& out) {
  const cJSON* it = cJSON_GetObjectItemCaseSensitive(o, key);
  return cJSON_IsString(it) && parse_hex_color(it->valuestring, out);
}

// All of an expression but its name and what it says.
inline void parse_face(const cJSON* it, Emotion& e) {
  const cJSON* eye = cJSON_GetObjectItemCaseSensitive(it, "eye");
  if (cJSON_IsObject(eye)) {
    // Bounds are the renderer's, not the format's: the panel is 240 px and
    // openness is a percentage. A pack asking for a 9000 px eye gets 120.
    get_int(eye, "width", e.eye.width, 1, 120);
    get_int(eye, "height", e.eye.height, 1, 120);
    // Floor of 1, not 0: the renderer divides by height * openness to place
    // the lift, so a zero here is a division by zero that turns into an
    // infinite offset and blanks BOTH eyes -- a fully black panel from a
    // field that was individually inside its range.
    get_int(eye, "openness", e.eye.openness, 1, 100);
    get_int(eye, "lift", e.eye.lift, 0, 60);
    get_int(eye, "brow", e.eye.brow, -1, 1);
    get_word(eye, "shape", kShapes, e.eye.shape);
    get_int(eye, "corner", e.eye.corner, 0, 50);
    get_int(eye, "count", e.eye.count, 1, 2);
    get_int(eye, "gap", e.eye.gap, 0, 90);
    get_int(eye, "y", e.eye.y, -60, 60);
    get_int(eye, "tilt", e.eye.tilt, -45, 45);
    get_int(eye, "second", e.eye.second, 20, 200);
  }
  get_int(it, "blink_ms", e.blink_period_ms, 200, 60000);
  get_string(it, "mood", e.mood);
  Rgb c;
  if (get_color(it, "color", c)) { e.r = c.r; e.g = c.g; e.b = c.b; }
  if (get_color(it, "color2", c)) { e.r2 = c.r; e.g2 = c.g; e.b2 = c.b; }
  get_word(it, "fill", kFills, e.fill);
  get_bool(it, "flow", e.flow);
  get_word(it, "mouth", kMouths, e.mouth);
  get_bool(it, "cheeks", e.cheeks);
  get_word(it, "pupil", kPupils, e.pupil);
  get_int(it, "pupil_size", e.pupil_size, 10, 90);
}

// All of a mood but its name.
inline void parse_mood(const cJSON* it, Mood& m) {
  std::string anim;
  get_string(it, "anim", anim);
  m.anim = parse_anim(anim);

  // Two ring frames is the floor, and it has to be: at one frame the phase
  // advances by exactly 1.0 and floor() puts it straight back to zero, so
  // the ring FREEZES instead of strobing. kMinPeriodMs is derived from the
  // ring's frame time in mood_model.h so the two cannot drift apart.
  get_int(it, "period_ms", m.period_ms, kMinPeriodMs, 600000);
  get_float(it, "floor", m.floor, 0.0f, 1.0f);
  get_bool(it, "spread", m.spread);

  // Only the two documented values mean anything; anything else keeps the
  // default AND says so, because a typo here renders a wrong direction with
  // no other symptom.
  std::string dir;
  get_string(it, "dir", dir);
  if (dir == "ccw") m.dir = -1;
  else if (!dir.empty() && dir != "cw") m.unknown_dir = true;

  const cJSON* colors = cJSON_GetObjectItemCaseSensitive(it, "colors");
  if (cJSON_IsArray(colors)) {
    for (const cJSON* c = colors->child; c; c = c->next) {
      if (m.colors.size() >= kMaxColors) break;
      Rgb rgb;
      if (cJSON_IsString(c) && parse_hex_color(c->valuestring, rgb))
        m.colors.push_back(rgb);
    }
  }
}

// { "<name>": { "eye": {...}, "blink_ms": N, "color": "#rrggbb",
//               "mood": "...", ... }, ... }   -- docs/pack-format.md has them all
// `problems`, if given, gets a line for each face left out for its name.
inline bool parse_expressions(const char* json, std::vector<Emotion>& out,
                              std::vector<std::string>* problems = nullptr) {
  out.clear();
  if (!depth_ok(json)) return false;
  cJSON* root = cJSON_Parse(json);
  if (!root) return false;
  if (!cJSON_IsObject(root)) { cJSON_Delete(root); return false; }

  for (const cJSON* it = root->child; it; it = it->next) {
    if (out.size() >= kMaxEntries) break;
    if (!it->string || !cJSON_IsObject(it)) continue;

    Emotion e;
    e.name = it->string;
    // The brain sends every name to the API, and one it refuses would cost every
    // answer, not one face.
    const char* bad = nullptr;
    if (!utf8_ok(e.name)) bad = "is not UTF-8";
    else if (!name_ok(e.name)) bad = "is empty, too long or not a file name";
    else if (std::any_of(out.begin(), out.end(),
                         [&](const Emotion& o) { return o.name == e.name; }))
      bad = "is repeated";
    if (bad) {
      if (problems)
        problems->push_back("face left out: \"" + e.name.substr(0, kMaxName) + "\" " + bad);
      continue;
    }

    parse_face(it, e);
    out.push_back(std::move(e));
  }
  cJSON_Delete(root);
  return !out.empty();
}

// { "<name>": { "anim": "...", "period_ms": N, "floor": F,
//               "dir": "cw"|"ccw", "colors": ["#rrggbb", ...] }, ... }
// `bare_map` says whether a document with no "moods" member may be read as one
// -- true for a standalone moods file, false for the manifest. The caller
// knows which file it opened; the parser cannot tell, and guessing was a real
// hazard: applied to the manifest, `{"id":"zero","expressions":{...}}` turned
// every top-level key into a mood and replaced the four built-ins with one
// called "expressions". A single typo -- "mood" for "moods" -- did it.
inline bool parse_moods(const char* json, std::vector<Mood>& out,
                        bool bare_map = false) {
  out.clear();
  if (!depth_ok(json)) return false;
  cJSON* root = cJSON_Parse(json);
  if (!root) return false;

  const cJSON* obj = cJSON_IsObject(root)
                         ? cJSON_GetObjectItemCaseSensitive(root, "moods")
                         : nullptr;
  if (!cJSON_IsObject(obj) && bare_map) obj = root;
  if (!cJSON_IsObject(obj)) { cJSON_Delete(root); return false; }

  for (const cJSON* it = obj->child; it; it = it->next) {
    if (out.size() >= kMaxEntries) break;
    if (!it->string || !cJSON_IsObject(it)) continue;

    Mood m;
    m.name = it->string;
    if (!name_ok(m.name)) continue;

    parse_mood(it, m);
    out.push_back(std::move(m));
  }
  cJSON_Delete(root);
  return !out.empty();
}

}  // namespace packparse
}  // namespace buddy
