#include "pack.h"

#include <cstdio>
#include <cstring>
#include <algorithm>
#include <mutex>
#include <string>
#include <sys/stat.h>
#include <vector>

#include "bus.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "esp_random.h"
#include "pack_edit.h"
#include "pack_lines.h"
#include "pack_parse.h"
#include "pack_store.h"
#include "sdkconfig.h"

static const char* TAG = "pack";

#ifndef BUDDY_FLASH   // the host test points it at a temporary directory
#define BUDDY_FLASH "/flash"
#endif

extern const char zero_pack_start[] asm("_binary_zero_pack_bin_start");
extern const char zero_pack_end[] asm("_binary_zero_pack_bin_end");

namespace buddy {
namespace {

constexpr char kPacks[] = BUDDY_FLASH "/packs";

// What tasks other than the bus's read.
std::mutex s_mu;
std::string s_active = kFactoryPack;
std::string s_system_prompt;
packparse::Moments s_moments;
packparse::Phrases s_phrases;
std::string s_language;
packparse::Voices s_voices;

bool s_went_back = false;
std::string s_failed;   // the pack that took the board down, until it is chosen again

// The pack there was before the last change. Kept through a crash, and only looked
// at after one.
RTC_NOINIT_ATTR char s_previous[packparse::kMaxName + 1];

bool (*s_save_active)(const std::string&) = nullptr;

std::string root_of(const std::string& id) { return std::string(kPacks) + "/" + id; }

// Packs live in a 4 MB partition, but a config file that big is a bug or an
// attack, and read_file() runs before the face is up. 64 KB is generous for
// JSON and small enough to fail fast.
constexpr long kMaxFileBytes = 64 * 1024;

// `out` is empty whenever this returns false: callers go on with it.
bool read_file(const std::string& path, std::string& out, long max_bytes = kMaxFileBytes) {
  out.clear();
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return false;
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
  const long len = ftell(f);
  if (len <= 0 || len > max_bytes) {
    if (len > max_bytes) ESP_LOGW(TAG, "%s is %ld bytes — ignored", path.c_str(), len);
    fclose(f);
    return false;
  }
  rewind(f);
  out.assign(static_cast<size_t>(len), '\0');
  const size_t got = fread(&out[0], 1, static_cast<size_t>(len), f);
  fclose(f);
  out.resize(got);
  // Everything downstream passes c_str() to cJSON, so a NUL in the middle
  // would silently discard the rest of the file -- and the truncated prefix
  // can still parse as valid JSON, which is the worst version of that.
  if (out.find('\0') != std::string::npos) {
    ESP_LOGW(TAG, "%s has an embedded NUL — ignored", path.c_str());
    out.clear();
    return false;
  }
  return got > 0;
}

// A relative path from the manifest, screened. The manifest is pack data, so
// "../../flash/reflexes/main.be" is a thing a pack can ask for; only a plain
// relative path under the pack root is allowed.
bool rel_path_ok(const std::string& p) {
  if (p.empty() || p.size() > 128) return false;
  if (p[0] == '/' || p.find("..") != std::string::npos) return false;
  for (const char c : p)
    if (static_cast<unsigned char>(c) < 0x20) return false;
  return true;
}

// The manifest says where the expression map lives. Reading the key rather
// than hardcoding the path matters because packs/zero declares it: a key that
// the loader ignores teaches pack authors something false.
std::string expressions_path(const std::string& json) {
  const std::string fallback = "faces/expressions.json";
  cJSON* root = packparse::parse_object(json);   // counts the nesting first
  if (!root) return fallback;
  std::string out = fallback;
  const cJSON* ex = cJSON_GetObjectItemCaseSensitive(root, "expressions");
  if (cJSON_IsObject(ex)) {
    const cJSON* map = cJSON_GetObjectItemCaseSensitive(ex, "map");
    if (cJSON_IsString(map) && map->valuestring && rel_path_ok(map->valuestring) &&
        !std::strstr(map->valuestring, "pack.json"))   // a change writes both files
      out = map->valuestring;
  }
  cJSON_Delete(root);
  return out;
}

// set_emotions() refuses a table with no "neutral", but by then it has already
// taken the vector. Checked here so the decision happens before anything is
// applied.
bool has_neutral(const std::vector<Emotion>& v) {
  for (const Emotion& e : v)
    if (e.name == "neutral") return true;
  return false;
}

// Like the sentences: a bad one costs the character, never the face.
void use_system_prompt(const std::string& prompt) {
  if (prompt.empty()) ESP_LOGW(TAG, "no character in this pack — using the built-in one");
  else ESP_LOGI(TAG, "character from pack.json, %u bytes", static_cast<unsigned>(prompt.size()));
  std::lock_guard<std::mutex> lock(s_mu);
  s_system_prompt = prompt;
}

// A board whose PSRAM failed still boots and draws, but only if this leaves the
// internal RAM to the face: 115 KB in one block, asked for after the pack loads.
constexpr size_t kLinesBytesNoPsram = 16 * 1024;

packparse::PackLines read_all_lines(const std::string& base, const std::string& manifest,
                                    const std::string& map,
                                    const std::vector<std::string>& names,
                                    const std::string& instead = "",
                                    const std::string& text = "") {
  const bool psram = heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0;
  const size_t budget = psram ? packparse::kMaxLinesBytes : kLinesBytesNoPsram;
  const long max_file = psram ? kMaxFileBytes : static_cast<long>(kLinesBytesNoPsram);
  packparse::PackLines p = packparse::read_lines(
      manifest, map, names,
      [&](const std::string& path, std::string& out) {
        if (path == instead) {   // not saved yet
          out = text;
          return !out.empty();
        }
        return read_file(base + "/" + path, out, max_file);
      },
      budget);
  if (!psram)
    for (auto& o : p.opts) o.second.use_markov = false;
  return p;
}

// Whatever is wrong here costs sentences, never the face: it is logged and the
// rest of the pack stands.
void use_lines(packparse::PackLines p) {
  if (!set_lines(std::move(p.banks), p.pools, p.opts, esp_random())) {
    clear_lines();   // or it would go on with those of the pack before
    ESP_LOGW(TAG, "no sentences in this pack");
    return;
  }
  const LineStats s = lines_stats();
  ESP_LOGI(TAG, "%u sentences for %u expressions, %u chains, %u bytes",
           static_cast<unsigned>(s.lines), static_cast<unsigned>(s.banks),
           static_cast<unsigned>(s.chains), static_cast<unsigned>(s.bytes));
}

std::vector<std::string> face_names() {
  std::vector<std::string> names;
  const Emotions faces = emotions();
  for (const Emotion& e : *faces) names.push_back(e.name);
  return names;
}

// While the web UI tries a face that is not saved, the saved tables. The bus
// task's, like everything about a try.
Emotions s_kept_faces;
Moods s_kept_moods;
std::string s_trying;      // the expression
bool s_tried = false;      // its own event went by: the next other face ends it

void stop_trying() {
  if (s_kept_faces) set_emotions(s_kept_faces);
  if (s_kept_moods) set_moods(s_kept_moods);
  s_kept_faces.reset();
  s_kept_moods.reset();
  s_trying.clear();
  s_tried = false;
}

bool save_file(const std::string& path, const std::string& text) {
  return packstore::write_file(path, text.data(), text.size());
}

void use_pack(const std::string& id) {
  std::lock_guard<std::mutex> lock(s_mu);
  s_active = id;
}

// `wanted`, or the first of wanted-2, wanted-3... that is not there. One that is
// may be somebody's work: a factory reset forgets which pack was active.
std::string free_id(const std::string& wanted) {
  std::string id = wanted;
  for (int n = 2; packstore::exists(root_of(id)); n++) {
    if (n > 99) return "";
    id = wanted + "-" + std::to_string(n);
  }
  return id;
}

// Another pack like `from`, called `name`. Its id, or empty. `reflexes`, if not
// empty, takes the place of the ones it had.
std::string copy_pack(const std::string& from, const std::string& wanted, const std::string& name,
                      const std::string& reflexes = "") {
  const std::string id = free_id(wanted);
  const std::string staged = root_of(".new");
  std::string manifest;
  packstore::remove_tree(staged);
  const bool ok =
      !id.empty() && packstore::copy_tree(root_of(from), staged) &&
      read_file(staged + "/pack.json", manifest) &&
      !(manifest = packparse::with_identity(manifest, id, name)).empty() &&
      save_file(staged + "/pack.json", manifest) &&
      (reflexes.empty() || save_file(staged + "/reflexes/main.be", reflexes)) &&
      rename(staged.c_str(), root_of(id).c_str()) == 0;
  if (ok) return id;
  packstore::remove_tree(staged);
  ESP_LOGE(TAG, "could not copy %s", from.c_str());
  return "";
}

// A copy of zero, active.
bool own_copy(const std::string& reflexes) {
  const std::string id = copy_pack(kFactoryPack, kOwnPack, kOwnPackName, reflexes);
  if (id.empty()) return false;
  if (!s_save_active || !s_save_active(id)) {
    packstore::remove_tree(root_of(id));
    ESP_LOGE(TAG, "could not save which pack is active");
    return false;
  }
  use_pack(id);
  ESP_LOGI(TAG, "%s is now the active pack", id.c_str());
  return true;
}

// The main.be of every packs/zero there was while it lived in the root, as FNV-1a.
// One of these is not the owner's work, and a copy of it would keep the buddy on
// old reflexes for good. The list is closed: later ones never were there.
constexpr uint32_t kOldReflexes[] = {
    0x24da2f4a, 0xaa26d629, 0x96e3fa81, 0xbfc79ee8, 0x20bee8a6,
    0xdc865d92, 0x977b75b2, 0x543a9d41, 0xcea2c200, 0x648cde86,
};

bool came_with_firmware(const std::string& reflexes) {
  uint32_t hash = 2166136261u;
  for (const char c : reflexes) hash = (hash ^ static_cast<unsigned char>(c)) * 16777619u;
  for (const uint32_t old : kOldReflexes)
    if (hash == old) return true;
  return false;
}

// Boards from before /flash/packs had one pack, in the root, and the web UI
// could only write its reflexes. Theirs are kept and the rest was zero's.
void move_old_layout() {
  const std::string old = BUDDY_FLASH "/reflexes";
  std::string reflexes;
  if (packstore::read_file(old + "/main.be", &reflexes) && !reflexes.empty() &&
      !came_with_firmware(reflexes) && !own_copy(reflexes))
    return;   // still there for the next boot
  for (const char* name : {"/reflexes", "/pack.json", "/faces", "/lines"})
    packstore::remove_tree(std::string(BUDDY_FLASH) + name);
}

// An id comes from NVS or from a request, and it becomes a path.
bool is_pack(const std::string& id) {
  return packparse::name_ok(id) && id[0] != '.' && !packstore::ends_with(id, ".new") &&
         packstore::exists(root_of(id) + "/pack.json");
}

std::vector<std::string> all_packs() {
  std::vector<std::string> out;
  for (const std::string& name : packstore::names_in(kPacks))
    if (is_pack(name)) out.push_back(name);
  std::sort(out.begin(), out.end());
  return out;
}

// Small blocks go to internal RAM first, and reading a pack takes many while
// WiFi and TLS live on what is left. For as long as this is alive, they do not.
struct SpareInternalRam {
#if CONFIG_SPIRAM_USE_MALLOC
  // 0 and not a small size: a JSON tree is hundreds of blocks of 40 bytes.
  SpareInternalRam() { heap_caps_malloc_extmem_enable(0); }
  ~SpareInternalRam() { heap_caps_malloc_extmem_enable(CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL); }
#else
  SpareInternalRam() {}
#endif
};

// All of a pack in memory, so that nothing of it is in use until all of it is read.
struct Tables {
  std::vector<Emotion> faces;   // the built-in ones, if the pack brings none
  std::vector<Mood> moods;
  std::string prompt;
  std::string language;
  packparse::Voices voices;
  packparse::Moments moments;
  packparse::Phrases phrases;
  packparse::PackLines lines;
  bool any = false;             // there was something to read
};

// Null, or the name of what is wrong: then it is not to be used at all.
const char* read_pack(const std::string& base, Tables* out) {

  // Parse BOTH files before applying EITHER. Applying as it went let a pack
  // with good moods and a broken expression map install its moods over the
  // built-ins while the built-in expressions stayed -- and the built-ins ask
  // for "calm", which that pack need not define. The ring then sat on one
  // mood forever, logging a warning per face change. Half a pack is worse
  // than none, and "fallo = no pasa nada" has to mean the whole pack.
  std::string json, map_json;
  std::string emo_rel = "faces/expressions.json";
  std::vector<Mood> moods_new;
  bool have_moods = false;
  bool moods_present = false;   // the manifest declared a "moods" section
  if (read_file(base + "/pack.json", json)) {
    out->any = true;
    if (packparse::too_new(json)) {
      ESP_LOGW(TAG, "%s is for a newer firmware", base.c_str());
      return "pack.newer";
    }
    emo_rel = expressions_path(json);
    moods_present = packparse::has_object_member(json.c_str(), "moods");
    // bare_map = false: this is the manifest. Read as a bare mood map, every
    // top-level key ("id", "name", "expressions") becomes a mood.
    if (packparse::parse_moods(json.c_str(), moods_new, /*bare_map=*/false))
      have_moods = true;
  }

  std::vector<Emotion> emos_new;
  std::vector<std::string> problems;
  bool have_emos = false;
  bool emos_present = false;    // the expressions file exists on flash
  if (read_file(base + "/" + emo_rel, map_json)) {
    emos_present = out->any = true;
    if (!packparse::parse_expressions(map_json.c_str(), emos_new, &problems)) {
      ESP_LOGW(TAG, "%s did not parse", emo_rel.c_str());
    } else if (!has_neutral(emos_new)) {
      // The one refusal worth naming out loud: the renderer starts at neutral.
      ESP_LOGW(TAG, "expressions have no \"neutral\"");
    } else {
      have_emos = true;
    }
  }

  for (const std::string& p : problems) ESP_LOGW(TAG, "%s", p.c_str());

  // A PRESENT section that did not yield a usable table is a broken pack, not a
  // partial one -- the author meant to ship it -- so reject the whole load rather
  // than install a good half under a manifest that intended both. An OMITTED
  // section (the expressions file absent, or no "moods" in the manifest) is a
  // deliberate partial pack and is allowed, with the built-in table: if the other
  // one names moods it does not define, that degrades the documented way -- the
  // ring keeps the current mood and warns -- instead of being rejected.
  if ((moods_present && !have_moods) || (emos_present && !have_emos)) {
    ESP_LOGW(TAG, "%s has a malformed section — not using it", base.c_str());
    return "pack.broken";
  }

  for (const Mood& m : moods_new)
    if (m.unknown_dir)
      ESP_LOGW(TAG, "mood \"%s\": dir is neither cw nor ccw — spinning cw",
               m.name.c_str());
  ESP_LOGI(TAG, "%s: %d moods, %d expressions", base.c_str(), static_cast<int>(moods_new.size()),
           static_cast<int>(emos_new.size()));

  out->faces = have_emos ? std::move(emos_new) : builtin_emotions();
  out->moods = have_moods ? std::move(moods_new) : builtin_moods();
  const char* problem = nullptr;
  out->prompt = packparse::parse_system_prompt(json, &problem);
  if (problem) ESP_LOGW(TAG, "pack.json: %s", problem);
  out->language = packparse::parse_language(json);
  if (out->language.empty()) ESP_LOGI(TAG, "pack.json: no language of two letters, so the voice guesses it");
  out->voices = packparse::parse_voices(json);
  if (out->voices.ignored) ESP_LOGW(TAG, "pack.json: nothing to use in \"voice\", so it is the owner's");
  out->moments = packparse::parse_moments(json);
  out->phrases = packparse::parse_phrases(json);
  // The sentences go with the expressions the buddy ends up with.
  std::vector<std::string> names;
  for (const Emotion& e : out->faces) names.push_back(e.name);
  for (const std::string* face : {&out->moments.thinking, &out->moments.listening, &out->moments.timer})
    if (!face->empty() && std::find(names.begin(), names.end(), *face) == names.end())
      ESP_LOGW(TAG, "moments: no expression \"%s\" — using neutral", face->c_str());
  out->lines = read_all_lines(base, json, map_json, names);
  for (const std::string& what : out->lines.problems) ESP_LOGW(TAG, "%s", what.c_str());
  out->any |= !out->lines.banks.empty();
  return nullptr;
}

void use_tables(Tables t) {
  stop_trying();
  set_moods(std::move(t.moods));   // first: the faces ask for them
  set_emotions(std::move(t.faces));
  use_system_prompt(t.prompt);
  {
    std::lock_guard<std::mutex> lock(s_mu);
    s_moments = std::move(t.moments);
    s_phrases = std::move(t.phrases);
    s_language = std::move(t.language);
    s_voices = std::move(t.voices);
  }
  use_lines(std::move(t.lines));
}

// How many packs, and how big one that is uploaded: it is all in memory at once.
constexpr size_t kMaxPacks = 32;
constexpr size_t kMaxPackBytes = 256 * 1024;
constexpr size_t kMaxPackBytesNoPsram = 24 * 1024;

// A full flash refuses every save, also of one sentence, and the next firmware
// could not bring its zero.
constexpr size_t kSpareFlash = 256 * 1024;

bool room_for(size_t bytes) {
  size_t total = 0, used = 0;
  return esp_littlefs_info("storage", &total, &used) != ESP_OK || used + bytes + kSpareFlash <= total;
}

ReflexSwap s_swap_reflexes = nullptr;

}  // namespace

std::string pack_active() {
  std::lock_guard<std::mutex> lock(s_mu);
  return s_active;
}

std::string pack_root() { return root_of(pack_active()); }

std::string pack_system_prompt() {
  std::lock_guard<std::mutex> lock(s_mu);
  return s_system_prompt;
}

std::string pack_language() {
  std::lock_guard<std::mutex> lock(s_mu);
  return s_language;
}

std::string pack_voice(VoiceOf provider) {
  std::lock_guard<std::mutex> lock(s_mu);
  return provider == VoiceOf::kOpenAi ? s_voices.openai : s_voices.elevenlabs;
}

std::string pack_moment(Moment moment) {
  std::string face;
  {
    std::lock_guard<std::mutex> lock(s_mu);
    face = moment == Moment::kThinking    ? s_moments.thinking
           : moment == Moment::kListening ? s_moments.listening
                                          : s_moments.timer;
  }
  return emotion_index(face.c_str()) >= 0 ? face : "neutral";   // it may have been deleted
}

std::string pack_phrase(Phrase phrase) {
  std::lock_guard<std::mutex> lock(s_mu);
  return s_phrases.text[static_cast<size_t>(phrase)];
}

std::string pack_failed() {
  std::lock_guard<std::mutex> lock(s_mu);
  return s_failed;
}

bool pack_went_back() {
  std::lock_guard<std::mutex> lock(s_mu);
  return s_went_back;
}

void pack_start(const std::string& saved, bool (*save_active)(const std::string&), bool go_back) {
  s_save_active = save_active;
  mkdir(kPacks, 0755);   // there already, or there is no flash
  std::vector<packstore::File> zero;
  if (!packstore::read_image(zero_pack_start, zero_pack_end - zero_pack_start, &zero) ||
      !packstore::install(root_of(kFactoryPack), zero))
    ESP_LOGE(TAG, "could not put zero in flash");

  std::string active = saved;
  if (go_back) {
    active.assign(s_previous, strnlen(s_previous, sizeof s_previous));
    if (active == saved || !is_pack(active)) active = kFactoryPack;
    if (active != saved) {
      ESP_LOGE(TAG, "%.48s took the board down — back to %s", saved.c_str(), active.c_str());
      s_failed = saved;
      s_went_back = true;
      if (s_save_active) s_save_active(active);
    }
  }
  if (is_pack(active)) use_pack(active);
  else ESP_LOGW(TAG, "no pack \"%.48s\" — using zero", active.c_str());
  move_old_layout();
  for (const std::string& name : packstore::names_in(kPacks))   // a power cut's
    if (packstore::ends_with(name, ".new")) packstore::remove_tree(root_of(name));

  // A face that is being tried lasts until the next one. Those that were already
  // in the queue come before it.
  static const HandlerId once = bus().subscribe("face.emotion", [](const Event& ev) {
    if (ev.payload == s_trying) s_tried = true;
    else if (s_tried) stop_trying();
  });
  (void)once;

  if (!pack_read_from(pack_root().c_str()) && pack_active() != kFactoryPack) {
    ESP_LOGW(TAG, "%s does not load — using zero", pack_active().c_str());
    use_pack(kFactoryPack);
    pack_read_from(pack_root().c_str());
  }
  // Also saved: the id of one that is gone is free, and the next pack that got it
  // would be in use, code and all, without anybody choosing it.
  if (pack_active() == kFactoryPack && active != kFactoryPack && is_pack(kFactoryPack) && s_save_active)
    s_save_active(kFactoryPack);
}

bool pack_make_own() { return pack_active() != kFactoryPack || own_copy(""); }

PackChange pack_change(const char* sent, size_t size) {
  using Status = PackChange::Status;
  SpareInternalRam spare;
  const std::string body(sent, size);
  packparse::PackEdit edit;
  if (const char* wrong = packparse::parse_edit(body, &edit)) return {Status::kWrong, wrong};

  stop_trying();
  const std::string& name = edit.expression;
  const std::string bank_name = packparse::bank_file(name);
  const std::string mood = packparse::own_mood(name);
  const Emotions faces = emotions();
  const bool known = emotion_index(faces, name.c_str()) >= 0;
  if (!name.empty() && !known) {
    if (!edit.face) return {Status::kWrong, "expression"};
    if (!packparse::name_ok(name) || !packparse::utf8_ok(name) || bank_name.empty())
      return {Status::kWrong, "expression.name"};
    if (faces->size() >= packparse::kMaxEntries) return {Status::kWrong, "expression.many"};
    for (const Emotion& e : *faces)   // "huraño" and "hurano" would share their sentences
      if (packparse::bank_file(e.name) == bank_name) return {Status::kWrong, "expression.name"};
  }
  if (edit.lines && bank_name.empty()) return {Status::kWrong, "expression"};
  if (edit.lights && mood.size() > packparse::kMaxName) return {Status::kWrong, "expression.name"};

  // Everything is worked out before anything is written.
  const std::string from = pack_root();
  std::string manifest, map;
  if (!read_file(from + "/pack.json", manifest)) return {Status::kFailed};
  const std::string map_path = expressions_path(manifest);
  read_file(from + "/" + map_path, map);

  // Its own lights go when it does, or when it takes others.
  const bool drop_lights =
      (edit.remove || (edit.face && !edit.lights && edit.face->mood != mood)) &&
      mood_index(mood.c_str()) >= 0 &&
      std::none_of(faces->begin(), faces->end(),
                   [&](const Emotion& e) { return e.name != name && e.mood == mood; });
  const bool to_voices = edit.elevenlabs_voice || edit.openai_voice;
  const bool to_manifest = edit.system_prompt || to_voices || edit.lights || drop_lights;
  const auto edited = [&](const std::string& json) {
    if (edit.system_prompt) return packparse::with_system_prompt(json, *edit.system_prompt);
    if (to_voices) return packparse::with_voices(json, edit);
    if (drop_lights) return packparse::without_mood(json, mood);
    return packparse::with_mood(json, mood, *edit.lights, builtin_moods());
  };
  std::string prompt;
  if (to_manifest) {
    manifest = edited(manifest);
    if (edit.lights && manifest.empty()) return {Status::kWrong, "lights"};
    if (to_voices && manifest.empty()) return {Status::kFailed};
  }
  if (edit.system_prompt) {
    const char* problem = nullptr;
    prompt = packparse::parse_system_prompt(manifest, &problem);
    if (prompt.empty()) return {Status::kWrong, "system_prompt"};
  }

  const bool to_map = edit.face || edit.lights || edit.use_markov || edit.remove;
  if (to_map) {
    if (edit.face || edit.lights) {
      Emotion face = edit.face ? *edit.face : (*faces)[emotion_index(faces, name.c_str())];
      if (edit.lights) face.mood = mood;
      map = packparse::with_face(map, name, face);
    }
    if (edit.use_markov) map = packparse::with_use_markov(map, name, *edit.use_markov);
    if (edit.remove) map = packparse::without_member(map, name);
    if (map.empty()) return {Status::kWrong, "expression"};   // it has no expressions of its own
  }
  std::vector<Emotion> new_faces;
  std::vector<Mood> new_moods;
  if (to_map && (!packparse::parse_expressions(map.c_str(), new_faces) || !has_neutral(new_faces)))
    return {Status::kFailed};
  if ((edit.lights || drop_lights) && !packparse::parse_moods(manifest.c_str(), new_moods))
    new_moods = builtin_moods();   // as in the next boot
  if (edit.lights && std::none_of(new_moods.begin(), new_moods.end(),
                                  [&](const Mood& m) { return m.name == mood; }))
    return {Status::kWrong, "lights"};   // there are too many

  packparse::PackLines p;
  const bool to_lines = edit.lines || edit.use_markov || edit.remove || (!name.empty() && !known);
  if (to_lines) {
    std::vector<std::string> names;
    if (to_map) for (const Emotion& e : new_faces) names.push_back(e.name);
    else names = face_names();
    p = read_all_lines(from, manifest, map, names, edit.lines ? "lines/" + bank_name : "",
                       edit.lines ? *edit.lines : "");
    // It leaves out whatever does not fit, and that may be another one.
    if (edit.lines && !edit.lines->empty() && p.left_out) return {Status::kWrong, "lines.total"};
  }

  if (!pack_make_own()) return {Status::kFailed};
  const std::string to = pack_root();
  // Again and not `manifest`: the copy has a name of its own. Empty is out of
  // memory, and saving that would leave no pack.
  if (to_manifest && (!read_file(to + "/pack.json", manifest) || (manifest = edited(manifest)).empty()))
    return {Status::kFailed};
  mkdir((to + "/lines").c_str(), 0755);

  // All written before any is put in place, or a full flash would answer "not
  // saved" and keep half of it for the next boot. The manifest first: a mood that
  // no expression asks for yet does nothing.
  std::vector<std::pair<std::string, const std::string*>> files;
  if (to_manifest) files.push_back({to + "/pack.json", &manifest});
  if (edit.lines && !edit.lines->empty()) files.push_back({to + "/lines/" + bank_name, &*edit.lines});
  if (to_map) files.push_back({to + "/" + map_path, &map});
  for (const auto& f : files)   // written here with spaces, and the next boot would not read it
    if (f.second->size() > static_cast<size_t>(kMaxFileBytes)) return {Status::kFailed};
  for (size_t i = 0; i < files.size(); i++) {
    if (packstore::stage(files[i].first, files[i].second->data(), files[i].second->size())) continue;
    while (i > 0) packstore::unstage(files[--i].first);
    return {Status::kFailed};
  }
  bool ok = true;
  for (const auto& f : files) ok = packstore::commit(f.first) && ok;
  // Two expressions of a pack made by hand can share their sentences.
  const bool drop_bank = edit.remove && !bank_name.empty() &&
      std::none_of(new_faces.begin(), new_faces.end(),
                   [&](const Emotion& e) { return packparse::bank_file(e.name) == bank_name; });
  if ((edit.lines && edit.lines->empty()) || drop_bank)
    ok = packstore::remove_tree(to + "/lines/" + bank_name) && ok;
  if (!ok) return {Status::kFailed};

  if (edit.system_prompt) {
    std::lock_guard<std::mutex> lock(s_mu);
    s_system_prompt = prompt;
  }
  if (to_voices) {
    packparse::Voices voices = packparse::parse_voices(manifest);
    std::lock_guard<std::mutex> lock(s_mu);
    s_voices = std::move(voices);
  }
  if (!new_moods.empty()) set_moods(std::move(new_moods));
  if (to_map) set_emotions(std::move(new_faces));
  if (to_lines && !set_lines(std::move(p.banks), p.pools, p.opts, esp_random())) clear_lines();
  return {Status::kSaved};
}

const char* pack_try(const std::string& body) {
  SpareInternalRam spare;
  packparse::PackEdit edit;
  std::string text;
  if (const char* wrong = packparse::parse_try(body, &edit, &text)) return wrong;
  stop_trying();
  const Emotions saved = emotions();
  const int at = emotion_index(saved, edit.expression.c_str());
  if (at < 0 && !(edit.face && packparse::name_ok(edit.expression) && packparse::utf8_ok(edit.expression)))
    return "expression";
  if (edit.face || edit.lights) {
    std::vector<Emotion> faces = *saved;
    Emotion face = edit.face ? *edit.face : faces[at];
    face.name = edit.expression;
    if (edit.lights) {
      std::vector<Mood> all = *moods();
      edit.lights->name = face.mood = packparse::own_mood(edit.expression);
      all.insert(all.begin(), std::move(*edit.lights));   // before the saved one
      s_kept_moods = moods();
      set_moods(std::move(all));
    }
    if (at < 0) faces.push_back(std::move(face));
    else faces[at] = std::move(face);
    s_kept_faces = saved;
    set_emotions(std::move(faces));
    s_trying = edit.expression;
  }
  bus().publish("face.emotion", edit.expression);
  if (!text.empty()) bus().publish("speech.say", text);
  return nullptr;
}

// Twice what a bank may take, because in JSON every line break is two bytes.
size_t pack_change_limit() {
  const bool psram = heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0;
  return 2 * (psram ? packparse::kMaxBankBytes : kLinesBytesNoPsram / 4) + 1024;
}

std::string pack_export(const std::string& wanted) {
  SpareInternalRam spare;
  const std::string id = wanted.empty() ? pack_active() : wanted;
  if (!is_pack(id)) return "";
  const std::string root = root_of(id);
  std::string manifest, map;
  if (!read_file(root + "/pack.json", manifest)) return "";
  read_file(root + "/" + expressions_path(manifest), map);
  // The files go as text inside the JSON: a pack written by hand may not be JSON
  // everywhere, and this must be.
  const auto text = [](const std::string& s) { return "\"" + packparse::json_escape(s) + "\""; };
  std::string out = "{\"id\":" + text(id) + ",\"manifest\":" + text(manifest) +
                    ",\"expressions\":" + text(map) + ",\"lines\":{";
  const char* comma = "";
  std::vector<Emotion> faces;
  if (!packparse::parse_expressions(map.c_str(), faces)) faces = builtin_emotions();
  // As many as the buddy itself would read. Names that differ in an accent share a
  // file, and one of 64 KB sent for 64 faces does not fit in memory.
  size_t left = packparse::kMaxLinesBytes;
  for (const Emotion& e : faces) {
    const std::string& name = e.name;
    std::string bank;
    const std::string file = packparse::bank_file(name);
    if (!file.empty() && left > 0) read_file(root + "/lines/" + file, bank);
    if (bank.size() > left) bank.clear();
    left -= bank.size();
    out += comma + text(name) + ":" + text(bank);
    comma = ",";
  }
  return out + "}}";
}

bool pack_read_from(const char* root) {
  Tables t;
  if (read_pack(root, &t) || !t.any) return false;
  use_tables(std::move(t));
  return true;
}

void pack_reflexes(ReflexSwap swap) { s_swap_reflexes = swap; }

size_t pack_upload_limit() {
  return heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0 ? kMaxPackBytes : kMaxPackBytesNoPsram;
}

PackChange pack_use(const std::string& id) {
  using Status = PackChange::Status;
  if (!is_pack(id)) return {Status::kWrong, "pack"};
  if (id == pack_active()) return {Status::kSaved, "", id};

  Tables next;
  {
    SpareInternalRam spare;
    if (const char* wrong = read_pack(root_of(id), &next)) return {Status::kWrong, wrong};
  }
  // Its reflexes run before anything of it is in use, and whatever is wrong
  // leaves the pack there was, whole. Saved before it is used, for the same
  // reason as an upload: see berry_host.cpp.
  const auto accept = [&] {
    if (!s_save_active || !s_save_active(id)) return false;
    SpareInternalRam spare;
    snprintf(s_previous, sizeof s_previous, "%s", pack_active().c_str());
    use_pack(id);
    {
      std::lock_guard<std::mutex> lock(s_mu);
      s_went_back = false;
      if (s_failed == id) s_failed.clear();
    }
    use_tables(std::move(next));
    // Also when it had this face: the lights are of the new one.
    bus().publish("face.emotion", "neutral");
    bus().publish("pack.changed", id);
    return true;
  };
  std::string error;
  const bool ok = s_swap_reflexes ? s_swap_reflexes(root_of(id) + "/reflexes/main.be", accept, &error)
                                  : accept();
  if (!ok && !error.empty()) return {Status::kWrong, "pack.reflexes", error};
  if (!ok) return {Status::kFailed};
  ESP_LOGI(TAG, "%s is now the active pack", id.c_str());
  return {Status::kSaved, "", id};
}

PackChange pack_order(const std::string& body) {
  using Status = PackChange::Status;
  using Kind = packparse::PackOrder::Kind;
  packparse::PackOrder order;
  if (const char* wrong = packparse::parse_order(body, &order)) return {Status::kWrong, wrong};
  const std::string id = order.id;
  if (!is_pack(id)) return {Status::kWrong, "pack"};
  if (order.kind == Kind::kUse) return pack_use(id);

  SpareInternalRam spare;
  if (order.kind == Kind::kCopy) {
    if (all_packs().size() >= kMaxPacks) return {Status::kWrong, "pack.many"};
    if (!room_for(packstore::flash_bytes(root_of(id)))) return {Status::kWrong, "pack.full"};
    const std::string copy = copy_pack(id, packparse::id_from(order.name), order.name);
    return copy.empty() ? PackChange{Status::kFailed} : PackChange{Status::kSaved, "", copy};
  }
  if (id == kFactoryPack) return {Status::kWrong, "pack.zero"};
  if (order.kind == Kind::kRemove) {
    if (id == pack_active()) return {Status::kWrong, "pack.active"};
    // Out of the list in one step: half a pack must not be one to choose.
    const std::string gone = root_of(".gone.new");
    packstore::remove_tree(gone);
    if (rename(root_of(id).c_str(), gone.c_str()) != 0) return {Status::kFailed};
    packstore::remove_tree(gone);
    // The next one with that name is another.
    if (id.compare(0, std::string::npos, s_previous, strnlen(s_previous, sizeof s_previous)) == 0) s_previous[0] = '\0';
    std::lock_guard<std::mutex> lock(s_mu);
    if (s_failed == id) s_failed.clear();
    return {Status::kSaved, "", id};
  }
  std::string manifest;
  if (!read_file(root_of(id) + "/pack.json", manifest)) return {Status::kFailed};
  manifest = packparse::with_identity(manifest, id, order.name);
  if (manifest.empty()) return {Status::kWrong, "pack.broken"};
  if (manifest.size() > static_cast<size_t>(kMaxFileBytes) || !save_file(root_of(id) + "/pack.json", manifest))
    return {Status::kFailed};
  return {Status::kSaved, "", id};
}

PackChange pack_install(const char* image, size_t size) {
  using Status = PackChange::Status;
  SpareInternalRam spare;
  std::vector<packstore::File> files;
  if (!packstore::read_image(image, size, &files)) return {Status::kWrong, "file"};
  if (!packstore::paths_ok(files)) return {Status::kWrong, "file.names"};
  if (all_packs().size() >= kMaxPacks) return {Status::kWrong, "pack.many"};
  const auto it = std::find_if(files.begin(), files.end(),
                               [](const packstore::File& f) { return f.path == "pack.json"; });
  if (it == files.end() || it->size > static_cast<size_t>(kMaxFileBytes)) return {Status::kWrong, "pack.broken"};
  std::string manifest(it->data, it->size);
  if (manifest.find('\0') != std::string::npos) return {Status::kWrong, "pack.broken"};
  std::string name = packparse::pack_name(manifest, "Pack");
  const std::string wanted = packparse::id_from(name);
  const std::string id = free_id(wanted);
  if (id.empty()) return {Status::kFailed};
  // The same number for people, who only see the name: often it is the one they
  // downloaded.
  const std::string numbered = name + id.substr(wanted.size()).replace(0, id == wanted ? 0 : 1, id == wanted ? "" : " ");
  if (packparse::pack_name_ok(numbered)) name = numbered;
  manifest = packparse::with_identity(manifest, id, name);
  if (manifest.empty() || manifest.size() > static_cast<size_t>(kMaxFileBytes)) return {Status::kWrong, "pack.broken"};
  it->data = manifest.data();
  it->size = manifest.size();
  if (!room_for(packstore::flash_bytes(files))) return {Status::kWrong, "pack.full"};
  if (!packstore::install(root_of(id), files)) return {Status::kFailed};
  // Read as it will be, so that what is in the list is what can be chosen. Its
  // reflexes are code: they do not run until somebody chooses it.
  Tables t;
  if (const char* wrong = read_pack(root_of(id), &t)) {
    packstore::remove_tree(root_of(id));
    return {Status::kWrong, wrong};
  }
  return {Status::kSaved, "", id};
}

std::string pack_file(const std::string& id) {
  SpareInternalRam spare;
  return is_pack(id) ? packstore::write_image(root_of(id), pack_upload_limit()) : "";
}

std::string pack_list() {
  SpareInternalRam spare;
  const std::string active = pack_active();
  const auto text = [](const std::string& s) { return "\"" + packparse::json_escape(s) + "\""; };
  std::string out = "{\"active\":" + text(active) + ",\"failed\":" + text(pack_failed()) + ",\"packs\":[";
  const char* comma = "";
  for (const std::string& id : all_packs()) {
    std::string manifest;
    read_file(root_of(id) + "/pack.json", manifest);
    out += comma + ("{\"id\":" + text(id)) + ",\"name\":" + text(packparse::pack_name(manifest, id)) + "}";
    comma = ",";
  }
  return out + "]}";
}

}  // namespace buddy
