// Host test for what the speaker gets.
//   c++ -std=c++17 -I../components/voice test_loudness.cpp
#include "chirp.h"
#include "loudness.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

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
  {
    // No jump anywhere, the ends included, and it can be heard.
    int before = 0, top = 0;
    const int n = buddy::chirp_samples(16000);
    for (int i = 0; i < n; i++) {
      const int now = buddy::chirp(i, 16000);
      CHECK(std::abs(now - before) < 4000);
      top = std::max(top, std::abs(now));
      before = now;
    }
    CHECK(std::abs(before) < 50 && top > 5000);
  }
  // The same of the ones of voice.cues, note by note. It gives back how loud the notes
  // are, or 0 if one is wrong: CHECK would only leave the lambda.
  const auto loud = [](const buddy::Note (&notes)[3], buddy::Timbre timbre, int rate) {
    int top = 0, at = 0;
    for (const buddy::Note& note : notes) {
      const int n = buddy::note_samples(note, rate);
      for (int i = 0; i < n; i++) {
        const int now = std::abs(buddy::cue_sample(notes, timbre, at + i, rate));
        if ((i == 0 || i == n - 1) && now > 300) return 0;   // it would click
        top = std::max(top, now);
      }
      at += n;
    }
    return at == buddy::cue_samples(notes, rate) && buddy::cue_sample(notes, timbre, at, rate) == 0 ? top : 0;
  };
  const auto ends = [](const buddy::Note (&notes)[3]) {
    float hz = 0;
    for (const buddy::Note& note : notes)
      if (note.ms && note.level > 0) hz = note.to;
    return hz;
  };
  for (const buddy::Cue& cue : buddy::kCues) {
    for (const int rate : {16000, 24000}) {
      const int opens = loud(cue.opens, cue.timbre, rate), closes = loud(cue.closes, cue.timbre, rate);
      // Never over what a voice gets, and the one that goes down is softer.
      CHECK(closes > 1500 && opens > closes * 3 / 2 && opens < 32768 * Loudness::kCeiling);
    }
    CHECK(ends(cue.opens) > cue.opens[0].from && ends(cue.closes) < cue.closes[0].from);
    CHECK(ends(cue.closes) >= 600);
    CHECK(buddy::cue_samples(cue.opens, 1000) <= 200);   // the microphone waits for it
    CHECK(buddy::cue_named(cue.name) == &cue);
  }
  CHECK(!buddy::cue_named("off"));
  CHECK(buddy::cue_named("from the future") == buddy::cue_named("console"));
  printf("loudness: all tests passed\n");
}
