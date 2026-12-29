#pragma once
// Five bars that move with the voice, for the clock: with no eyes on the screen it is
// what says that the buddy is listening. Free of ESP dependencies, so that
// host_test/test_hearing_bars.cpp can draw them.
#include "face_paint.h"

namespace buddy {

class HearingBars {
 public:
  // What they cover, from their centre.
  static constexpr int kHalfW = 34, kHalfH = 20;

  void rest() { now_ = before_ = older_ = 0; }

  // Once per frame: the loudest sample since the last one, in dBFS. It goes from the
  // middle to the sides, up at once and down slowly.
  void step(float level) {
    older_ = before_;
    before_ = now_;
    now_ = std::max(facepaint::clampf((level - kQuiet) / (kLoud - kQuiet), 0.f, 1.f), now_ * kFall);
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
  // After the wake word a voice peaks at -33 to -43, and near the button at -23 to -32.
  // The room is at -60 or less.
  static constexpr float kQuiet = -58, kLoud = -30;
  static constexpr float kFall = 0.7f;
  static constexpr float kHalfWidth = 3.5f;
  static constexpr int kPitch = 14;

  float now_ = 0, before_ = 0, older_ = 0;
};

}  // namespace buddy
