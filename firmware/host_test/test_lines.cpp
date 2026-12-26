// The buddy's sentences, under ASan and UBSan: the banks and settings of a
// pack (untrusted), and what lines_say() does with them. The last test loads
// the real packs/zero, which must have nothing wrong.
#include "lines.h"
#include "pack.h"
#include "pack_lines.h"
#include "esp_heap_caps.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

using namespace buddy;
using namespace buddy::packparse;

static int checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { \
  std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

using Files = std::map<std::string, std::string>;
using Opts = std::map<std::string, MarkovOpts>;

static PackLines read(const std::string& manifest, const std::string& map,
                      const std::vector<std::string>& names, const Files& files) {
  return read_lines(manifest, map, names, [&](const std::string& p, std::string& out) {
    const auto f = files.find(p);
    if (f == files.end()) return false;
    out = f->second;
    return true;
  });
}

static std::string say(const char* expression) {
  std::string s;
  return lines_say(expression, s) ? s : "<mute>";
}

static int test_bank_file() {
  CHECK(bank_file("happy") == "happy.txt");
  CHECK(bank_file("hura\xC3\xB1o") == "hurano.txt");      // ñ as one code point
  CHECK(bank_file("huran\xCC\x83o") == "hurano.txt");     // and as two, from a Mac
  CHECK(bank_file("\xC3\x81\xC3\xBC\xC3\xBF") == "Auy.txt");
  CHECK(bank_file("\xC3\x9F") == "");                     // ß
  CHECK(bank_file("\xE6\x97\xA5") == "");                 // 日
  CHECK(bank_file("a\xC3") == "");                        // cut in half
  CHECK(bank_file("a\xF0\x9F") == "");
  CHECK(bank_file("\xCC\x83") == "");                     // only an accent
  CHECK(bank_file("") == "");
  return 0;
}

static int test_normalize() {
  std::string t = "\xEF\xBB\xBF  Hola. \r\n\r\n\t\nAdi\xC3\xB3s.";
  CHECK(normalize_bank(t) == 0);
  CHECK(t == "Hola.\nAdi\xC3\xB3s.\n");
  CHECK(normalize_bank(t) == 0 && t == "Hola.\nAdi\xC3\xB3s.\n");
  t = std::string(kMaxLineBytes, 'a') + "\n" + std::string(kMaxLineBytes + 1, 'b');
  CHECK(normalize_bank(t) == 1);
  CHECK(t.size() == kMaxLineBytes + 1);
  for (const char* empty : {"", "\n", " \r\n \n", "\xEF\xBB\xBF", "\xEF"}) {
    t = empty;
    normalize_bank(t);
    CHECK(t.empty() || t == "\xEF\n");
  }
  return 0;
}

static int test_settings() {
  const Files files = {{"lines/a.txt", "Uno.\n"}, {"lines/b.txt", "Dos.\n"}};
  PackLines p = read(
      R"({"markov":{"order":3,"mix":0.25,"max_words":8,"no_repeat_last":5},
          "pools":{"todas":["a","b","a"]}})",
      R"({"a":{"use_markov":true,"markov":{"order":1,"pool":"todas"}},"b":{}})",
      {"a", "b"}, files);
  CHECK(p.problems.empty());
  CHECK(p.banks.size() == 2);
  CHECK(p.pools["todas"].size() == 2);
  CHECK(p.opts["a"].use_markov && p.opts["a"].order == 1 && p.opts["a"].pool == "todas");
  CHECK(p.opts["a"].max_words == 8 && p.opts["a"].mix == 0.25f);   // inherited
  CHECK(!p.opts["b"].use_markov && p.opts["b"].order == 3 && p.opts["b"].no_repeat_last == 5);

  // Out of range is clamped and said; the wrong type is ignored and said.
  p = read(R"({"markov":{"order":9,"mix":-1e999,"max_words":1e999,"no_repeat_last":"x"}})",
           "", {"a"}, files);
  CHECK(p.problems.size() == 4);
  CHECK(p.opts["a"].order == 3 && p.opts["a"].mix == 0 && p.opts["a"].max_words == kMaxWords);
  CHECK(p.opts["a"].no_repeat_last == 0);

  // use_markov is a boolean: 1 and "true" are not.
  p = read("", R"({"a":{"use_markov":1},"b":{"use_markov":"true","markov":[]}})",
           {"a", "b"}, files);
  CHECK(!p.opts["a"].use_markov && !p.opts["b"].use_markov);

  // Garbage of every shape leaves the banks standing.
  const std::string deep = R"({"markov":)" + std::string(5000, '[');
  for (const std::string& bad : {deep, std::string("[]"), std::string("{"), std::string("null"),
                                 std::string(R"({"markov":7,"pools":[1,2]})"),
                                 std::string(R"({"pools":{"":["a"],"../x":["a"],"p":{},"q":[1,null]}})")}) {
    p = read(bad, bad, {"a"}, files);
    CHECK(p.banks.size() == 1);
  }
  return 0;
}

static int test_problems() {
  auto has = [](const PackLines& p, const char* what) {
    for (const std::string& s : p.problems)
      if (s.find(what) != std::string::npos) return true;
    return false;
  };
  const Files files = {{"lines/a.txt", "Uno.\n"}, {"lines/vacia.txt", " \n"},
                       {"lines/larga.txt", "Sí.\n" + std::string(200, 'x')}};
  PackLines p = read(R"({"pools":{"p":["a","fantasma"]}})",
                     R"({"a":{"markov":{"pool":"otra"}}})",
                     {"a", "\xC3\xA1", "vac\xC3\xAD" "a", "larga", "sin", "\xE6\x97\xA5"}, files);
  CHECK(has(p, "does not exist"));
  CHECK(has(p, "not declared"));
  CHECK(has(p, "share lines/a.txt"));
  CHECK(has(p, "lines/vacia.txt: no sentences"));
  CHECK(has(p, "lines/larga.txt: sentences over"));
  CHECK(has(p, "sin: lines/sin.txt is missing"));
  CHECK(has(p, "cannot be in a file name"));
  CHECK(p.banks.size() == 3);

  // Both the list of problems and the text are capped.
  std::vector<std::string> names;
  Files big;
  for (int i = 0; i < 40; i++) {
    names.push_back("e" + std::to_string(i));
    std::string& t = big["lines/" + names.back() + ".txt"];
    while (t.size() < 40 * 1024) t += "frase larga\n";
  }
  p = read("", "", names, big);
  CHECK(p.banks.size() == 2);
  CHECK(p.problems.size() == kMaxProblems);
  return 0;
}

static int test_say() {
  CHECK(!set_lines({}, {}, {}, 1));
  CHECK(say("a") == "<mute>");
  CHECK(set_lines({{"a", "Uno.\nDos.\nTres."}, {"b", "Solo."}}, {}, {}, 0));
  CHECK(!lines_has("nadie") && say("nadie") != "<mute>");   // borrowed
  CHECK(say("b") == "Solo.");
  std::string s = "old";
  CHECK(lines_say(nullptr, s) && s != "old");

  // Useless input leaves the previous banks in place.
  CHECK(!set_lines({{"c", " \n"}}, {}, {}, 1));
  CHECK(say("b") == "Solo.");

  // Every written sentence comes out.
  std::set<std::string> seen;
  for (int i = 0; i < 200; i++) seen.insert(say("a"));
  CHECK(seen == std::set<std::string>({"Uno.", "Dos.", "Tres."}));
  CHECK(set_lines({{"b", "Solo."}, {"neutral", "Aqui."}}, {}, {}, 0));
  CHECK(say("nadie") == "Aqui." && say("b") == "Solo.");

  // No repeats: a memory longer than the bank still leaves something to say.
  Opts opts;
  opts["a"].no_repeat_last = 1000;
  opts["b"].no_repeat_last = 32;
  opts["d"].no_repeat_last = 32;
  CHECK(set_lines({{"a", "Uno.\nDos.\nTres."}, {"b", "Solo."}, {"d", "Eh.\nEh.\nEh."}},
                  {}, opts, 7));
  std::string p1, p2;
  for (int i = 0; i < 300; i++) {
    const std::string now = say("a");
    CHECK(now != p1 && now != p2);
    p2 = p1;
    p1 = now;
    CHECK(say("b") == "Solo.");
    CHECK(say("d") == "Eh.");
  }

  // With a sentence written twice, the last one said still never repeats.
  CHECK(set_lines({{"a", "Eh.\nEh.\nDos.\nTres."}}, {}, opts, 7));
  for (int i = 0; i < 1000; i++) {
    const std::string now = say("a");
    CHECK(now != p1);
    p1 = now;
  }
  return 0;
}

static int test_markov() {
  const char* kBank = "yo te quiero mucho hoy\nyo te quiero ver ya\nahora te quiero mucho aqui";
  auto written = [&](const std::string& s) {
    return ("\n" + std::string(kBank) + "\n").find("\n" + s + "\n") != std::string::npos;
  };
  auto invented = [&](MarkovOpts o, const LinePools& pools = {}) {
    Opts opts;
    opts["a"] = o;
    set_lines({{"a", kBank}, {"seca", "Ya."}}, pools, opts, 99);
    std::set<std::string> fresh;
    for (int i = 0; i < 2000; i++) {
      const std::string s = say("a");
      if (!written(s)) fresh.insert(s);
    }
    return fresh;
  };
  MarkovOpts o;
  CHECK(invented(o).empty() && lines_stats().chains == 0);
  o.use_markov = true;
  const auto fresh = invented(o);
  CHECK(!fresh.empty());
  CHECK(fresh.count("yo te quiero mucho aqui") == 1);
  o.mix = 0;
  CHECK(invented(o).empty());
  o.mix = 1;

  // max_words never lets a sentence out with its end cut off: they all have
  // five words, so with four only the written ones are left.
  o.max_words = 4;
  CHECK(invented(o).empty());
  o.max_words = 5;
  CHECK(!invented(o).empty());

  // Same for the bytes: this chain can loop far past what the panel holds.
  Opts loop;
  loop["a"].use_markov = true;
  loop["a"].order = 1;
  loop["a"].mix = 1;
  loop["a"].max_words = kMaxWords;
  CHECK(set_lines({{"a", "ja ja ja ja ja ja ja fin\nunapalabramuylarga unapalabramuylarga fin"}},
                  {}, loop, 3));
  for (int i = 0; i < 5000; i++) {
    const std::string s = say("a");
    CHECK(s.size() <= kMaxLineBytes);
    CHECK(s.size() >= 3 && s.compare(s.size() - 3, 3, "fin") == 0);
  }

  // A pool is one chain for everybody in it, and lends its sentences.
  Opts opts;
  for (const char* e : {"a", "b"}) {
    opts[e].use_markov = true;
    opts[e].mix = 1;
    opts[e].pool = "p";
  }
  CHECK(set_lines({{"a", "Uno."}, {"b", "Dos."}}, {{"p", {"a", "b"}}}, opts, 5));
  CHECK(lines_stats().chains == 1 && lines_stats().banks == 2 && lines_stats().lines == 2);
  std::set<std::string> seen;
  for (int i = 0; i < 100; i++) seen.insert(say("a"));
  CHECK(seen.size() == 2);
  // A pool that is missing or empty is the same as none.
  CHECK(set_lines({{"a", "Uno."}, {"b", "Dos."}}, {{"p", {"fantasma"}}}, opts, 5));
  CHECK(say("a") == "Uno." && say("b") == "Dos.");
  CHECK(set_lines({{"a", "Uno."}, {"b", "Dos."}}, {}, opts, 5));
  CHECK(say("a") == "Uno." && say("b") == "Dos.");

  // More words than a chain can number: no chain, but not mute.
  std::string huge;
  for (int i = 0; i < 70000; i++) huge += "p" + std::to_string(i) + (i % 5 == 4 ? "\n" : " ");
  Opts h;
  h["a"].use_markov = true;
  h["a"].mix = 1;
  CHECK(set_lines({{"a", huge}}, {}, h, 5));
  CHECK(lines_stats().chains == 0);
  CHECK(say("a") != "<mute>");
  return 0;
}

static std::string slurp(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), {}};
}

static int test_pack_load(const std::string& zero) {
  namespace fs = std::filesystem;
  const std::string dir = "test_lines_pack";
  auto put = [&](const std::string& path, const std::string& text) {
    fs::create_directories(fs::path(dir + "/" + path).parent_path());
    std::ofstream(dir + "/" + path, std::ios::binary) << text;
  };

  // Sentences alone are a pack: they go with the built-in expressions.
  fs::remove_all(dir);
  put("lines/neutral.txt", "Aqui.\n");
  CHECK(pack_load(dir.c_str()));
  CHECK(say("neutral") == "Aqui.");

  // A manifest nested past the limit is not parsed for the map's path either:
  // that was one cJSON_Parse with no count before it, on the boot stack.
  put("otra.json", R"({"neutral":{},"rara":{}})");
  put("lines/rara.txt", "Rara.\n");
  put("pack.json", R"({"expressions":{"map":"otra.json"},"x":)" + std::string(30, '[') +
                       std::string(30, ']') + "}");
  CHECK(pack_load(dir.c_str()));
  CHECK(!lines_has("rara"));
  put("pack.json", R"({"expressions":{"map":"otra.json"}})");
  CHECK(pack_load(dir.c_str()));
  CHECK(say("rara") == "Rara.");

  // A file refused for a NUL is not used up to the NUL.
  put("lines/neutral.txt", "Aqui.\nAlla.\n");
  put("pack.json", R"({"markov":{"use_markov":true,"no_repeat_last":1}})" + std::string(1, '\0') + "x");
  put("faces/expressions.json", R"({"neutral":{"use_markov":true}})" + std::string(1, '\0') + "x");
  CHECK(pack_load(dir.c_str()));
  CHECK(lines_stats().chains == 0 && lines_stats().lines == 3);   // and "Rara."
  put("faces/expressions.json", R"({"neutral":{"use_markov":true}})");
  CHECK(pack_load(dir.c_str()));
  CHECK(lines_stats().chains == 1);

  // Without PSRAM the sentences must not take the RAM the face needs.
  put("lines/neutral.txt", std::string(20000, 'a') + "\n");
  stub_psram = 0;
  CHECK(pack_load(dir.c_str()) && say("neutral") != "<mute>");
  put("lines/neutral.txt", "Aqui.\n");
  CHECK(pack_load(dir.c_str()));
  CHECK(lines_stats().chains == 0 && say("neutral") == "Aqui.");
  stub_psram = 8 << 20;
  put("pack.json", R"({"expressions":{"map":"otra.json"}})");

  // The character comes with the pack, and leaves with it.
  CHECK(pack_system_prompt().empty());
  put("pack.json", R"({"expressions":{"map":"otra.json"},"brain":{"system_prompt":"Eres un gato."}})");
  CHECK(pack_load(dir.c_str()) && pack_system_prompt() == "Eres un gato.");
  put("pack.json", R"({"expressions":{"map":"otra.json"},"brain":{"system_prompt":7}})");
  CHECK(pack_load(dir.c_str()) && pack_system_prompt().empty());
  put("pack.json", R"({"expressions":{"map":"no.json"},"brain":{"system_prompt":"Eres un perro."}})");
  CHECK(pack_load(dir.c_str()) && pack_system_prompt() == "Eres un perro.");

  // A pack refused for its face brings no sentences, and no character.
  put("pack.json", R"({"expressions":{"map":"otra.json"},"brain":{"system_prompt":"Eres un gato."}})");
  put("otra.json", "{");
  put("lines/neutral.txt", "Otra.\n");
  CHECK(!pack_load(dir.c_str()));
  CHECK(say("neutral") == "Aqui.");
  CHECK(pack_system_prompt() == "Eres un perro.");
  fs::remove_all(dir);

  // The pack every board ships with.
  const std::string map = slurp(zero + "/faces/expressions.json");
  std::vector<Emotion> emotions;
  CHECK(parse_expressions(map.c_str(), emotions));
  std::vector<std::string> names;
  for (const Emotion& e : emotions) names.push_back(e.name);
  const PackLines p = read_lines(
      slurp(zero + "/pack.json"), map, names,
      [&](const std::string& path, std::string& out) {
        out = slurp(zero + "/" + path);
        return !out.empty();
      });
  for (const std::string& what : p.problems) std::printf("packs/zero: %s\n", what.c_str());
  CHECK(p.problems.empty());
  CHECK(p.banks.size() == names.size());
  CHECK(pack_load(zero.c_str()));
  for (const std::string& n : names) CHECK(lines_has(n.c_str()));
  CHECK(pack_system_prompt().find("Desktop Buddy") != std::string::npos);
  const LineStats s = lines_stats();
  std::printf("packs/zero: %zu sentences, %zu chains, %zu bytes\n", s.lines, s.chains, s.bytes);

  // Too late for the face is too late for the sentences.
  freeze_emotions();
  freeze_moods();
  put("faces/expressions.json", R"({"neutral":{}})");
  put("lines/neutral.txt", "Tarde.\n");
  CHECK(!pack_load(dir.c_str()));
  CHECK(lines_has("angry") && say("neutral") != "Tarde.");
  fs::remove(dir + "/faces/expressions.json");
  fs::remove(dir + "/pack.json");
  CHECK(!pack_load(dir.c_str()) && say("neutral") != "Tarde.");
  fs::remove_all(dir);
  return 0;
}

int main(int argc, char** argv) {
  if (test_bank_file() || test_normalize() || test_settings() || test_problems() ||
      test_say() || test_markov() || test_pack_load(argc > 1 ? argv[1] : "../../packs/zero"))
    return 1;
  std::printf("lines: %d checks OK\n", checks);
  return 0;
}
