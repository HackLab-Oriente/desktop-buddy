#pragma once
// "Got it", for when the button goes up and the answer is still seconds away: two
// short notes, the second one higher. Free of ESP dependencies, for
// host_test/test_loudness.cpp.

#include <cmath>
#include <cstdint>

namespace buddy {

constexpr int kNoteMs = 70;
constexpr int chirp_samples(int rate) { return 2 * rate * kNoteMs / 1000; }

// Sample `i` of it, 16-bit.
inline int16_t chirp(int i, int rate) {
  constexpr float kPi = 3.14159265f, kLevel = 0.2f;
  const int note = chirp_samples(rate) / 2;
  const float hz = i < note ? 880.0f : 1320.0f;   // a fifth
  const float at = static_cast<float>(i % note);
  // Each note comes and goes, or it would click.
  const float shape = std::sin(kPi * at / static_cast<float>(note));
  return static_cast<int16_t>(32767.0f * kLevel * shape * shape *
                              std::sin(2 * kPi * hz * at / static_cast<float>(rate)));
}

}  // namespace buddy
