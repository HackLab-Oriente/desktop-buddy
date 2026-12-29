#pragma once
// What must not go by unseen, one at a time and the last one first. Free of ESP
// dependencies, so that host_test/test_notices.cpp can go through a day of it.
#include <algorithm>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace buddy {

struct Notice {
  std::string text;
  int64_t ms = 0;    // how long it stays if nobody comes, or 0 for as long as it takes
  uint32_t id = 0;   // whose it is, for drop(), and what `seen` gets
  void (*seen)(uint32_t id) = nullptr;
};

class Notices {
 public:
  static constexpr size_t kMax = 28;     // as many reminders as there can be, and some timers
  static constexpr int64_t kSeenMs = 700;   // on the screen, for somebody to have read it

  void add(Notice notice, int64_t now) {
    if (all_.size() >= kMax) {
      // One that was to go by itself, before one that waits for somebody.
      auto old = std::find_if(all_.begin(), all_.end(), [](const Slot& s) { return s.notice.ms != 0; });
      all_.erase(old == all_.end() ? all_.begin() : old);
    }
    const int64_t until = now + notice.ms;
    all_.push_back({std::move(notice), until, ++last_});
  }

  // Whether there is one, asked for each frame. While something covers them, their time
  // does not run and nobody sees them.
  bool now(int64_t now, bool covered) {
    for (size_t i = 0; i < all_.size();) {
      Slot& s = all_[i];
      // Nor for one under another.
      if (s.notice.ms && (covered || i + 1 < all_.size())) s.until = now + s.notice.ms;
      else if (s.notice.ms && now >= s.until) {
        all_.erase(all_.begin() + static_cast<long>(i));
        i = 0;   // the one that was under it begins its time now
        continue;
      }
      i++;
    }
    const uint32_t on = covered || all_.empty() ? 0 : all_.back().serial;
    if (on != on_) {
      on_ = on;
      since_ = now;
    }
    return !all_.empty();
  }

  const std::string& text() const { return all_.back().notice.text; }   // only if there is one

  bool any() const { return !all_.empty(); }

  // Somebody touched the buddy: the one they were looking at goes, to `out`. False if
  // there was none, or it had just come up and they cannot have read it.
  bool touched(int64_t now, Notice* out) { return take(looking_at(now), out); }

  // Somebody may be talking to the buddy, or it was a television. The one on the screen
  // goes when they did talk, and comes back if they did not.
  void listening(int64_t now) { heard_over_ = looking_at(now); }
  bool talked(Notice* out) { return take(std::exchange(heard_over_, 0), out); }
  void nobody() { heard_over_ = 0; }

  // It is not needed any more.
  void drop(uint32_t id) {
    all_.erase(std::remove_if(all_.begin(), all_.end(), [id](const Slot& s) { return s.notice.id == id; }),
               all_.end());
  }

 private:
  struct Slot {
    Notice notice;
    int64_t until;
    uint32_t serial;
  };

  uint32_t looking_at(int64_t now) const { return on_ && now - since_ >= kSeenMs ? on_ : 0; }

  bool take(uint32_t serial, Notice* out) {
    for (size_t i = 0; serial && i < all_.size(); i++) {
      if (all_[i].serial != serial) continue;
      *out = std::move(all_[i].notice);
      all_.erase(all_.begin() + static_cast<long>(i));
      return true;
    }
    return false;
  }

  std::vector<Slot> all_;
  uint32_t last_ = 0;
  uint32_t on_ = 0;          // the one on the screen, and since when
  int64_t since_ = 0;
  uint32_t heard_over_ = 0;  // the one that was there when the microphone opened
};

}  // namespace buddy
