#pragma once
// What is being said, from the text to the last word of the voice. Free of ESP
// dependencies: host_test/test_face_motion.cpp.
#include "face_motion.h"

namespace buddy {

class Speech {
 public:
  // The text on the bus lasts until `until`, and 0 takes it away. `turn` is odd while there
  // is a voice, from asking for it to its end, and another one for each. `dbfs`: how loud
  // it was since the last time, or kNone. True while it is said.
  bool step(int64_t now, int64_t until, int ms, uint32_t turn, float dbfs) {
    const bool voice = turn % 2;
    if (voice && dbfs > kNone) {
      sounded_ = turn;
      last_ = dbfs, last_at_ = now;
    }
    if (!on_) return false;
    // One that was already sounding when these words came says others.
    const bool mine = voice && turn != other_;
    sounds = voice && sounded_ == turn;
    if (mine && sounds && heard_ != turn) {   // the first sound: what was read until now begins again
      heard_ = turn;
      words.again();
    }
    if (mine && sounds) ended_ = 0;
    else if (heard_ && !ended_) ended_ = now;
    // It was coming and it never did: they were waiting for it, on the first ones.
    if (awaited_ && !mine && !heard_) {
      words.again();
      reads_until_ = now + words.reading_ms();
    }
    awaited_ = mine && !heard_;
    // The voice was enough, but it did not come: nobody would know what it said.
    if (voice) silent_since_ = now;
    if (hidden && !heard_ && now > silent_since_ + kVoiceMs) {
      hidden = false;
      words.again();
      reads_until_ = now + words.reading_ms();
    }
    // A piece of sound lasts longer than a frame, and between two sentences there is none.
    open = lips_.step(sounds && now - last_at_ < 80 ? last_ : kNone, ms);
    if (!awaited_) words.step(ms, mine);
    const bool more = voice && now < std::max(began_, last_at_) + kLongestMs;
    on_ = until != 0 && (more || (ended_ ? now < ended_ + 500 : now < std::max(until, reads_until_)));
    return on_;
  }
  // `width`: the most that a line can take. `only_voice`: the words are only for when there is none.
  void begin(const std::string& what, int width, int64_t now, uint32_t turn, bool only_voice = false) {
    text = what;
    words.set(text, width);
    lips_.rest();
    open = 0;
    began_ = now;
    reads_until_ = now + words.reading_ms();
    other_ = turn % 2 && sounded_ == turn ? turn : 0;
    heard_ = 0;
    ended_ = 0;
    awaited_ = false;
    hidden = only_voice;
    silent_since_ = now;
    on_ = true;
  }

  static constexpr float kNone = -100;
  std::string text;
  Subtitles words;
  bool sounds = false;   // there is a voice, and it began
  float open = 0;        // the mouth, 0..1
  bool hidden = false;   // the words are not for the screen

 private:
  static constexpr int64_t kLongestMs = 40000;   // without a sound: the end of a voice was lost
  static constexpr int64_t kVoiceMs = 400;       // from the words to asking for their voice
  Lips lips_;
  bool on_ = false, awaited_ = false;
  // Turns: the last one with a sound, the one that says these words, and one that says others.
  uint32_t sounded_ = 0, heard_ = 0, other_ = 0;
  float last_ = kNone;
  int64_t last_at_ = -kLongestMs, began_ = 0, reads_until_ = 0, ended_ = 0, silent_since_ = 0;
};

}  // namespace buddy
