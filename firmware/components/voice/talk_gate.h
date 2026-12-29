#pragma once
// When somebody starts to talk and when they are done, without a button: by how loud
// each 32 ms of microphone is against how loud the room is. Apart from the hardware
// so that host_test/test_talk_gate.cpp can.
//
// It does not know a voice from a television. That is why it only decides after the
// wake word, and for a limited time.

#include <algorithm>

namespace buddy {

class TalkGate {
 public:
  enum class State { kQuiet, kTalking, kDone };

  // While nobody is expected to talk: one piece, its loudest sample in dBFS. Down at
  // once and up slowly: a pause between two words shows the room again, and a fan
  // that is switched on is part of it after some seconds.
  void room(float level) {
    floor_ = std::min(floor_ + kRiseDb, std::max(level, kLowestFloor));
  }

  // Right after the wake word. The end of it is still sounding, and is not a turn.
  void expect() {
    state_ = State::kQuiet;
    recent_ = 0;
    silent_ = 0;
    tail_ = kTail;
  }

  State feed(float level) {
    room(level);
    if (tail_ > 0) {
      tail_--;
    } else if (state_ == State::kQuiet) {
      recent_ = ((recent_ << 1) | (level > floor_ + kStartDb ? 1u : 0u)) & ((1u << kLooked) - 1);
      if (__builtin_popcount(recent_) >= kLoud) state_ = State::kTalking;
    } else if (state_ == State::kTalking) {
      // A knock in the silence takes some of it back, and not all, or somebody who types
      // would never be done.
      silent_ = level > floor_ + kGoOnDb ? std::max(0, silent_ - kKnock) : silent_ + 1;
      if (silent_ >= kSilent) state_ = State::kDone;
    }
    return state_;
  }

  float floor() const { return floor_; }

 private:
  // From the assembled buddy, by the button: a voice peaks at -23 to -32 dBFS, and the
  // quietest piece of the room at -66 to -70. After the wake word,
  // from farther away: understood at -33 to -43, not at -53.
  static constexpr float kLowestFloor = -66;
  static constexpr float kRiseDb = 0.032f;       // 1 dB a second
  static constexpr float kStartDb = 11;
  static constexpr float kGoOnDb = 7;            // the end of a sentence is quieter
  static constexpr int kTail = 6;                // 192 ms
  static constexpr int kLooked = 6, kLoud = 4;   // 128 ms of 192: a clap is less
  static constexpr int kKnock = 3;
  static constexpr int kSilent = 31;             // 1 s: people stop to think

  State state_ = State::kQuiet;
  float floor_ = 0;   // the first piece brings it down
  unsigned recent_ = 0;
  int silent_ = 0;
  int tail_ = 0;
};

}  // namespace buddy
