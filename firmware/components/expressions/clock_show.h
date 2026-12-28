#pragma once
// When the clock is there instead of the eyes. Free of ESP dependencies, so that
// host_test/test_clock_show.cpp can go through a day of it.
#include <cstdint>
#include <string>

namespace buddy {

class ClockShow {
 public:
  // The one somebody asked for ("on") makes room for a conversation and comes back
  // after it. The one that shows by itself ("idle") goes for good when somebody comes,
  // and never takes the place of the other.
  void event(const std::string& payload) {
    if (payload == "idle") {
      if (state_ == State::kOff) state_ = State::kUntilSomebody, from_ = 0;
      return;
    }
    state_ = payload == "on" ? State::kAsked : State::kOff;
    from_ = 0;
  }
  void somebody(int64_t now) {
    if (state_ == State::kUntilSomebody) state_ = State::kOff;
    from_ = now + kSomebodyMs;
  }
  // The answer can take as long as the request may. After it there is a moment for
  // its words to reach the screen, which cover the clock on their own.
  void thinking(int64_t now) { from_ = now + kThinkingMs; }
  void answered(int64_t now) { from_ = now + kWordsMs; }
  void touched() { state_ = State::kOff; }

  bool visible(int64_t now) const { return state_ != State::kOff && now >= from_; }

 private:
  static constexpr int64_t kSomebodyMs = 8000;
  static constexpr int64_t kThinkingMs = 35000;
  static constexpr int64_t kWordsMs = 1000;
  enum class State { kOff, kUntilSomebody, kAsked };
  State state_ = State::kOff;
  int64_t from_ = 0;
};

}  // namespace buddy
