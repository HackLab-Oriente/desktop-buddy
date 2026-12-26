// Changing a pack from the web UI, under ASan and UBSan: the packs as files,
// what an edit may say (anyone on the network can send one), and that zero is
// never the one written to. The image of zero is the one the firmware carries.
#include "bus.h"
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

static void boot() { pack_start(saved, save_active); }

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

  std::string expression, text;
  const auto attempt = [&](const std::string& body) {
    expression = text = "";
    const char* wrong = packparse::parse_try(body, &expression, &text);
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

  // Those of an older firmware are not the owner's either.
  blank_flash();
  put(flash + "/reflexes/main.be", slurp("test_packs/old_main.be"));
  boot();
  CHECK(pack_active() == "zero" && !fs::exists(flash + "/reflexes"));

  // Untouched ones were zero's: there is nothing to keep.
  blank_flash();
  put(flash + "/pack.json", "{}");
  put(flash + "/reflexes/main.be", slurp("../../packs/zero/reflexes/main.be"));
  boot();
  CHECK(pack_active() == "zero" && !fs::exists(flash + "/reflexes") && !fs::exists(flash + "/pack.json"));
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
  std::string shown;
  bus().subscribe("*", [&](const Event& ev) { shown += ev.name + "=" + ev.payload + " "; });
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
  for (int i = 0; i < emotion_count(); i++)   // and nobody lost theirs over it
    CHECK(emotions()[i].name == std::string("happy") || lines_has(emotions()[i].name.c_str()));

  const std::string json = pack_export();
  cJSON* root = cJSON_Parse(json.c_str());
  CHECK(cJSON_IsObject(root));
  CHECK(prompt_of(cJSON_GetObjectItem(root, "manifest")->valuestring) == "Eres un gato.");
  CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(root, "lines")) == emotion_count());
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

  // The tables are the renderer's by now, and a change does not touch them.
  freeze_emotions();
  freeze_moods();
  CHECK(change(R"({"expression":"happy","lines":"Tarde."})").status == Status::kSaved);
  CHECK(say("happy") == "Tarde." && pack_active() == "mi-buddy-3");

  // Without flash there is nowhere to save, and it says so.
  fs::remove_all(flash);
  CHECK(change(R"({"expression":"happy","lines":"Nada."})").status == Status::kFailed);
  CHECK(pack_export().empty() && say("happy") == "Tarde.");
  return 0;
}

int main() {
  if (test_image() || test_edit() || test_first_boot() || test_old_layout() || test_change()) return 1;
  std::printf("pack changes: %d checks OK\n", checks);
  return 0;
}
