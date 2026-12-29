#pragma once
// The countdowns on the rim of the screen: a thin ring for each one, that goes away
// clockwise. The next one to end is outside. Free of ESP dependencies, so that
// host_test/test_timer_rings.cpp can draw them.
#include "face_paint.h"
#include "timer_set.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace buddy {

class TimerRings {
 public:
  // With one more the voice, inside of them, would be over the eyes.
  static constexpr int kMax = 3;
  static constexpr int kPitch = 5;       // a ring and the gap after it
  static constexpr int kWidth = 3;
  static constexpr int kOuter = 118;     // the bezel covers the last ones

  // What timers_list() says, the next one to end first. True if that looks different.
  bool update(const std::vector<TimerInfo>& timers) {
    Ring now[kMax] = {};
    const int n = static_cast<int>(std::min<size_t>(timers.size(), kMax));
    bool taken[kMax] = {};
    for (int i = 0; i < n; i++) {
      now[i].id = timers[i].id;
      const uint32_t total = std::max<uint32_t>(timers[i].total_s, 1);
      now[i].left = static_cast<int>(uint64_t{std::min(timers[i].left_s, total)} * kSteps / total);
      now[i].colour = -1;
      // Each one keeps its colour when another one ends before it.
      for (int k = 0; k < n_; k++)
        if (ring_[k].id == now[i].id) taken[now[i].colour = ring_[k].colour] = true;
    }
    for (int i = 0; i < n; i++)
      if (now[i].colour < 0) {
        now[i].colour = static_cast<int>(std::find(taken, taken + kMax, false) - taken);
        taken[now[i].colour] = true;
      }
    const bool same = n == n_ && std::equal(now, now + n, ring_, [](const Ring& a, const Ring& b) {
      return a.id == b.id && a.left == b.left;
    });
    std::copy(now, now + kMax, ring_);
    n_ = n;
    return !same;
  }

  int count() const { return n_; }

  // Over whatever was there.
  void paint(uint16_t* fb) const {
    using namespace facepaint;
    if (!n_) return;
    static constexpr uint16_t kColours[kMax] = {rgb(255, 180, 40), rgb(255, 105, 140), rgb(180, 140, 255)};
    float ex[kMax], ey[kMax];   // where each one ends
    for (int i = 0; i < n_; i++) {
      const float turn = 6.2831853f * (kSteps - ring_[i].left) / kSteps;
      ex[i] = sinf(turn);
      ey[i] = -cosf(turn);
    }
    const float inner = kOuter - kPitch * n_ + 1;
    for (int y = 0; y < H; y++) {
      const float dy = y + 0.5f - CY, hole2 = inner * inner - dy * dy;
      const int hole = hole2 > 0 ? static_cast<int>(sqrtf(hole2)) : 0;
      const int edge = std::min(static_cast<int>(sqrtf(120 * 120 - dy * dy)) + 1, CX);
      for (int x = CX - edge; x < CX + edge; x++) {
        if (hole && x == CX - hole) x = CX + hole;   // the rest of the face
        const float dx = x + 0.5f - CX, d2 = dx * dx + dy * dy;
        if (d2 < inner * inner || d2 > 120 * 120) continue;
        put_at(fb, x, y, 0);
        const float r = sqrtf(d2);
        const int i = r >= kOuter ? 0 : std::min(static_cast<int>((kOuter - r) * (1.f / kPitch)), n_ - 1);
        const float a = clampf(kWidth / 2.f + 0.5f - fabsf(r - (kOuter - kPitch * i - kWidth / 2.f)), 0.f, 1.f);
        if (a <= 0) continue;
        // Before the end of it, going clockwise from the top. No atan2f() per pixel.
        const bool before = dx * ey[i] - dy * ex[i] > 0;
        const bool gone = ring_[i].left > kSteps / 2 ? dx >= 0 && before : dx >= 0 || before;
        blend_at(fb, x, y, kColours[ring_[i].colour], gone && ring_[i].left < kSteps ? a * 0.18f : a);
      }
    }
  }

 private:
  static constexpr int kSteps = 720;   // a pixel of the rim
  struct Ring {
    uint32_t id;
    int left, colour;
  };
  Ring ring_[kMax] = {};
  int n_ = 0;
};

}  // namespace buddy
