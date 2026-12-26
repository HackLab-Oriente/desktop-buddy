#include "pack.h"

#include <cstdio>
#include <string>
#include <vector>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "pack_lines.h"
#include "pack_parse.h"

static const char* TAG = "pack";

namespace buddy {
namespace {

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
    if (cJSON_IsString(map) && map->valuestring && rel_path_ok(map->valuestring))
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

std::string s_system_prompt;

// Like the sentences: a bad one costs the character, never the face.
bool load_system_prompt(const std::string& manifest) {
  const char* problem = nullptr;
  s_system_prompt = packparse::parse_system_prompt(manifest, &problem);
  if (problem) ESP_LOGW(TAG, "pack.json: %s", problem);
  if (s_system_prompt.empty()) {
    ESP_LOGW(TAG, "no character in this pack — using the built-in one");
    return false;
  }
  ESP_LOGI(TAG, "character from pack.json, %u bytes",
           static_cast<unsigned>(s_system_prompt.size()));
  return true;
}

// A board whose PSRAM failed still boots and draws, but only if this leaves the
// internal RAM to the face: 115 KB in one block, asked for after the pack loads.
constexpr size_t kLinesBytesNoPsram = 16 * 1024;

// Whatever is wrong here costs sentences, never the face: it is logged and the
// rest of the pack stands.
bool load_lines(const std::string& base, const std::string& manifest,
                const std::string& map, const std::vector<std::string>& names) {
  const bool psram = heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0;
  const size_t budget = psram ? packparse::kMaxLinesBytes : kLinesBytesNoPsram;
  const long max_file = psram ? kMaxFileBytes : static_cast<long>(kLinesBytesNoPsram);
  packparse::PackLines p = packparse::read_lines(
      manifest, map, names,
      [&](const std::string& path, std::string& out) {
        return read_file(base + "/" + path, out, max_file);
      },
      budget);
  if (!psram)
    for (auto& o : p.opts) o.second.use_markov = false;
  for (const std::string& what : p.problems) ESP_LOGW(TAG, "%s", what.c_str());
  if (!set_lines(std::move(p.banks), p.pools, p.opts, esp_random())) {
    ESP_LOGW(TAG, "no sentences in this pack");
    return false;
  }
  const LineStats s = lines_stats();
  ESP_LOGI(TAG, "%u sentences for %u expressions, %u chains, %u bytes",
           static_cast<unsigned>(s.lines), static_cast<unsigned>(s.banks),
           static_cast<unsigned>(s.chains), static_cast<unsigned>(s.bytes));
  return true;
}

}  // namespace

const std::string& pack_system_prompt() { return s_system_prompt; }

bool pack_load(const char* root) {
  // The tables refuse a late swap by themselves; the sentences do not, and by now
  // the bus task may be reading them.
  if (emotions_frozen()) {
    ESP_LOGW(TAG, "pack_load() ran too late — nothing changed");
    return false;
  }
  const std::string base = root;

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
    emos_present = true;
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
  // partial one -- the author meant to ship it -- so reject the whole load and
  // keep every built-in rather than install a good half under a manifest that
  // intended both. An OMITTED section (the expressions file absent, or no
  // "moods" in the manifest) is a deliberate partial pack and is allowed: if its
  // one table names moods the surviving built-in half does not define, that
  // degrades the documented way -- the ring keeps the current mood and warns --
  // instead of being rejected.
  if ((moods_present && !have_moods) || (emos_present && !have_emos)) {
    ESP_LOGW(TAG, "%s has a malformed section — built-in face, moods and character", root);
    return false;
  }

  // The sentences go with the expressions the buddy ends up with, which are the
  // built-in ones when the pack brings none.
  std::vector<std::string> names;
  if (have_emos)
    for (const Emotion& e : emos_new) names.push_back(e.name);
  else
    for (int i = 0; i < emotion_count(); i++) names.push_back(emotions()[i].name);

  if (!have_moods && !have_emos) {
    const bool have_prompt = load_system_prompt(json);
    const bool have_lines = load_lines(base, json, map_json, names);
    ESP_LOGI(TAG, "built-in face and moods: %s brings none", root);
    return have_prompt || have_lines;
  }

  for (const Mood& m : moods_new)
    if (m.unknown_dir)
      ESP_LOGW(TAG, "mood \"%s\": dir is neither cw nor ccw — spinning cw",
               m.name.c_str());

  bool any = false;
  if (have_moods && set_moods(std::move(moods_new))) {
    ESP_LOGI(TAG, "%d moods from pack.json", mood_count());
    any = true;
  }
  if (have_emos && set_emotions(std::move(emos_new))) {
    ESP_LOGI(TAG, "%d expressions from %s", emotion_count(), emo_rel.c_str());
    any = true;
  }
  if (!any) {
    ESP_LOGW(TAG, "tables are frozen — pack_load() ran too late");
    return false;
  }
  // Last, so that a refused face never ends up with another pack's words.
  load_system_prompt(json);
  load_lines(base, json, map_json, names);
  return true;
}

}  // namespace buddy
