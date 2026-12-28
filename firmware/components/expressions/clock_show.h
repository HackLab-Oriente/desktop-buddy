#pragma once
// When the clock is there instead of the eyes. Free of ESP dependencies, so that
// host_test/test_clock_show.cpp can go through a day of it.
#include <cstdint>
#include <string>

namespace buddy {

class ClockShow {
 public:
  // The one somebody asked for ("on") stays through a conversation. The one that shows
  // by itself ("idle") goes for good when somebody comes, and never takes the place of
  // the other.
  void event(const std::string& payload) {
    if (payload != "idle") state_ = payload == "on" ? State::kAsked : State::kOff;
    else if (state_ == State::kOff) state_ = State::kUntilSomebody;
  }
  void somebody() {
    if (state_ == State::kUntilSomebody) state_ = State::kOff;
  }
  void touched() { state_ = State::kOff; }

  // With no eyes to see it think, the clock says so itself. For as long as a request
  // and its second try may take, in case the end of it is lost.
  void thinking(int64_t now) { busy_until_ = now + kThinkingMs; }
  void answered() { busy_until_ = 0; }

  bool visible() const { return state_ != State::kOff; }
  bool busy(int64_t now) const { return now < busy_until_; }

 private:
  static constexpr int64_t kThinkingMs = 70000;
  enum class State { kOff, kUntilSomebody, kAsked };
  State state_ = State::kOff;
  int64_t busy_until_ = 0;
};

}  // namespace buddy
