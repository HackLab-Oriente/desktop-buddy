#pragma once
// What the speaker gets out of what the provider sends. Free of ESP dependencies,
// for host_test/test_loudness.cpp.

#include <algorithm>
#include <cmath>

namespace buddy {

// Speech is a few peaks over a low level. This small speaker distorts on the peaks,
// so those are held down and the rest goes up.
class Loudness {
 public:
  explicit Loudness(int rate) {
    const float dt = 1.0f / static_cast<float>(rate);
    const float rc = 1.0f / (2.0f * 3.14159265f * kHighpassHz);
    highpass_ = rc / (rc + dt);
    release_ = std::exp(-dt / kReleaseS);
  }

  // One sample in, one out, both 16-bit. Never over kCeiling of full scale.
  float operator()(float x) {
    y_ = highpass_ * (y_ + x - x_);
    x_ = x;
    const float loud = y_ * kGain;
    // Up at once, or the first peak would get through, and down slowly, or it would
    // follow the waveform and distort it itself.
    peak_ = std::max(std::fabs(loud), peak_ * release_);
    return peak_ > kCeiling * 32768.0f ? loud * (kCeiling * 32768.0f / peak_) : loud;
  }

  static constexpr float kCeiling = 0.35f;

 private:
  static constexpr float kHighpassHz = 400.0f;   // it cannot play what is below
  static constexpr float kGain = 1.5f;
  static constexpr float kReleaseS = 0.08f;

  float highpass_, release_, x_ = 0, y_ = 0, peak_ = 0;
};

}  // namespace buddy
