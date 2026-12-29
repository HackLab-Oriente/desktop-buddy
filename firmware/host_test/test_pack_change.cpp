// Changing a pack from the web UI, under ASan and UBSan: the packs as files,
// what an edit may say (anyone on the network can send one), and that zero is
// never the one written to. The image of zero is the one the firmware carries.
#include "bus.h"
#include "esp_littlefs.h"
#include "face_model.h"
#include "lines.h"
#include "mood_model.h"
#include "pack.h"
#include "pack_edit.h"
#include "pack_store.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using namespace buddy;
namespace fs = std::filesystem;
using Status = PackChange::Status;

static int checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { \
  std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

static const std::string flash = BUDDY_FLASH;
static std::string saved = "zero";   // what NVS would hold
static bool can_save = true;

static bool save_active(const std::string& id) {
  if (can_save) saved = id;
  return can_save;
}

static std::string slurp(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), {}};
}

static void put(const std::string& path, const std::string& text) {
  fs::create_directories(fs::path(path).parent_path());
  std::ofstream(path, std::ios::binary) << text;
}

static void blank_flash() {
  fs::remove_all(flash);
  fs::create_directories(flash);
  saved = "zero";
}

static void boot(bool go_back = false) { pack_start(saved, save_active, go_back); }

static std::string say(const char* expression) {
  std::string s;
  return lines_say(expression, s) ? s : "<mute>";
}

static std::string prompt_of(const std::string& manifest) {
  const char* problem = nullptr;
  return packparse::parse_system_prompt(manifest, &problem);
}

static PackChange change(const std::string& body) { return pack_change(body.data(), body.size()); }

static bool wrong(const std::string& body, const std::string& field) {
  const PackChange r = change(body);
  if (r.status == Status::kWrong && field == r.field) return true;
  std::printf("%.60s: status %d, field \"%s\"\n", body.c_str(), static_cast<int>(r.status), r.field);
  return false;
}

static int test_image() {
  std::vector<packstore::File> files;
  const auto read = [&](const std::string& s) {
    // Exactly as long as it is, so that ASan sees a read past it.
    const std::vector<char> copy(s.begin(), s.end());
    return packstore::read_image(copy.data(), copy.size(), &files);
  };
  CHECK(read("a\n2\nhib/c\n0\n") && files.size() == 2 && files[1].path == "b/c" && files[1].size == 0);
  for (const char* bad : {"", "a", "a\n", "a\n2", "a\n3\nhi", "a\n99999999999999999999\nhi", "a\n-1\nhi"})
    CHECK(!read(bad));
  return 0;
}

static int test_edit() {
  packparse::PackEdit e;
  const auto parse = [&](const std::string& body) {
    e = {};
    const char* wrong = packparse::parse_edit(body, &e);
    return std::string(wrong ? wrong : "");
  };
  CHECK(parse(R"({"expression":"a","lines":" Uno. \r\n\r\nDos.","use_markov":true})") == "");
  CHECK(*e.lines == "Uno.\nDos.\n" && *e.use_markov);
  CHECK(parse(R"({"expression":"a","lines":" \n "})") == "" && e.lines->empty());
  CHECK(parse(R"({"expression":"neutral","lines":" \n "})") == "lines.neutral");
  for (const char* bad : {"", "7", "[]", "null", "{", R"({"system_prompt":7})", R"({"x":"y"})",
                          R"({"system_prompt":"a"} x)", R"({"system_prompt":"a\u0000b"})",
                          R"({"expression":"a","use_markov":1})", "{}[[[[",
                          R"({"system_prompt":"a","expression":"b","lines":"c"})"})
    CHECK(parse(bad) != "");
  CHECK(parse(std::string("{\"system_prompt\":\"a\"}\0x", 23)) == "json");
  CHECK(parse(std::string(70000, '[')) == "json");
  CHECK(parse(R"({"lines":"a"})") == "expression");
  CHECK(parse(R"({"expression":"a"})") == "expression");
  CHECK(parse(R"({"expression":"a","lines":")" + std::string(121, 'x') + "\"}") == "lines.long");
  CHECK(parse(R"({"expression":"a","lines":"\u0007"})") == "lines");
  CHECK(parse("{\"expression\":\"a\",\"lines\":\"\xC3\"}") == "lines");

  CHECK(parse(R"({"voice":{"elevenlabs":"Ab-1_z"}})") == "" && *e.elevenlabs_voice == "Ab-1_z" && !e.openai_voice);
  CHECK(parse(R"({"voice":{"openai":""}})") == "" && e.openai_voice->empty());
  CHECK(parse(R"({"voice":{"openai":")" + std::string(64, 'x') + "\"}}") == "");
  CHECK(parse(R"({"voice":{"openai":")" + std::string(65, 'x') + "\"}}") == "voice");
  CHECK(parse(R"({"voice":{"elevenlabs":"a/../b"}})") == "voice" && parse(R"({"voice":{"elevenlabs":"ñ"}})") == "voice");
  // An API key in the field next to the one it was for: a pack is shared with it.
  CHECK(parse(R"({"voice":{"elevenlabs":"sk_0123"}})") == "voice" && parse(R"({"voice":{"openai":"sk-0123"}})") == "voice");
  CHECK(packparse::parse_voices(R"({"voice":{"elevenlabs":"sk_0123"}})").elevenlabs.empty());
  for (const char* bad : {R"({"voice":{}})", R"({"voice":"marin"})", R"({"voice":{"openai":7}})", R"({"voice":{"mode":"live"}})",
                          R"({"voice":{"openai":"a"},"system_prompt":"b"})",
                          R"({"voice":{"openai":"a"},"expression":"b","lines":"c"})"})
    CHECK(parse(bad) == "json");

  packparse::PackEdit edit;
  std::string text;
  const auto attempt = [&](const std::string& body) {
    text = "";
    const char* wrong = packparse::parse_try(body, &edit, &text);
    return std::string(wrong ? wrong : "");
  };
  CHECK(attempt(R"({"expression":"a","text":"Hola."})") == "" && text == "Hola.");
  CHECK(attempt(R"({"expression":"a"})") == "" && text.empty());
  CHECK(attempt(R"({"text":"Hola."})") == "expression");
  CHECK(attempt("") == "json" && attempt("[]") == "json" && attempt("null") == "json");
  CHECK(attempt(R"({"expression":"a","text":"a\nb"})") == "text");
  CHECK(attempt(R"({"expression":"a","text":")" + std::string(121, 'x') + "\"}") == "text");

  // What a rewrite does not touch stays.
  const std::string m = packparse::with_system_prompt(R"({"id":"x","brain":{"guardrails":"g"},"new":[1]})", "Hola \"tú\"");
  CHECK(m.find("guardrails") != std::string::npos && m.find("\"new\"") != std::string::npos);
  CHECK(prompt_of(m) == "Hola \"tú\"");
  CHECK(prompt_of(packparse::with_system_prompt("{\"brain\":7}", "a")) == "a");
  CHECK(packparse::with_system_prompt("[]", "a").empty() && packparse::with_system_prompt("", "a").empty());
  packparse::PackEdit v;
  v.elevenlabs_voice = "Ab1";
  const std::string voiced = packparse::with_voices(R"({"id":"x","voice":{"mode":"live","openai":"marin"}})", v);
  CHECK(voiced.find("\"live\"") != std::string::npos && packparse::parse_voices(voiced).openai == "marin");
  CHECK(packparse::parse_voices(voiced).elevenlabs == "Ab1");
  CHECK(packparse::parse_voices(packparse::with_voices(R"({"voice":"marin"})", v)).elevenlabs == "Ab1");
  v.elevenlabs_voice = "";
  CHECK(packparse::with_voices(R"({"voice":{"elevenlabs":"Ab1"}})", v).find("voice") == std::string::npos);
  // With a name twice, taking the first away left the second speaking.
  for (const char* twice : {R"({"voice":{"elevenlabs":"A","elevenlabs":"B"}})", R"({"voice":{"elevenlabs":"A"},"voice":{"elevenlabs":"B"}})"})
    CHECK(packparse::with_voices(twice, v).find("voice") == std::string::npos);
  CHECK(packparse::with_voices("[]", v).empty());
  CHECK(packparse::with_use_markov("{}", "a", true).empty());
  CHECK(packparse::json_escape("a\"\\\n\x01") == "a\\\"\\\\\\n\\u0001");
  return 0;
}

static int test_first_boot() {
  blank_flash();
  boot();
  CHECK(pack_active() == "zero" && pack_root() == flash + "/packs/zero");
  CHECK(slurp(pack_root() + "/pack.json") == slurp("../../packs/zero/pack.json"));
  CHECK(slurp(pack_root() + "/reflexes/main.be") == slurp("../../packs/zero/reflexes/main.be"));
  CHECK(!pack_system_prompt().empty() && lines_has("happy"));

  // zero follows the firmware, whatever happened to it.
  put(flash + "/packs/zero/lines/happy.txt", "Otra.\n");
  put(flash + "/packs/zero/sobra.txt", "x");
  boot();
  CHECK(slurp(pack_root() + "/lines/happy.txt") == slurp("../../packs/zero/lines/happy.txt"));
  CHECK(!fs::exists(flash + "/packs/zero/sobra.txt") && !fs::exists(flash + "/packs/zero.new"));

  // An id that is not a pack, or not even a name.
  for (const char* id : {"", "no-esta", "../packs/zero", ".new", "a/b"}) {
    saved = id;
    boot();
    CHECK(pack_active() == "zero" && lines_has("happy"));
  }
  return 0;
}

static int test_old_layout() {
  // The reflexes the owner wrote before /flash/packs stay in use.
  blank_flash();
  put(flash + "/pack.json", "{}");
  put(flash + "/faces/expressions.json", "{}");
  put(flash + "/lines/happy.txt", "Vieja.\n");
  put(flash + "/reflexes/main.be", "# mio\n");
  can_save = false;   // not until it can be remembered
  boot();
  CHECK(pack_active() == "zero" && slurp(flash + "/reflexes/main.be") == "# mio\n");
  can_save = true;
  boot();
  CHECK(pack_active() == "mi-buddy" && saved == "mi-buddy");
  CHECK(slurp(pack_root() + "/reflexes/main.be") == "# mio\n");
  CHECK(slurp(pack_root() + "/lines/happy.txt") == slurp("../../packs/zero/lines/happy.txt"));
  for (const char* gone : {"/pack.json", "/faces", "/lines", "/reflexes"}) CHECK(!fs::exists(flash + gone));
  boot();
  CHECK(pack_active() == "mi-buddy");

  // Those that came with an older firmware are not the owner's: nothing to keep.
  blank_flash();
  put(flash + "/pack.json", "{}");
  put(flash + "/reflexes/main.be", slurp("test_packs/old_main.be"));
  boot();
  CHECK(pack_active() == "zero" && !fs::exists(flash + "/reflexes") && !fs::exists(flash + "/pack.json"));
  return 0;
}

static const Emotion& face(const char* name) {
  static Emotions table;
  table = emotions();
  return (*table)[emotion_index(table, name)];
}

// Faces and lights, over the pack that test_change() leaves.
static int test_faces() {
  using Status = PackChange::Status;
  fs::remove_all(flash);
  fs::create_directories(flash);
  saved = "zero";
  boot();
  const size_t before = emotions()->size(), moods_before = moods()->size();

  // One that is there: what is sent replaces it whole, within the ranges, and the
  // rest of its entry stays.
  CHECK(change(R"({"expression":"happy","face":{"eye":{"shape":"heart","width":9000,"openness":0,"tilt":-1e999},)"
               R"("color":"#ff4f7b","color2":"#010203","fill":"two","mouth":"smile","cheeks":true,)"
               R"("pupil":"nope","mood":"calm","evil":[1]}})").status == Status::kSaved);
  CHECK(pack_active() == "mi-buddy");
  for (int again = 0; again < 2; again++) {
    const Emotion& e = face("happy");
    CHECK(e.eye.shape == EyeShape::Heart && e.eye.width == 120 && e.eye.openness == 1 && e.eye.tilt == -45);
    CHECK(e.eye.lift == 0 && e.r == 0xff && e.g2 == 2 && e.fill == Fill::Two && e.mouth == Mouth::Smile);
    CHECK(e.cheeks && e.pupil == Pupil::None && e.mood == "calm" && lines_has("happy"));
    const std::string map = slurp(pack_root() + "/faces/expressions.json");
    CHECK(map.find("evil") == std::string::npos && map.find("\"use_markov\"") != std::string::npos);
    boot();
  }

  // Its own lights leave the shared ones alone.
  CHECK(change(R"({"expression":"happy","lights":{"anim":"flow","period_ms":1,"floor":0.06,"dir":"ccw",)"
               R"("colors":["#ff0000","rojo","#00ff00"]}})").status == Status::kSaved);
  boot();
  {
    const Moods all = moods();
    CHECK(face("happy").mood == "face:happy" && all->size() == moods_before + 1);
    const Mood& m = (*all)[mood_index(all, "face:happy")];
    CHECK(m.anim == Anim::Flow && m.period_ms == kMinPeriodMs && m.dir == -1 && m.colors.size() == 2);
    CHECK(m.floor > 0.0599f && m.floor < 0.0601f && face("neutral").mood == "calm");
  }

  // A new one, and what it cannot be called.
  const auto wrong = [&](const std::string& body, const char* field) {
    const PackChange r = change(body);
    return r.status == Status::kWrong && std::string(r.field) == field;
  };
  CHECK(wrong(R"({"expression":"gata","lines":"Miau."})", "expression"));
  CHECK(wrong(R"({"expression":"gata","lights":{}})", "expression"));
  for (const char* bad : {"../x", "hurano", "\\u0001", "日本", "..", "a/b"})
    CHECK(wrong(std::string(R"({"expression":")") + bad + R"(","face":{}})", "expression.name"));
  CHECK(wrong(R"({"expression":")" + std::string(44, 'x') + R"(","face":{},"lights":{}})", "expression.name"));
  CHECK(change(R"({"expression":"gata","face":{"pupil":"slit"},"lights":{"anim":"solid"},"lines":"Miau."})").status == Status::kSaved);
  boot();
  CHECK(face("gata").pupil == Pupil::Slit && say("gata") == "Miau." && emotions()->size() == before + 1);

  // Tried and not saved: until the next face.
  const std::string map = slurp(pack_root() + "/faces/expressions.json");
  CHECK(!pack_try(R"({"expression":"gata","face":{"mouth":"cat"},"lights":{"anim":"spin"}})"));
  bus().pump();
  CHECK(face("gata").mouth == Mouth::Cat && face("gata").pupil == Pupil::None);
  CHECK((*moods())[mood_index("face:gata")].anim == Anim::Spin);
  CHECK(!pack_try(R"({"expression":"nueva","face":{}})"));   // one that is not there yet, over the other
  bus().pump();
  CHECK(emotion_index("nueva") >= 0 && face("gata").mouth == Mouth::None);
  bus().publish("face.emotion", "neutral");
  bus().pump();
  CHECK(emotion_index("nueva") < 0 && (*moods())[mood_index("face:gata")].anim == Anim::Solid);
  CHECK(slurp(pack_root() + "/faces/expressions.json") == map);
  // Nor does it get in with the next change.
  CHECK(!pack_try(R"({"expression":"nueva","face":{}})"));
  CHECK(change(R"({"expression":"gata","lines":"Prr."})").status == Status::kSaved && emotion_index("nueva") < 0);

  // A flash that is full halfway through leaves all of it as it was.
  fs::create_directory(pack_root() + "/faces/expressions.json.new");
  CHECK(change(R"({"expression":"gata","face":{},"lights":{},"lines":"No."})").status == Status::kFailed);
  CHECK(say("gata") == "Prr." && face("gata").pupil == Pupil::Slit);
  CHECK(!fs::exists(pack_root() + "/pack.json.new") && !fs::exists(pack_root() + "/lines/gata.txt.new"));
  fs::remove(pack_root() + "/faces/expressions.json.new");

  // Gone, with its sentences and its lights. The normal one has to be there.
  CHECK(wrong(R"({"expression":"neutral","remove":true})", "expression"));
  CHECK(wrong(R"({"expression":"gata","remove":true,"lines":"x"})", "json"));
  CHECK(change(R"({"expression":"gata","remove":true})").status == Status::kSaved);
  boot();
  CHECK(emotions()->size() == before && emotion_index("gata") < 0 && mood_index("face:gata") < 0);
  CHECK(!fs::exists(pack_root() + "/lines/gata.txt") && mood_index("face:happy") >= 0);

  // Back to lights that others have, its own are not left behind.
  CHECK(change(R"({"expression":"happy","face":{"mood":"calm"}})").status == Status::kSaved);
  CHECK(mood_index("face:happy") < 0 && moods()->size() == moods_before);

  // Up to 64.
  for (size_t i = before; i < packparse::kMaxEntries; i++)
    CHECK(change("{\"expression\":\"n" + std::to_string(i) + "\",\"face\":{}}").status == Status::kSaved);
  CHECK(wrong(R"({"expression":"una-mas","face":{}})", "expression.many"));
  return 0;
}

// Packs written by hand, which the page would not have made. Each case is one that
// answered "saved" and lost something at the next boot, found in review.
static int test_hand_made() {
  using Status = PackChange::Status;
  const auto use = [](const std::string& manifest, const std::string& map) {
    fs::remove_all(flash);
    fs::create_directories(flash + "/packs/a/faces");
    fs::create_directories(flash + "/packs/a/lines");
    put(flash + "/packs/a/pack.json", manifest);
    put(flash + "/packs/a/faces/expressions.json", map);
    put(flash + "/packs/a/lines/neutral.txt", "Hum.\n");
    put(flash + "/packs/a/lines/hurano.txt", "Grr.\n");
    saved = "a";
    boot();
    return pack_active() == "a";
  };

  // The last mood went and left "moods": {}, which is a broken pack.
  CHECK(use(R"({"id":"a","moods":{"face:gata":{"anim":"solid"}}})", R"({"neutral":{},"gata":{"mood":"face:gata"}})"));
  CHECK(change(R"({"expression":"gata","remove":true})").status == Status::kSaved && mood_index("calm") >= 0);
  boot();
  CHECK(pack_active() == "a" && emotions()->size() == 1 && mood_index("calm") >= 0);

  // Two faces with the same sentences: the other one keeps them.
  CHECK(use(R"({"id":"a"})", R"({"neutral":{},"huraño":{},"hurano":{}})"));
  CHECK(change(R"({"expression":"hurano","remove":true})").status == Status::kSaved);
  boot();
  CHECK(say("huraño") == "Grr." && emotion_index("hurano") < 0);

  // A pack with no moods has the built-in ones, and keeps them with one of its own.
  CHECK(change(R"({"expression":"huraño","lights":{"anim":"spin"}})").status == Status::kSaved);
  boot();
  CHECK(face("huraño").mood == "face:huraño" && mood_index("thinking") >= 0 && moods()->size() == 5);

  // Lights that another face asks for by name are not deleted under it.
  CHECK(use(R"({"id":"a","moods":{"face:x":{},"calm":{}}})", R"({"neutral":{"mood":"face:x"},"x":{"mood":"face:x"}})"));
  CHECK(change(R"({"expression":"x","remove":true})").status == Status::kSaved && mood_index("face:x") >= 0);

  // Small, and over 64 KB once written with spaces: the next boot ignored it.
  std::string many = "0";
  for (int i = 0; i < 6000; i++) many += ",{\"a\":0}";
  CHECK(use(R"({"id":"a"})", R"({"neutral":{},"x":{"new":[)" + many + "]}}"));
  CHECK(change(R"({"expression":"x","face":{"mouth":"cat"}})").status == Status::kFailed);
  boot();
  CHECK(emotion_index("x") >= 0 && face("x").mouth == Mouth::None);

  // Both in one file: the second wrote over the first.
  CHECK(use(R"({"id":"a","moods":{"calm":{}},"expressions":{"map":"pack.json"},"neutral":{}})", R"({"neutral":{}})"));
  CHECK(change(R"({"expression":"neutral","lights":{}})").status == Status::kSaved);
  boot();
  CHECK(face("neutral").mood == "face:neutral" && mood_index("face:neutral") >= 0);

  // Faces that were already on their way do not end a try before it shows, and
  // reading the pack neither ends it nor sees it.
  CHECK(use(R"({"id":"a"})", R"({"neutral":{},"x":{}})"));
  bus().pump();
  bus().publish("face.emotion", "neutral");
  CHECK(!pack_try(R"({"expression":"x","face":{"mouth":"cat"},"lights":{}})"));
  CHECK(!pack_try(R"({"expression":"nueva","face":{"mouth":"cat"}})"));
  bus().pump();
  CHECK(pack_export().find("nueva") == std::string::npos && face("nueva").mouth == Mouth::Cat);
  bus().publish("face.emotion", "neutral");
  bus().pump();
  CHECK(emotions()->size() == 2 && face("x").mouth == Mouth::None);
  return 0;
}

static int test_change() {
  blank_flash();
  boot();

  // Refused, and nothing was copied for it.
  CHECK(wrong(R"({"expression":"nadie","lines":"a"})", "expression"));
  CHECK(wrong(R"({"expression":"../../x","lines":"a"})", "expression"));
  CHECK(wrong(R"({"system_prompt":""})", "system_prompt"));
  CHECK(wrong(R"({"system_prompt":")" + std::string(1025, 'x') + "\"}", "system_prompt"));
  CHECK(pack_active() == "zero" && !fs::exists(flash + "/packs/mi-buddy"));

  can_save = false;
  CHECK(change(R"({"system_prompt":"Eres un gato."})").status == Status::kFailed);
  CHECK(pack_active() == "zero" && !fs::exists(flash + "/packs/mi-buddy"));
  CHECK(pack_system_prompt() != "Eres un gato.");
  can_save = true;

  CHECK(change(R"({"system_prompt":"Eres un gato."})").status == Status::kSaved);
  CHECK(pack_active() == "mi-buddy" && saved == "mi-buddy" && pack_system_prompt() == "Eres un gato.");
  CHECK(slurp(pack_root() + "/pack.json").find("\"mi-buddy\"") != std::string::npos);
  CHECK(slurp(flash + "/packs/zero/pack.json") == slurp("../../packs/zero/pack.json"));

  // The voice is heard from the next sentence on, and is still there after a restart.
  CHECK(wrong(R"({"voice":{"openai":"a b"}})", "voice") && pack_voice(VoiceOf::kOpenAi).empty());
  CHECK(change(R"({"voice":{"elevenlabs":"Ab1","openai":"marin"}})").status == Status::kSaved);
  CHECK(pack_voice(VoiceOf::kElevenLabs) == "Ab1" && pack_voice(VoiceOf::kOpenAi) == "marin");
  CHECK(change(R"({"voice":{"openai":""}})").status == Status::kSaved);
  boot();
  CHECK(pack_voice(VoiceOf::kElevenLabs) == "Ab1" && pack_voice(VoiceOf::kOpenAi).empty());
  CHECK(change(R"({"voice":{"elevenlabs":""}})").status == Status::kSaved && pack_voice(VoiceOf::kElevenLabs).empty());
  CHECK(pack_system_prompt() == "Eres un gato.");

  CHECK(change(R"({"expression":"happy","lines":"¡Miau!","use_markov":true})").status == Status::kSaved);
  CHECK(say("happy") == "¡Miau!" && slurp(pack_root() + "/lines/happy.txt") == "¡Miau!\n");
  CHECK(slurp(flash + "/packs/zero/lines/happy.txt") == slurp("../../packs/zero/lines/happy.txt"));
  // Without sentences of its own it borrows neutral's.
  CHECK(change(R"({"expression":"neutral","lines":"Hum."})").status == Status::kSaved);
  CHECK(change(R"({"expression":"happy","lines":""})").status == Status::kSaved);
  CHECK(!lines_has("happy") && say("happy") == "Hum." && !fs::exists(pack_root() + "/lines/happy.txt"));
  CHECK(change(R"({"expression":"happy","lines":""})").status == Status::kSaved);   // again

  // Exactly the limit, and one line break more once saved: it was used, and gone
  // after a restart.
  std::string full;
  for (int i = 0; i < 1023; i++) full += std::string(63, 'x') + "\\n";
  CHECK(wrong(R"({"expression":"sad","lines":")" + full + std::string(64, 'x') + "\"}", "lines.size"));
  CHECK(change(R"({"expression":"sad","lines":")" + full + std::string(63, 'x') + "\"}").status == Status::kSaved);
  boot();
  CHECK(lines_has("sad"));
  CHECK(change(R"({"expression":"sad","lines":"Snif."})").status == Status::kSaved);

  // The second of the two files cannot be written: neither changes.
  fs::create_directory(pack_root() + "/faces/expressions.json.new");
  CHECK(change(R"({"expression":"sad","lines":"Nueva.","use_markov":false})").status == Status::kFailed);
  CHECK(say("sad") == "Snif." && slurp(pack_root() + "/lines/sad.txt") == "Snif.\n");
  CHECK(!fs::exists(pack_root() + "/lines/sad.txt.new"));
  fs::remove(pack_root() + "/faces/expressions.json.new");

  // Out of memory while writing the manifest left a pack.json of 0 bytes.
  static int prints_left;
  cJSON_Hooks hooks{[](size_t n) { return n == 256 && prints_left-- == 0 ? nullptr : malloc(n); }, free};
  cJSON_InitHooks(&hooks);
  for (int i = 0; i < 3; i++) {
    prints_left = i;
    change(R"({"system_prompt":"Eres un gato."})");
    CHECK(!slurp(pack_root() + "/pack.json").empty());
  }
  cJSON_InitHooks(nullptr);

  // What the web UI tries goes to the bus, and nowhere else.
  static std::string shown;
  bus().subscribe("*", [](const Event& ev) { shown += ev.name + "=" + ev.payload + " "; });
  CHECK(!pack_try(R"({"expression":"happy","text":"Hola."})") && pack_try(R"({"expression":"nadie"})"));
  bus().pump();
  CHECK(shown == "face.emotion=happy speech.say=Hola. " && say("happy") == "Hum.");

  // All of it is there after a restart.
  boot();
  CHECK(pack_active() == "mi-buddy" && pack_system_prompt() == "Eres un gato." && say("happy") == "Hum.");

  // More than what fits in memory, one bank at a time.
  std::string big;
  for (int i = 0; big.size() < 60000; i++) big += "Frase larga " + std::to_string(i) + "\\n";
  // Also in a pack with so many other problems that this one is not listed.
  const std::string manifest = slurp(pack_root() + "/pack.json");
  std::string pools = "{\"pools\":{\"p\":[";
  for (int i = 0; i < 20; i++) pools += (i ? ",\"zz" : "\"zz") + std::to_string(i) + "\"";
  put(pack_root() + "/pack.json", pools + "]}," + manifest.substr(1));
  const char* names[] = {"happy", "sad", "angry", "neutral"};
  bool refused = false;
  for (const char* n : names) {
    const PackChange r = change(std::string(R"({"expression":")") + n + R"(","lines":")" + big + "\"}");
    if (r.status == Status::kWrong) refused = std::string(r.field) == "lines.total";
  }
  CHECK(refused);
  for (const Emotion& e : *emotions())   // and nobody lost theirs over it
    CHECK(e.name == "happy" || lines_has(e.name.c_str()));

  const std::string json = pack_export();
  cJSON* root = cJSON_Parse(json.c_str());
  CHECK(cJSON_IsObject(root));
  CHECK(prompt_of(cJSON_GetObjectItem(root, "manifest")->valuestring) == "Eres un gato.");
  CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(root, "lines")) == static_cast<int>(emotions()->size()));
  cJSON_Delete(root);
  root = cJSON_Parse(pack_export("zero").c_str());
  CHECK(std::string(cJSON_GetObjectItem(root, "id")->valuestring) == "zero");
  for (const char* id : {"no-esta", "../packs/zero", ".new", "/"}) CHECK(pack_export(id).empty());
  cJSON_Delete(root);

  // A factory reset forgets which pack was active; the work in it stays.
  saved = "zero";
  boot();
  CHECK(pack_active() == "zero");
  CHECK(pack_make_own() && pack_active() == "mi-buddy-2");
  CHECK(pack_make_own() && pack_active() == "mi-buddy-2");

  // A pack that does not load is not the end.
  put(pack_root() + "/pack.json", "{\"moods\":{");
  put(pack_root() + "/faces/expressions.json", "{");
  boot();
  CHECK(pack_active() == "zero" && lines_has("happy") && !pack_system_prompt().empty());

  CHECK(change(R"({"expression":"happy","lines":"Tarde."})").status == Status::kSaved);
  CHECK(say("happy") == "Tarde." && pack_active() == "mi-buddy-3");

  // Without flash there is nowhere to save, and it says so.
  fs::remove_all(flash);
  CHECK(change(R"({"expression":"happy","lines":"Nada."})").status == Status::kFailed);
  CHECK(pack_export().empty() && say("happy") == "Tarde.");
  return 0;
}

static PackChange order(const std::string& body) { return pack_order(body); }
static std::string refused(const PackChange& r) { return r.status == Status::kWrong ? r.field : "<done>"; }

static std::string image(const std::vector<std::pair<std::string, std::string>>& files) {
  std::string out;
  for (const auto& [name, text] : files) out += name + "\n" + std::to_string(text.size()) + "\n" + text;
  return out;
}
static PackChange install(const std::string& sent) {
  const std::vector<char> exact(sent.begin(), sent.end());
  return pack_install(exact.data(), exact.size());
}

static std::vector<std::string> published;
static bool script_ok = true;
static bool swap_script(const std::string& main_script, const std::function<bool()>& accept, std::string* error) {
  if (!script_ok) { *error = "string:1: " + main_script; return false; }
  return accept();
}

static int test_packs() {
  blank_flash();
  boot();
  bus().pump();
  bus().subscribe("*", [](const Event& ev) { published.push_back(ev.name + "=" + ev.payload); });
  pack_reflexes(swap_script);

  using packparse::id_from;
  CHECK(id_from("Mi gata Ñoña") == "mi-gata-nona" && id_from("../..") == "pack" && id_from("  A  b!") == "a-b");
  CHECK(id_from("猫") == "pack" && id_from(std::string(40, 'x')).size() == 24 && id_from("e\xCC\x81l.new") == "el-new");

  for (const char* bad : {"", "7", "{}", "[]", R"({"use":7})", R"({"use":"a","remove":"b"})", R"({"use":"zero","name":"x"})",
                          R"({"copy":"zero"})", R"({"name":"x"})", R"({"use":"zero","x":1})", R"({"use":"zero\u0000"})",
                          R"({"use":"zero","use":"zero"})"})
    CHECK(refused(order(bad)) == "json");
  for (const char* bad : {"", " a", "a\\nb", "\xC3", "1234567890123456789012345678901234567890123456789"})
    CHECK(refused(order(std::string(R"({"copy":"zero","name":")") + bad + "\"}")) == "name");
  for (const char* id : {"no-esta", "../packs/zero", ".new", "", "zero/", "."})
    for (const char* what : {"use", "remove"})
      CHECK(refused(order(std::string("{\"") + what + "\":\"" + id + "\"}")) == "pack");

  // A copy is not in use, and zero stays as it came.
  PackChange r = order(R"({"copy":"zero","name":"Mi gata"})");
  CHECK(r.status == Status::kSaved && r.detail == "mi-gata" && pack_active() == "zero");
  CHECK(order(R"({"copy":"zero","name":"Mi Gata"})").detail == "mi-gata-2");
  CHECK(refused(order(R"({"rename":"zero","name":"x"})")) == "pack.zero" && refused(order(R"({"remove":"zero"})")) == "pack.zero");
  CHECK(order(R"({"rename":"mi-gata-2","name":"Otra \"ñ\""})").status == Status::kSaved);
  cJSON* list = cJSON_Parse(pack_list().c_str());
  CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(list, "packs")) == 3);
  CHECK(std::string(cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(list, "packs"), 1), "name")->valuestring) ==
        "Otra \"ñ\"");
  cJSON_Delete(list);

  // Another pack, all of it at once, and nothing of the one before stays: this one
  // has a single face, and no sentences, lights or character.
  const std::string bare = R"({"neutral":{"color":"#ff0000"}})";
  r = install(image({{"pack.json", R"({"name":"Pelado","id":"zero"})"}, {"faces/expressions.json", bare},
                     {"reflexes/main.be", ""}}));
  CHECK(r.status == Status::kSaved && r.detail == "pelado" && pack_active() == "zero" && lines_has("happy"));
  bus().pump();
  published.clear();
  CHECK(order(R"({"use":"pelado"})").status == Status::kSaved && saved == "pelado");
  CHECK(emotions()->size() == 1 && !lines_has("happy") && say("happy") == "<mute>" && pack_system_prompt().empty());
  CHECK(moods()->size() == builtin_moods().size());
  bus().pump();
  CHECK((published == std::vector<std::string>{"face.emotion=neutral", "pack.changed=pelado"}));
  published.clear();
  CHECK(order(R"({"use":"pelado"})").status == Status::kSaved);   // it is already
  bus().pump();
  CHECK(published.empty());
  CHECK(refused(order(R"({"remove":"pelado"})")) == "pack.active");

  // Whatever fails leaves the one there was, whole, and says nothing on the bus.
  put(flash + "/packs/mi-gata/faces/expressions.json", "{");
  CHECK(refused(order(R"({"use":"mi-gata"})")) == "pack.broken");
  script_ok = false;
  r = order(R"({"use":"zero"})");
  CHECK(refused(r) == "pack.reflexes" && r.detail == "string:1: " + flash + "/packs/zero/reflexes/main.be");
  script_ok = true;
  can_save = false;
  CHECK(order(R"({"use":"zero"})").status == Status::kFailed);
  can_save = true;
  bus().pump();
  CHECK(published.empty() && pack_active() == "pelado" && saved == "pelado" && emotions()->size() == 1);

  // One that brings nothing at all has the face the firmware is born with.
  CHECK(install(image({{"pack.json", "{}"}})).detail == "pack");
  CHECK(order(R"({"use":"pack"})").status == Status::kSaved && emotions()->size() == builtin_emotions().size());
  CHECK(order(R"({"use":"zero"})").status == Status::kSaved && say("happy") != "<mute>" && !pack_system_prompt().empty());
  CHECK(order(R"({"remove":"mi-gata-2"})").status == Status::kSaved && !fs::exists(flash + "/packs/mi-gata-2"));

  // Out and in again is the same pack, under another name.
  const std::string out = pack_file("zero");
  CHECK(!out.empty() && pack_file("no-esta").empty() && pack_file("../packs/zero").empty());
  r = install(out);
  CHECK(r.status == Status::kSaved && r.detail == "desktop-buddy");
  CHECK(install(out).detail == "desktop-buddy-2");
  CHECK(slurp(flash + "/packs/desktop-buddy-2/pack.json").find("\"Desktop Buddy 2\"") != std::string::npos);
  CHECK(slurp(flash + "/packs/desktop-buddy/lines/happy.txt") == slurp(flash + "/packs/zero/lines/happy.txt"));
  CHECK(slurp(flash + "/packs/desktop-buddy/reflexes/main.be") == slurp(flash + "/packs/zero/reflexes/main.be"));

  // What somebody on the network can send instead of a pack.
  const auto files = [] { return std::distance(fs::recursive_directory_iterator(flash), {}); };
  const auto before = files();
  const std::pair<std::string, std::string> manifest = {"pack.json", "{}"};
  for (const std::string& path :
       {std::string("../x"), std::string("/x"), std::string("a/../../x"), std::string("a//b"), std::string("a/"),
        std::string(""), std::string("."), std::string(".new"), std::string("a.new"), std::string("a.new/b"),
        std::string("a/b/c/d/e"), std::string("pack.json"), std::string("ñ"), std::string("a\0b", 3), std::string("a\\b"),
        std::string(97, 'a'), std::string("pack.json/x"), std::string("a\tb")})
    CHECK(refused(install(image({manifest, {path, "x"}}))) == "file.names");
  std::vector<std::pair<std::string, std::string>> many = {manifest};
  for (int i = 0; i < 80; i++) many.push_back({"f" + std::to_string(i), ""});
  CHECK(refused(install(image(many))) == "file");
  CHECK(refused(install("PK\x03\x04")) == "file" && refused(install("")) == "file");
  CHECK(refused(install("pack.json\n4000000000\n{}")) == "file" && refused(install("pack.json\n-1\n{}")) == "file");
  for (const std::string& bad : {std::string(""), std::string("[]"), std::string("{"), std::string("{}\0{}", 5),
                                 std::string(60000, '['), "{\"a\":" + std::string(5000, '[') + "}",
                                 "{\"x\":\"" + std::string(65 * 1024, 'x') + "\"}", std::string(R"({"moods":7})")})
    CHECK(refused(install(image({{"pack.json", bad}}))) == "pack.broken");
  CHECK(refused(install(image({{"a", "{}"}}))) == "pack.broken");
  CHECK(refused(install(image({manifest, {"faces/expressions.json", "{\"happy\":{}}"}}))) == "pack.broken");
  CHECK(files() == before);
  CHECK(install(image({{"pack.json", R"({"name":"../../x\n"})"}})).detail == "pack-2");

  // Three bytes for each entry here, thirty in memory: it restarted the board.
  std::string empties;
  while (empties.size() < 256 * 1024 - 3) empties += "\n0\n";
  CHECK(refused(install(empties)) == "file");
  CHECK(refused(install(image({{"pack.json", R"({"api_level":99})"}}))) == "pack.newer");
  stub_flash_used = (4u << 20) - 300 * 1024;
  CHECK(refused(install(out)) == "pack.full" && refused(order(R"({"copy":"zero","name":"p"})")) == "pack.full");
  stub_flash_used = 0;
  CHECK(files() == before + 2);   // pack-2 and its pack.json

  // Names that differ in an accent share a file: 24 MB of answer out of 66 KB.
  std::string faces = "{\"neutral\":{}";
  for (int i = 0; i < 63; i++) faces += std::string(",\"a\xCC") + static_cast<char>(0x80 + i) + "\":{}";
  r = install(image({{"pack.json", R"({"name":"Eco"})"}, {"faces/expressions.json", faces + "}"},
                     {"lines/a.txt", std::string(64 * 1024, '\1')}}));
  CHECK(r.detail == "eco" && pack_export("eco").size() < 1024 * 1024);
  CHECK(order(R"({"remove":"eco"})").status == Status::kSaved);

  // The same pack after a restart, whatever little it brings.
  CHECK(install(image({{"pack.json", R"({"name":"Solo reflejos"})"}, {"reflexes/main.be", "x = 1"}})).detail == "solo-reflejos");
  CHECK(order(R"({"use":"solo-reflejos"})").status == Status::kSaved);
  boot();
  CHECK(pack_active() == "solo-reflejos" && emotions()->size() == builtin_emotions().size());

  // One that is gone does not leave its place, in use, to the next with that name.
  put(flash + "/packs/solo-reflejos/pack.json", R"({"moods":7})");
  boot();
  CHECK(pack_active() == "zero" && saved == "zero");
  CHECK(order(R"({"remove":"solo-reflejos"})").status == Status::kSaved);
  saved = "solo-reflejos";
  boot();
  CHECK(pack_active() == "zero" && saved == "zero");

  // One that took the board down gives way to the one before it, and not to zero.
  CHECK(pack_moment(Moment::kThinking) == "curious" && pack_moment(Moment::kListening) == "surprised");
  const std::string two = R"({"neutral":{},"zen":{}})";
  CHECK(install(image({{"pack.json", R"({"name":"Uno","moments":{"thinking":"zen","listening":"nope"}})"},
                       {"faces/expressions.json", two}})).detail == "uno");
  CHECK(install(image({{"pack.json", R"({"name":"Malo"})"}})).detail == "malo");
  CHECK(order(R"({"use":"uno"})").status == Status::kSaved);
  CHECK(pack_moment(Moment::kThinking) == "zen" && pack_moment(Moment::kListening) == "neutral");
  CHECK(order(R"({"use":"malo"})").status == Status::kSaved && pack_failed().empty());
  CHECK(pack_moment(Moment::kThinking) == "neutral");
  boot(true);
  CHECK(pack_active() == "uno" && saved == "uno" && pack_failed() == "malo" && emotions()->size() == 2);
  CHECK(pack_went_back());   // no reflex may ask for another: two bad ones were a boot loop
  CHECK(pack_list().find(R"("failed":"malo")") != std::string::npos);
  CHECK(change(R"({"expression":"zen","remove":true})").status == Status::kSaved);
  CHECK(pack_moment(Moment::kThinking) == "neutral");   // its face is gone
  // Its owner can insist, and then it is not known to be bad.
  CHECK(order(R"({"use":"malo"})").status == Status::kSaved && pack_failed().empty() && !pack_went_back());
  fs::remove_all(flash + "/packs/uno");   // the one before is not there any more
  boot(true);
  CHECK(pack_active() == "zero" && saved == "zero" && pack_failed() == "malo");
  CHECK(order(R"({"remove":"malo"})").status == Status::kSaved && pack_failed().empty());
  boot(true);   // zero itself, with nowhere to go back to
  CHECK(pack_active() == "zero" && pack_failed().empty());
  // The one before it was removed, and a stranger's got its name.
  CHECK(install(image({{"pack.json", R"({"name":"Gata"})"}})).detail == "gata");
  CHECK(install(image({{"pack.json", R"({"name":"Malo"})"}})).detail == "malo");
  CHECK(order(R"({"use":"gata"})").status == Status::kSaved && order(R"({"use":"malo"})").status == Status::kSaved);
  CHECK(order(R"({"remove":"gata"})").status == Status::kSaved);
  CHECK(install(image({{"pack.json", R"({"name":"Gata"})"}})).detail == "gata");
  boot(true);
  CHECK(pack_active() == "zero" && saved == "zero");
  CHECK(order(R"({"remove":"gata"})").status == Status::kSaved && order(R"({"remove":"malo"})").status == Status::kSaved);
  CHECK(order(R"({"use":"pelado"})").status == Status::kSaved && order(R"({"use":"zero"})").status == Status::kSaved);

  // The last sentence of a pack goes too.
  CHECK(install(image({{"pack.json", R"({"name":"Una"})"}, {"faces/expressions.json", R"({"neutral":{},"happy":{}})"},
                       {"lines/happy.txt", "Vieja."}})).detail == "una");
  CHECK(order(R"({"use":"una"})").status == Status::kSaved && say("happy") == "Vieja.");
  CHECK(change(R"({"expression":"happy","lines":""})").status == Status::kSaved && say("happy") == "<mute>");
  CHECK(order(R"({"use":"zero"})").status == Status::kSaved && order(R"({"remove":"una"})").status == Status::kSaved);
  bus().pump();

  // What a power cut left half written is not a pack, and goes at boot.
  put(flash + "/packs/a.new/pack.json", "{}");
  put(flash + "/packs/.gone.new/pack.json", "{}");
  CHECK(refused(order(R"({"use":"a.new"})")) == "pack" && pack_list().find("new") == std::string::npos);
  boot();
  CHECK(!fs::exists(flash + "/packs/a.new") && !fs::exists(flash + "/packs/.gone.new"));

  int n = 0;
  while (order(R"({"copy":"pack","name":"p"})").status == Status::kSaved && n < 40) n++;
  CHECK(refused(order(R"({"copy":"pack","name":"p"})")) == "pack.many" && refused(install(out)) == "pack.many");
  list = cJSON_Parse(pack_list().c_str());
  CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(list, "packs")) == 32);
  cJSON_Delete(list);
  pack_reflexes(nullptr);
  return 0;
}

int main() {
  if (test_image() || test_edit() || test_first_boot() || test_old_layout() || test_change() || test_faces() ||
      test_hand_made() || test_packs()) return 1;
  std::printf("pack changes: %d checks OK\n", checks);
  return 0;
}
