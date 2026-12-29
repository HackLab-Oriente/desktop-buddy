// Host test for what the speaker gets.
//   c++ -std=c++17 -I../components/voice test_loudness.cpp
#include "loudness.h"

#include <cstdint>
#include <cstdio>

using buddy::Loudness;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

namespace {
constexpr int kRate = 24000;

float tone(int i, float hz, float level) {
  return level * 32767.0f * std::sin(2 * 3.14159265f * hz * static_cast<float>(i) / kRate);
}

// The highest that comes out of half a second of it, the start aside.
float level_of(Loudness& l, float hz, float level) {
  float top = 0;
  for (int i = 0; i < kRate / 2; i++) {
    const float out = std::fabs(l(tone(i, hz, level)));
    if (i > kRate / 4) top = std::max(top, out);
  }
  return top / 32768.0f;
}
}  // namespace

int main() {
  const float ceiling = Loudness::kCeiling * 32768.0f + 1;
  {
    // The worst there is: from one end to the other on every sample.
    Loudness l(kRate);
    for (int i = 0; i < kRate; i++) CHECK(std::fabs(l(i % 2 ? 32767.0f : -32768.0f)) <= ceiling);
  }
  {
    // A shout after silence: the first sample already fits.
    Loudness l(kRate);
    for (int i = 0; i < 1000; i++) CHECK(l(0) == 0);
    for (int i = 0; i < kRate; i++) CHECK(std::fabs(l(i / 12 % 2 ? 32767.0f : -32768.0f)) <= ceiling);
  }
  {
    Loudness quiet(kRate), loud(kRate), low(kRate);
    CHECK(level_of(quiet, 1500, 0.1f) > 0.13f);   // up
    CHECK(level_of(loud, 1500, 0.9f) > 0.3f);     // held, and not crushed
    CHECK(level_of(low, 60, 0.3f) < 0.08f);       // what the speaker cannot play
  }
  {
    // A peak does not leave the rest of the sentence low.
    Loudness l(kRate);
    level_of(l, 1500, 1.0f);
    CHECK(level_of(l, 1500, 0.1f) > 0.13f);
  }
  printf("loudness: all tests passed\n");
}
