#pragma once
// The countdowns and the idle clock, without a clock of their own: whoever calls
// says what time it is, so that host_test/test_timers.cpp can.

#include <algorithm>
#include <cstdint>
#include <vector>

namespace buddy {

struct TimerInfo {
  uint32_t id;
  uint32_t total_s;
  uint32_t left_s;   // rounded up: 0 only when it is over
};

class TimerSet {
 public:
  static constexpr size_t kMax = 8;
  static constexpr uint32_t kMaxSeconds = 24 * 60 * 60;

  // The id, or 0 when there is no room or the length makes no sense.
  uint32_t add(int64_t now_ms, uint32_t seconds) {
    if (seconds == 0 || seconds > kMaxSeconds || timers_.size() >= kMax) return 0;
    if (++last_id_ == 0) ++last_id_;
    timers_.push_back({last_id_, seconds, now_ms + int64_t{seconds} * 1000});
    return last_id_;
  }

  bool cancel(uint32_t id) {
    const auto it = std::find_if(timers_.begin(), timers_.end(), [id](const Timer& t) { return t.id == id; });
    if (it == timers_.end()) return false;
    timers_.erase(it);
    return true;
  }

  void clear() { timers_.clear(); }

  // One that is over, taken out, or 0. Call it until it says 0. The length and not
  // the id: it is what there is to say about it.
  uint32_t take_done(int64_t now_ms) {
    for (auto it = timers_.begin(); it != timers_.end(); ++it) {
      if (it->due_ms > now_ms) continue;
      const uint32_t total = it->total_s;
      timers_.erase(it);
      return total;
    }
    return 0;
  }

  // The next one to end comes first. By the exact time: in whole seconds, two that end
  // almost together would trade places twice a second.
  std::vector<TimerInfo> list(int64_t now_ms) const {
    std::vector<TimerInfo> out;
    std::vector<Timer> timers = timers_;
    std::stable_sort(timers.begin(), timers.end(), [](const Timer& a, const Timer& b) { return a.due_ms < b.due_ms; });
    for (const Timer& t : timers) {
      const int64_t left = std::max<int64_t>(0, t.due_ms - now_ms);
      out.push_back({t.id, t.total_s, static_cast<uint32_t>((left + 999) / 1000)});
    }
    return out;
  }

 private:
  struct Timer {
    uint32_t id;
    uint32_t total_s;
    int64_t due_ms;
  };
  std::vector<Timer> timers_;
  uint32_t last_id_ = 0;
};

// Whether anybody has been here lately. In pairs: one "idle", then one "active".
class IdleWatch {
 public:
  explicit IdleWatch(int64_t after_ms) : after_ms_(after_ms) {}

  // Somebody did something. True if that ends an idle time.
  bool touch(int64_t now_ms) {
    last_ms_ = now_ms;
    const bool was_idle = idle_;
    idle_ = false;
    return was_idle;
  }

  // True once, when the time without anybody is up.
  bool check(int64_t now_ms) {
    if (idle_ || now_ms - last_ms_ < after_ms_) return false;
    idle_ = true;
    return true;
  }

 private:
  const int64_t after_ms_;
  int64_t last_ms_ = 0;
  bool idle_ = false;
};

}  // namespace buddy
