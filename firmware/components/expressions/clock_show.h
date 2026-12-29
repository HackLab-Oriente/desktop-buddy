#pragma once
// When the clock is there instead of the eyes, and whether the buddy listens or thinks. Free of ESP dependencies, so that
// host_test/test_clock_show.cpp can go through a day of it.
#include <cstdint>
#include <string>

namespace buddy {

// Where each piece is centred in the two styles of clock.style: in one line, or the hour
// over the minutes. www/actions.html draws the same.
namespace clock_y {
constexpr int kLine = 108, kLineDate = 168;
constexpr int kInsideLine = 116, kInsideLineDate = 172;   // of two or three timer rings
constexpr int kHour = 58, kHalf = 104, kMinutes = 149, kStackedDate = 211;
}  // namespace clock_y

class ClockShow {
 public:
  // The one somebody asked for ("on") stays through a conversation. The one that shows
  // by itself ("idle") goes for good when somebody comes, and never takes the place of
  // the other. False, and no change, for a word that is none of the three.
  bool event(const std::string& payload) {
    if (payload == "on") state_ = State::kAsked;
    else if (payload == "off") state_ = State::kOff;
    else if (payload != "idle") return false;
    else if (state_ == State::kOff) state_ = State::kUntilSomebody;
    return true;
  }
  void somebody() {
    if (state_ == State::kUntilSomebody) state_ = State::kOff;
  }
  void touched() { state_ = State::kOff; }

  // With no eyes to see it think, the clock says so itself. For as long as a request
  // and its second try may take, in case the end of it is lost.
  void thinking(int64_t now) { busy_until_ = now + kThinkingMs; }
  void answered() { busy_until_ = 0; }

  // Whether it listens, for the eyes too. As long as the longest turn, in case the end of it is lost.
  void listening(int64_t now) { hearing_until_ = now + kListeningMs; }
  void heard() { hearing_until_ = 0; }

  bool visible() const { return state_ != State::kOff; }
  bool busy(int64_t now) const { return now < busy_until_; }
  bool hearing(int64_t now) const { return now < hearing_until_; }

 private:
  static constexpr int64_t kThinkingMs = 70000;
  static constexpr int64_t kListeningMs = 40000;
  enum class State { kOff, kUntilSomebody, kAsked };
  State state_ = State::kOff;
  int64_t busy_until_ = 0;
  int64_t hearing_until_ = 0;
};

}  // namespace buddy
