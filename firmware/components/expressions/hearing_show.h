#pragma once
// What moves with the voice while the buddy listens: a ring around the eyes, or five bars
// on the clock.
// Free of ESP dependencies, so that host_test/test_hearing_show.cpp can draw them.
#include "face_paint.h"
#include "timer_rings.h"

#include <algorithm>
#include <cstdlib>

namespace buddy {

// 0 for the quiet of a room, 1 for a voice next to the buddy. After the wake word a voice
// peaks at -33 to -43 dBFS, and near the button at -23 to -32. The room is at -60 or less.
inline float loudness(float dbfs) { return facepaint::clampf((dbfs + 58) / 28, 0.f, 1.f); }

// The rim of the screen, around the eyes. It grows and brightens with the voice, against
// the loudest of the last words: after the wake word somebody can be 15 dB quieter than next to
// the button, and it has to move as much.
class VoiceRing {
 public:
  // Inside of that many rings of the timers.
  void make_room(int rings) { outer_ = TimerRings::kOuter - rings * TimerRings::kPitch; }
  // Nothing it draws is closer to the centre.
  int inner() const { return outer_ - 15; }

  void rest() {
    level_ = 0;
    loudest_ = kFaint;
    before_ = room_ = kRoom;
  }

  // The loudest sample since the last time, in dBFS, and how many ms ago that was. Up at
  // once and down in a tenth of a second, to follow the words.
  void step(float dbfs, int ms) {
    using facepaint::clampf;
    dbfs = clampf(dbfs, -100.f, 0.f);
    // A knock is louder than any voice and lasts one piece: it takes two to decide. And the
    // loudest stays between two words, or each one would reach the top.
    const float lasts = std::min(dbfs, before_);
    before_ = dbfs;
    if (lasts > loudest_) loudest_ += (lasts - loudest_) * (1 - expf(ms / -60.f));
    else loudest_ = std::max(kFaint, loudest_ - 0.004f * ms);
    // The noise of the room, down soon and up slowly: a word is over before it follows.
    if (dbfs < room_) room_ += (dbfs - room_) * (1 - expf(ms / -100.f));
    else room_ = std::min(kNoisy, room_ + 0.003f * ms);
    // As the wave itself, not in decibels: half as loud is half as big. With some room over
    // the loudest, so that it does not live at the top.
    const float wave = powf(10, (dbfs - loudest_ - 2) / 20), over = clampf((dbfs - room_ - 4) / 6, 0.f, 1.f);
    const float to = clampf((wave - 0.08f) / 0.92f, 0.f, 1.f) * over;
    level_ += (to - level_) * (1 - expf(ms / (to > level_ ? -30.f : -90.f)));
  }
  float level() const { return level_; }

  // How far to the sides the eyes can look without going under it, for the widest of
  // packs/zero. With no timer that is all they ever do on their own.
  int sway() const { return std::clamp(inner() - kEyes, 0, kSway); }
  static constexpr int kSway = 10, kEyes = 87;

  // Over whatever was there: a face that is wider than this loses its edge meanwhile.
  void paint(uint16_t* fb, uint16_t ink) const {
    using namespace facepaint;
    const int in = inner(), out = outer_ + 1;   // the gap to the timers is two
    const float half = 1.5f + 5.5f * level_, bright = 0.3f + 0.7f * level_;
    each_run([&](int x0, int y, int x1) {
      const float dy = y + 0.5f - CY;
      for (int x = x0; x < x1; x++) {
        const float dx = x + 0.5f - CX, d2 = dx * dx + dy * dy;
        if (d2 < in * in || d2 > out * out) continue;
        put_at(fb, x, y, 0);
        const float a = clampf(half + 0.5f - fabsf(sqrtf(d2) - (outer_ - half)), 0.f, 1.f);
        if (a > 0) blend_at(fb, x, y, ink, a * bright);
      }
    });
  }

  // The boxes to send for it, a quarter of the screen in all: f(x, y, w, h).
  template <typename F>
  void each_box(F&& f) const {
    for (int y = 0; y < facepaint::H; y += kRows) {
      // From the narrowest hole in these rows to the widest edge. Even, because DMA
      // wants four bytes.
      const int a = abs(y - facepaint::CY), b = abs(y + kRows - facepaint::CY);
      const int hole = half_width(inner(), std::max(a, b)) & ~1;
      const int edge = std::min((half_width(outer_ + 1, std::min(a, b)) + 2) & ~1, facepaint::CX);
      f(facepaint::CX - edge, y, edge - hole, kRows);
      f(facepaint::CX + hole, y, edge - hole, kRows);
    }
  }

 private:
  static constexpr int kRows = 8;
  static constexpr float kFaint = -40;    // the peak of a quiet voice: most are at -34 to -36
  static constexpr float kRoom = -58;     // the noise of most rooms
  static constexpr float kNoisy = -46;    // and of the worst

  static int half_width(int radius, int dy) {
    return dy < radius ? static_cast<int>(sqrtf(static_cast<float>(radius * radius - dy * dy))) : 0;
  }

  template <typename F>
  void each_run(F&& f) const {
    each_box([&](int x, int y, int w, int h) {
      for (int row = y; row < y + h; row++) f(x, row, x + w);
    });
  }

  float level_ = 0, loudest_ = kFaint, before_ = kRoom, room_ = kRoom;
  int outer_ = TimerRings::kOuter;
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

  // Over whatever was there, but for the ring of a timer.
  void paint(uint16_t* fb, int cx, int cy, uint16_t ink) const {
    using namespace facepaint;
    constexpr int kRim = TimerRings::kOuter - TimerRings::kPitch;
    for (int y = cy - kHalfH; y < cy + kHalfH; y++)
      for (int x = cx - kHalfW; x < cx + kHalfW; x++)
        if ((x - CX) * (x - CX) + (y - CY) * (y - CY) < kRim * kRim) put_at(fb, x, y, 0);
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
