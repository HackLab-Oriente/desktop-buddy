#pragma once
// What must not go by unseen, one at a time and the last one first. Free of ESP
// dependencies, so that host_test/test_notices.cpp can go through a day of it.
#include <cstdint>
#include <string>
#include <vector>

namespace buddy {

class Notices {
 public:
  static constexpr size_t kMax = 24;   // as many reminders as there can be, and some timers

  // `ms`: how long it stays if nobody comes, or 0 for as long as it takes.
  void add(std::string text, int64_t now, int64_t ms) {
    if (all_.size() >= kMax) all_.erase(all_.begin());
    all_.push_back({std::move(text), ms, now + ms});
  }

  // Whether there is one now. While something covers them, their time does not run.
  bool now(int64_t now, bool covered) {
    for (size_t i = 0; i < all_.size();) {
      Notice& n = all_[i];
      // Nor for one under another.
      if (n.ms && (covered || i + 1 < all_.size())) n.until = now + n.ms;
      else if (n.ms && now >= n.until) {
        all_.erase(all_.begin() + static_cast<long>(i));
        i = 0;   // the one that was under it begins its time now
        continue;
      }
      i++;
    }
    return !all_.empty();
  }

  const std::string& text() const { return all_.back().text; }   // only if there is one

  // Somebody saw it. False if there was none.
  bool drop() {
    if (all_.empty()) return false;
    all_.pop_back();
    return true;
  }

 private:
  struct Notice {
    std::string text;
    int64_t ms, until;
  };
  std::vector<Notice> all_;
};

}  // namespace buddy
