#pragma once
// What moves with the voice while the buddy listens: the eyes, or five bars on the clock.
// Free of ESP dependencies, so that host_test/test_hearing_show.cpp can draw them.
#include "face_paint.h"

namespace buddy {

// 0 for the quiet of a room, 1 for a voice next to the buddy. After the wake word a voice
// peaks at -33 to -43 dBFS, and near the button at -23 to -32. The room is at -60 or less.
inline float loudness(float dbfs) { return facepaint::clampf((dbfs + 58) / 28, 0.f, 1.f); }

// They begin as the expression is, come down to wait, and open again with the voice.
class HearingEyes {
 public:
  static constexpr int kWaiting = 65;   // of 100, as in a blink: clearly not one, and not asleep

  void rest() { level_ = 1; }

  // How open they are now, up fast and down slowly. `ms` since the last time: a big heart
  // takes four times as long to draw as a round eye, and both have to follow the voice.
  int step(float dbfs, int ms) {
    const float to = loudness(dbfs);
    level_ += (to - level_) * (1 - expf(ms / (to > level_ ? -50.f : -200.f)));
    return kWaiting + static_cast<int>((100 - kWaiting) * level_ + 0.5f);
  }

 private:
  float level_ = 1;
};

class HearingBars {
 public:
  // What they cover, from their centre.
  static constexpr int kHalfW = 34, kHalfH = 20;

  void rest() { now_ = before_ = older_ = 0; }

  // Once per frame, which here is always 40 ms: the loudest sample since the last one, in dBFS. It goes from the
  // middle to the sides, up at once and down slowly.
  void step(float level) {
    older_ = before_;
    before_ = now_;
    now_ = std::max(loudness(level), now_ * kFall);
  }

  // Half the height of one of them, from 0 to 4.
  float half_height(int bar) const {
    const float level = bar == 2 ? now_ : bar == 1 || bar == 3 ? before_ * 0.8f : older_ * 0.55f;
    return kHalfWidth + level * (kHalfH - 1 - kHalfWidth);
  }

  // Over whatever was there.
  void paint(uint16_t* fb, int cx, int cy, uint16_t ink) const {
    using namespace facepaint;
    for (int y = -kHalfH; y < kHalfH; y++)
      for (int x = -kHalfW; x < kHalfW; x++) put_at(fb, cx + x, cy + y, 0);
    for (int bar = 0; bar < 5; bar++) {
      const float tall = half_height(bar);
      for (int y = -kHalfH; y < kHalfH; y++)
        for (int x = -5; x <= 5; x++) {
          const float a = clampf(0.5f - round_box(x, y, kHalfWidth, tall, kHalfWidth), 0.f, 1.f);
          if (a > 0) blend_at(fb, cx + (bar - 2) * kPitch + x, cy + y, ink, a);
        }
    }
  }

 private:
  static constexpr float kFall = 0.7f;
  static constexpr float kHalfWidth = 3.5f;
  static constexpr int kPitch = 14;

  float now_ = 0, before_ = 0, older_ = 0;
};

}  // namespace buddy
