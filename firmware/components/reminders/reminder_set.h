#pragma once
// The reminders without NVS or a clock, so that host_test/test_reminders.cpp can run
// them.

#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "reminders.h"
#include "utf8.h"
#include "wall_time.h"

namespace buddy {

// Of one size and with no strings inside: it lives in PSRAM, whole, and a copy of it is
// how a change is undone. In the order they will be told.
class ReminderSet {
 public:
  static constexpr size_t kMax = 20;
  static constexpr size_t kMaxText = 120;   // bytes; the screen holds about as many

  size_t size() const { return count_; }
  uint32_t id(size_t i) const { return all_[i].id; }
  WallMinutes when(size_t i) const { return all_[i].when; }
  const char* text(size_t i) const { return all_[i].text; }
  bool told(size_t i) const { return all_[i].told; }   // and nobody has seen it

  ReminderResult add(WallMinutes now, WallMinutes when, std::string_view text) {
    text = trimmed(text);
    if (!plain_line(text, kMaxText)) return ReminderResult::kBad;
    // "In a minute", asked at 7:59:58, comes for 8:00 when it is 8:01 already.
    if (when + 1 < now) return ReminderResult::kPast;
    for (size_t i = 0; i < count_; i++)
      if (!all_[i].told && all_[i].when == when && text == all_[i].text) return ReminderResult::kSaved;
    if (count_ >= kMax) return ReminderResult::kFull;
    put(++last_id_, when, text);
    return ReminderResult::kSaved;
  }

  // The old ones go first, to leave room. Unless it is kSaved, only a part was done and
  // the caller goes back to its copy.
  ReminderResult change(const std::vector<uint32_t>& old, WallMinutes now,
                        const std::vector<NewReminder>& fresh) {
    for (uint32_t id : old)
      // Seen a moment ago: what they want is the new one.
      if (cancel(id) != ReminderResult::kSaved && fresh.empty()) return ReminderResult::kNotFound;
    for (const NewReminder& one : fresh) {
      const ReminderResult result = add(now, one.when, one.text);
      if (result != ReminderResult::kSaved) return result;
    }
    return ReminderResult::kSaved;
  }

  ReminderResult cancel(uint32_t id) {
    const size_t at = find(id);
    if (at == count_) return ReminderResult::kNotFound;
    for (size_t i = at + 1; i < count_; i++) all_[i - 1] = all_[i];
    count_--;
    return ReminderResult::kSaved;
  }

  // The first one to tell now, or size().
  size_t due(WallMinutes now) const {
    size_t i = 0;
    while (i < count_ && all_[i].told) i++;
    return i < count_ && all_[i].when <= now ? i : count_;
  }

  // It stays until somebody sees it. Not saved: after a restart it is told again.
  void tell(size_t i) { all_[i].told = true; }

  size_t find(uint32_t id) const {
    size_t i = 0;
    while (i < count_ && all_[i].id != id) i++;
    return i;
  }

  // As it is saved: the last number given, and a line for each, "3 2026-12-30 08:00 Llamar."
  std::string save() const {
    std::string out;
    out.reserve(12 + count_ * (kMaxText + kWallText + 13));
    out += std::to_string(last_id_) + "\n";
    for (size_t i = 0; i < count_; i++)
      out += std::to_string(all_[i].id) + " " + wall_text(all_[i].when) + " " + all_[i].text + "\n";
    return out;
  }

  // Replaces what there was. A line that makes no sense is left out.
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
      WallMinutes when = 0;
      if (id == 0 || find(id) < count_ || count_ >= kMax || line.size() < kWallText + 2 ||
          line[0] != ' ' || line[kWallText + 1] != ' ' || !wall_parse(line.substr(1, kWallText), &when))
        continue;
      line = trimmed(line.substr(kWallText + 2));
      if (!plain_line(line, kMaxText)) continue;
      put(id, when, line);
      if (id > last_id_) last_id_ = id;
    }
  }

 private:
  struct Slot {
    uint32_t id;
    WallMinutes when;
    bool told;
    char text[kMaxText + 1];
  };

  // There is room, and the text fits.
  void put(uint32_t id, WallMinutes when, std::string_view text) {
    size_t at = count_++;
    for (; at > 0 && all_[at - 1].when > when; at--) all_[at] = all_[at - 1];
    all_[at].id = id;
    all_[at].when = when;
    all_[at].told = false;
    memcpy(all_[at].text, text.data(), text.size());
    all_[at].text[text.size()] = '\0';
  }

  Slot all_[kMax] = {};
  size_t count_ = 0;
  uint32_t last_id_ = 0;
};

}  // namespace buddy
