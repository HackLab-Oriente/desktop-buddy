#pragma once
// The pack's sentences: lines/<expression>.txt, and the `markov` and `pools`
// settings around them. Free of ESP dependencies like pack_parse.h, and with
// the same rules: absent -> default, wrong type -> ignored, everything capped.
//
// What is wrong is also written down in `problems`. The boot log prints them,
// and host_test/test_lines.cpp requires packs/zero to have none.
#include "pack_parse.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "lines.h"

namespace buddy {
namespace packparse {

constexpr size_t kMaxPools = 16;
constexpr size_t kMaxProblems = 16;
constexpr size_t kMaxLinesBytes = 128 * 1024;   // every bank and its index

struct PackLines {
  std::vector<LineBank> banks;
  LinePools pools;
  std::map<std::string, MarkovOpts> opts;
  std::vector<std::string> problems;

  void problem(std::string what) {
    if (problems.size() < kMaxProblems) problems.push_back(std::move(what));
  }
};

// The bank of an expression, without accents: `huraño` -> hurano.txt. The tool
// that builds the flash image only takes ASCII names, and the same accent can
// be stored as one code point or as two (macOS), which LittleFS sees as two
// files. Dropping it settles both. Empty when a character has no plain letter.
inline std::string bank_file(const std::string& expression) {
  // U+00C0..U+00FF. '?' has no equivalent.
  static const char kPlain[] =
      "AAAAAA?CEEEEIIII?NOOOOO?OUUUUY??aaaaaa?ceeeeiiii?nooooo?ouuuuy?y";
  static_assert(sizeof kPlain == 64 + 1, "one per code point");
  std::string out;
  for (size_t i = 0; i < expression.size(); i++) {
    const unsigned char c = expression[i];
    if (c < 0x80) { out.push_back(static_cast<char>(c)); continue; }
    if (++i >= expression.size()) return "";
    const unsigned char d = expression[i];
    if (c == 0xC3 && d >= 0x80 && d <= 0xBF) {
      const char plain = kPlain[d - 0x80];
      if (plain == '?') return "";
      out.push_back(plain);
    } else if ((c == 0xCC && d >= 0x80 && d <= 0xBF) ||
               (c == 0xCD && d >= 0x80 && d <= 0xAF)) {
      continue;   // a combining accent: the letter is already there
    } else {
      return "";
    }
  }
  return out.empty() ? out : out + ".txt";
}

inline void read_markov(const cJSON* o, const std::string& where, MarkovOpts& m,
                        PackLines& out) {
  if (!cJSON_IsObject(o)) return;
  const struct { const char* key; double lo, hi; } kRanges[] = {
      {"order", 1, 3}, {"mix", 0, 1}, {"max_words", 1, kMaxWords},
      {"no_repeat_last", 0, kMaxNoRepeat}};
  for (const auto& r : kRanges) {
    const cJSON* it = cJSON_GetObjectItemCaseSensitive(o, r.key);
    if (!it) continue;
    if (!cJSON_IsNumber(it))
      out.problem(where + ": " + r.key + " is not a number");
    else if (!(it->valuedouble >= r.lo && it->valuedouble <= r.hi))
      out.problem(where + ": " + r.key + " is out of range");
  }
  get_int(o, "order", m.order, 1, 3);
  get_float(o, "mix", m.mix, 0.0f, 1.0f);
  get_int(o, "max_words", m.max_words, 1, kMaxWords);
  get_int(o, "no_repeat_last", m.no_repeat_last, 0, kMaxNoRepeat);
  get_string(o, "pool", m.pool);
}

inline cJSON* parse_object(const std::string& json) {
  if (json.empty() || !depth_ok(json.c_str())) return nullptr;
  cJSON* root = cJSON_Parse(json.c_str());
  if (root && !cJSON_IsObject(root)) { cJSON_Delete(root); return nullptr; }
  return root;
}

// `manifest` is pack.json and `map` the expressions file; either may be empty.
// `names` are the expressions this buddy ends up with, and `read` gets a path
// under the pack and returns false if there is no such file.
inline PackLines read_lines(
    const std::string& manifest, const std::string& map,
    const std::vector<std::string>& names,
    const std::function<bool(const std::string&, std::string&)>& read,
    size_t max_bytes = kMaxLinesBytes) {
  PackLines out;
  MarkovOpts defaults;

  if (cJSON* root = parse_object(manifest)) {
    read_markov(cJSON_GetObjectItemCaseSensitive(root, "markov"), "pack.json",
                defaults, out);
    const cJSON* pools = cJSON_GetObjectItemCaseSensitive(root, "pools");
    if (cJSON_IsObject(pools)) {
      for (const cJSON* p = pools->child; p && out.pools.size() < kMaxPools; p = p->next) {
        if (!p->string || !name_ok(p->string) || !cJSON_IsArray(p)) continue;
        std::vector<std::string> members;
        for (const cJSON* e = p->child; e && members.size() < kMaxEntries; e = e->next) {
          if (!cJSON_IsString(e) || !e->valuestring) continue;
          bool known = false, repeated = false;
          for (const std::string& n : names) known |= n == e->valuestring;
          for (const std::string& n : members) repeated |= n == e->valuestring;
          if (!known)
            out.problem("pool " + std::string(p->string) +
                        " names an expression that does not exist");
          else if (!repeated)
            members.push_back(e->valuestring);
        }
        out.pools[p->string] = std::move(members);
      }
    }
    cJSON_Delete(root);
  }

  cJSON* faces = parse_object(map);
  size_t total = 0;
  std::map<std::string, std::string> files;   // file -> expression
  for (const std::string& name : names) {
    MarkovOpts m = defaults;
    const cJSON* e = faces ? cJSON_GetObjectItemCaseSensitive(faces, name.c_str()) : nullptr;
    if (cJSON_IsObject(e)) {
      m.use_markov = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(e, "use_markov"));
      read_markov(cJSON_GetObjectItemCaseSensitive(e, "markov"), name, m, out);
    }
    if (!m.pool.empty() && !out.pools.count(m.pool))
      out.problem(name + ": its pool is not declared in pack.json");
    out.opts[name] = m;

    const std::string file = bank_file(name);
    if (file.empty()) {
      out.problem(name + ": has a character that cannot be in a file name");
      continue;
    }
    if (!files.emplace(file, name).second)
      out.problem(name + " and " + files[file] + " share lines/" + file);
    LineBank bank;
    bank.expression = name;
    if (!read("lines/" + file, bank.text)) {
      out.problem(name + ": lines/" + file + " is missing or was refused");
      continue;
    }
    if (normalize_bank(bank.text) > 0)
      out.problem("lines/" + file + ": sentences over " +
                  std::to_string(kMaxLineBytes) + " bytes are skipped");
    if (bank.text.empty()) {
      out.problem("lines/" + file + ": no sentences");
      continue;
    }
    if (total + bank_bytes(bank.text) > max_bytes) {
      out.problem("lines/" + file + ": too much text in this pack");
      continue;
    }
    total += bank_bytes(bank.text);
    out.banks.push_back(std::move(bank));
  }
  cJSON_Delete(faces);
  return out;
}

}  // namespace packparse
}  // namespace buddy
