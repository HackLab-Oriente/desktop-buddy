#pragma once
// When somebody starts to talk and when they are done, without a button: by how loud
// each 32 ms of microphone is against how loud the room is. Apart from the hardware
// so that host_test/test_talk_gate.cpp can.
//
// The room has two levels. Its floor is the quietest there is. Music goes far over its
// own floor all the time, so there is also how loud the room gets, from the seconds
// before anybody talked. And there is how loud the voice is, from the wake word or
// from the turn before: what is much quieter than that is somebody or something else.
//
// It does not know a voice from a television that is as loud. That is why it only
// decides when somebody is expected to talk, and for a limited time.

#include <algorithm>
#include <cstdint>

namespace buddy {

class TalkGate {
 public:
  enum class State { kQuiet, kTalking, kDone };

  // While nobody is expected to talk: one piece, its loudest sample in dBFS.
  void room(float level) {
    lower_floor(level);
    before_[next_] = static_cast<int8_t>(std::clamp(level, -100.0f, 0.0f));
    next_ = (next_ + 1) % kBefore;
    kept_ = std::min(kept_ + 1, kBefore);
  }

  // Right after the wake word, which says how loud the voice is and is not the room.
  // The end of it is still sounding, and is not a turn.
  void expect() {
    voice_ = kept_ ? loudness(0, std::min(kept_, kWord), kKnocked) : kUnknown;
    learn_room(kWord);
    start(kTail);
  }

  // After an answer: the voice is the one of the turn before.
  void expect_more() {
    learn_room(0);
    start(0);
  }

  // A turn that the button ends. Of it, only how loud the voice is matters, for the
  // one after.
  void pressed() {
    voice_ = kUnknown;
    learn_room(0);
  }
  void held(float level) { follow_voice(level); }

  State feed(float level) {
    lower_floor(level);
    if (tail_ > 0) {
      tail_--;
    } else if (state_ == State::kQuiet) {
      recent_ = ((recent_ << 1) | (level > starts_at() ? 1u : 0u)) & ((1u << kLooked) - 1);
      if (__builtin_popcount(recent_) >= kLoud) state_ = State::kTalking;
    } else if (state_ == State::kTalking) {
      follow_voice(level);
      // A knock in the silence takes some of it back, and not all, or somebody who types
      // would never be done.
      silent_ = level > goes_on_at() ? std::max(0, silent_ - kKnock) : silent_ + 1;
      if (silent_ >= (loud_ > floor_ + kGoOnDb ? kSilentOver : kSilent)) state_ = State::kDone;
    }
    return state_;
  }

  float floor() const { return floor_; }
  float loud() const { return loud_; }
  float voice() const { return voice_; }

 private:
  // From the assembled buddy, by the button: a voice peaks at -23 to -32 dBFS, and the
  // quietest piece of the room at -66 to -70. After the wake word,
  // from farther away: understood at -33 to -43, not at -53. With music, a room of
  // -57 to -61.
  static constexpr float kLowestFloor = -66;
  static constexpr float kRiseDb = 0.032f;       // 1 dB a second
  static constexpr float kStartDb = 11;
  static constexpr float kGoOnDb = 7;            // the end of a sentence is quieter
  // Over how loud the room gets, but never so near the voice that it would be cut.
  static constexpr float kStartOverDb = 4, kStartUnderDb = 6;
  static constexpr float kGoOnOverDb = 2, kGoOnUnderDb = 7;
  static constexpr float kOtherDb = 20;          // under the voice: not that voice
  static constexpr float kHeardDb = -43;         // always a voice, if the room lets it
  static constexpr int kTail = 6;                // 192 ms
  static constexpr int kLooked = 6, kLoud = 4;   // 128 ms of 192: a clap is less
  static constexpr int kKnock = 2;
  static constexpr int kSilent = 31;             // 1 s: people stop to think
  static constexpr int kSilentOver = 37;         // over music, which covers the ends of words
  static constexpr int kWord = 47;               // 1.5 s: the wake word is in there
  static constexpr int kBefore = kWord + 125;    // and 4 s of the room
  static constexpr int kKnocked = 3;             // a knock is no more pieces than these
  static constexpr int kEnough = 31;             // 1 s of it says something
  static constexpr float kUnknown = -100;

  void start(int tail) {
    state_ = State::kQuiet;
    recent_ = 0;
    silent_ = 0;
    tail_ = tail;
  }

  // Down at once and up slowly: a pause between two words shows the room again, and a
  // fan that is switched on is part of it after some seconds.
  void lower_floor(float level) {
    floor_ = std::min(floor_ + kRiseDb, std::max(level, kLowestFloor));
  }

  void follow_voice(float level) { voice_ = std::max(voice_, level); }

  // The level `ago` pieces back, from 1.
  int8_t back(int ago) const { return before_[(next_ + kBefore - ago) % kBefore]; }

  // Of `n` pieces, without the last `skipped`: how loud it is when `louder` of them
  // are louder. The loudest of all would be a door, or a knock on the table.
  float loudness(int skipped, int n, int louder) const {
    int8_t levels[kBefore];
    for (int i = 0; i < n; i++) levels[i] = back(skipped + 1 + i);
    int8_t* it = levels + std::max(0, n - 1 - louder);
    std::nth_element(levels, it, levels + n);
    return *it;
  }

  // How loud the room gets, without the last pieces. With too few, what it knew
  // stands. It starts again after this, because what comes now is a voice.
  void learn_room(int skipped) {
    const int n = kept_ - skipped;
    if (n >= kEnough) loud_ = loudness(skipped, n, n / 10);
    kept_ = 0;
  }

  float starts_at() const {
    return std::max({floor_ + kStartDb, std::min(loud_ + kStartOverDb, voice_ - kStartUnderDb),
                     std::min(voice_ - kOtherDb, kHeardDb)});
  }
  float goes_on_at() const {
    return std::max({floor_ + kGoOnDb, std::min(loud_ + kGoOnOverDb, voice_ - kGoOnUnderDb),
                     voice_ - kOtherDb});
  }

  State state_ = State::kQuiet;
  float floor_ = 0;       // the first piece brings it down
  float loud_ = kUnknown;    // then the floor decides
  float voice_ = kUnknown;
  int8_t before_[kBefore] = {};
  int next_ = 0, kept_ = 0;
  unsigned recent_ = 0;
  int silent_ = 0;
  int tail_ = 0;
};

}  // namespace buddy
