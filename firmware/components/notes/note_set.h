#pragma once
// The notes and when to ask for one more, without NVS or a clock, so that
// host_test/test_notes.cpp can run them.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

#include "notes.h"
#include "utf8.h"

namespace buddy {

// Of one size and with no strings inside: it lives in PSRAM, whole.
class NoteSet {
 public:
  // Starting points, for the group to try out. The bytes are what counts: all of them
  // go with every question of the owner's.
  static constexpr size_t kMax = 40;
  static constexpr size_t kMaxText = 200;   // bytes of one; 100 letters in any alphabet of two each
  static constexpr size_t kMaxBytes = 2048;

  size_t size() const { return count_; }
  size_t bytes() const {
    size_t n = 0;
    for (size_t i = 0; i < count_; i++) n += strlen(notes_[i].text);
    return n;
  }
  uint32_t id(size_t i) const { return notes_[i].id; }
  const char* text(size_t i) const { return notes_[i].text; }

  // No room for another as long as one can be.
  bool full() const { return count_ >= kMax || bytes() + kMaxText > kMaxBytes; }

  NoteResult add(std::string_view text) {
    text = trim(text);
    if (!text_ok(text)) return NoteResult::kBad;
    if (find(text) < count_) return NoteResult::kSaved;
    if (count_ >= kMax || bytes() + text.size() > kMaxBytes) return NoteResult::kFull;
    put(count_++, ++last_id_, text);
    return NoteResult::kSaved;
  }

  NoteResult replace(uint32_t id, std::string_view text) {
    text = trim(text);
    const size_t at = find(id);
    if (at == count_) return NoteResult::kNotFound;
    if (!text_ok(text)) return NoteResult::kBad;
    const size_t same = find(text);
    if (same < count_ && same != at) return forget(id);   // it says what another one says
    if (bytes() - strlen(notes_[at].text) + text.size() > kMaxBytes) return NoteResult::kFull;
    put(at, id, text);
    return NoteResult::kSaved;
  }

  NoteResult forget(uint32_t id) {
    const size_t at = find(id);
    if (at == count_) return NoteResult::kNotFound;
    for (size_t i = at + 1; i < count_; i++) notes_[i - 1] = notes_[i];
    count_--;
    return NoteResult::kSaved;
  }

  // The numbers go on from where they were: a page left open must not change, by its
  // number, a note that came later.
  void clear() { count_ = 0; }

  // As it is saved: the last number given, and a line for each, "3 Tiene dos hijos."
  std::string save() const {
    std::string out;
    out.reserve(bytes() + 12 * (count_ + 1));
    out += std::to_string(last_id_) + "\n";
    for (size_t i = 0; i < count_; i++)
      out += std::to_string(notes_[i].id) + " " + notes_[i].text + "\n";
    return out;
  }

  // Replaces what there was. A line that makes no sense is left out: the rest is
  // still what the owner said.
  void load(std::string_view saved) {
    count_ = 0;
    last_id_ = 0;
    for (bool first = true; !saved.empty(); first = false) {
      const size_t end = saved.find('\n');
      std::string_view line = saved.substr(0, end);
      saved = end == std::string_view::npos ? std::string_view() : saved.substr(end + 1);
      uint32_t id = 0;
      if (!take_number(&line, &id)) continue;
      if (first) {
        last_id_ = id;
        continue;
      }
      if (line.empty() || line[0] != ' ' || id == 0 || find(id) < count_) continue;
      line = trim(line);
      if (count_ >= kMax || !text_ok(line) || bytes() + line.size() > kMaxBytes) continue;
      put(count_++, id, line);
      if (id > last_id_) last_id_ = id;
    }
  }

 private:
  struct Slot {
    uint32_t id;
    char text[kMaxText + 1];
  };

  static std::string_view trim(std::string_view s) {
    const size_t from = s.find_first_not_of(" \t\r\n");
    return from == std::string_view::npos ? std::string_view()
                                          : s.substr(from, s.find_last_not_of(" \t\r\n") - from + 1);
  }

  // One line of real text. Anything else would be refused by the API with every
  // question there is, or would look like another note.
  static bool text_ok(std::string_view s) {
    if (s.empty() || s.size() > kMaxText || !utf8_ok(s)) return false;
    for (const unsigned char c : s)
      if (c < 0x20 || c == 0x7F) return false;
    return true;
  }

  static bool take_number(std::string_view* line, uint32_t* out) {
    size_t i = 0;
    uint32_t n = 0;
    for (; i < line->size() && i < 9 && (*line)[i] >= '0' && (*line)[i] <= '9'; i++)
      n = n * 10 + static_cast<uint32_t>((*line)[i] - '0');
    line->remove_prefix(i);
    *out = n;
    return i > 0;
  }

  size_t find(uint32_t id) const {
    size_t i = 0;
    while (i < count_ && notes_[i].id != id) i++;
    return i;
  }
  size_t find(std::string_view text) const {
    size_t i = 0;
    while (i < count_ && text != notes_[i].text) i++;
    return i;
  }

  void put(size_t at, uint32_t id, std::string_view text) {
    notes_[at].id = id;
    memcpy(notes_[at].text, text.data(), text.size());
    notes_[at].text[text.size()] = '\0';
  }

  Slot notes_[kMax] = {};
  size_t count_ = 0;
  uint32_t last_id_ = 0;
};

// When the buddy may ask its owner something: the first time they talk, if it knows
// nothing yet, and then once in a while. The firmware says when because Claude, asked
// to do it "now and then", has no memory of when it last did.
class Curiosity {
 public:
  static constexpr int64_t kEveryMs = 3 * 60 * 60 * 1000;
  // It stops asking with half the room taken: the rest is for what they ask it to keep.
  static constexpr size_t kEnough = NoteSet::kMaxBytes / 2;

  // To be told to Claude with this question? The clock starts at boot.
  bool offer(int64_t now_ms, const NoteSet& notes) {
    const bool due = last_ms_ < 0 ? notes.size() == 0 || now_ms >= kEveryMs
                                  : now_ms - last_ms_ >= kEveryMs;
    offered_ = due && notes.bytes() < kEnough && !notes.full();
    return offered_;
  }

  // It counts once it is answered: a question that failed asked nothing.
  void answered(int64_t now_ms) {
    if (offered_) last_ms_ = now_ms;
    offered_ = false;
  }

 private:
  int64_t last_ms_ = -1;
  bool offered_ = false;
};

}  // namespace buddy
