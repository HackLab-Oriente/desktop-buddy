#pragma once
// What the buddy says without a brain: written banks, one per expression, and
// optionally a Markov chain recombining them. The bank is the floor and Markov
// an addition, so with any bank at all there is something to say.
//
// Knows nothing about files or JSON (that is components/pack) and does not
// touch the bus.
//
// THREADING: nothing here locks. set_lines() runs at boot, before the bus has
// subscribers; from then on every call belongs on the bus dispatch task.
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace buddy {

// A sentence longer than this does not fit the panel (round_face.cpp keeps 127
// bytes), so it is dropped from the bank instead of being shown cut.
constexpr size_t kMaxLineBytes = 120;
constexpr int kMaxWords = 40;
constexpr int kMaxNoRepeat = 32;

struct MarkovOpts {
  bool use_markov = false;
  int order = 2;           // 1..3 words of context
  int max_words = 20;      // 1..kMaxWords
  int no_repeat_last = 0;  // 0..kMaxNoRepeat
  float mix = 0.5f;        // chance of a generated sentence over a written one
  std::string pool;        // a key of `pools`; empty = its own bank only
};

struct LineBank {
  std::string expression;
  std::string text;        // one sentence per line
};

using LinePools = std::map<std::string, std::vector<std::string>>;

// What a normalized bank takes in memory, its index included.
inline size_t bank_bytes(const std::string& text) {
  size_t n = text.size() + sizeof(uint32_t);
  for (const char c : text) n += c == '\n' ? sizeof(uint32_t) : 0;
  return n;
}

// Leaves one trimmed, non-empty sentence per line, each ended by '\n'. Returns
// how many were dropped for being longer than kMaxLineBytes.
size_t normalize_bank(std::string& text);

// Replaces everything at once. An expression missing from `opts` gets the
// defaults above. Returns false and changes nothing when no bank has a usable
// sentence, which is right for a reload that went wrong. A chain that cannot be
// built costs only the generated sentences.
bool set_lines(std::vector<LineBank> banks, const LinePools& pools,
               const std::map<std::string, MarkovOpts>& opts, uint32_t seed);

// For a pack that brings none: the ones of the pack before are not its own.
void clear_lines();

// One sentence for `expression`. Without a bank of its own it borrows from
// neutral, or from whichever there is: false only when there are none at all.
bool lines_say(const char* expression, std::string& out);
bool lines_has(const char* expression);

// For the boot log.
struct LineStats {
  size_t banks = 0, lines = 0, chains = 0, bytes = 0;
};
LineStats lines_stats();

}  // namespace buddy
