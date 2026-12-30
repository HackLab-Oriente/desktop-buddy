#pragma once
// The sounds that are not words. Free of ESP dependencies, for
// host_test/test_loudness.cpp.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <string>

namespace buddy {

// "Got it", for when the button goes up and the answer is still seconds away: two
// short notes, the second one higher.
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

// "I still hear you", after an answer: up, and as short as it can be, because the
// microphone opens after it. And "not any more": down, and softer, but not under
// 600 Hz, where this speaker has little left. The owner chooses which, by name, in
// voice.cues: config.cpp has the same names. None of them is the two notes above.
enum class Timbre : uint8_t { kSoft, kWood, kSquare };
struct Note {
  float from, to;   // Hz: it can slide
  int ms;           // 0: there is no such note
  float level;      // of full scale
};
struct Cue {
  const char* name;
  Timbre timbre;
  Note opens[3], closes[3];
};
constexpr Cue kCues[] = {
    {"drop", Timbre::kSoft, {{620, 1240, 110, 0.2f}}, {{1050, 620, 140, 0.1f}}},
    {"marimba", Timbre::kWood, {{587, 587, 70, 0.2f}, {880, 880, 130, 0.2f}},
     {{988, 988, 80, 0.1f}, {659, 659, 150, 0.1f}}},
    {"bubbles", Timbre::kSoft, {{520, 900, 60, 0.2f}, {600, 600, 20, 0}, {800, 1450, 70, 0.2f}},
     {{1200, 800, 70, 0.1f}, {600, 600, 25, 0}, {900, 610, 90, 0.1f}}},
    {"console", Timbre::kSquare, {{523, 523, 45, 0.13f}, {659, 659, 45, 0.13f}, {1047, 1047, 75, 0.13f}},
     {{988, 988, 55, 0.065f}, {659, 659, 95, 0.065f}}},
};

// Null for "off" only. A name that a newer firmware left is not a buddy that says
// nothing: it gets the last one, which is the factory's.
inline const Cue* cue_named(const std::string& name) {
  if (name == "off") return nullptr;
  for (const Cue& cue : kCues)
    if (name == cue.name) return &cue;
  return std::end(kCues) - 1;
}

constexpr int note_samples(const Note& note, int rate) { return rate * note.ms / 1000; }
constexpr int cue_samples(const Note (&notes)[3], int rate) {
  return note_samples(notes[0], rate) + note_samples(notes[1], rate) + note_samples(notes[2], rate);
}

// Sample `i` of one of them, 16-bit.
inline int16_t note_sample(const Note& note, Timbre timbre, int i, int rate) {
  constexpr float kTurn = 2 * 3.14159265f;
  const float at = static_cast<float>(i) / static_cast<float>(note_samples(note, rate));
  const float seconds = static_cast<float>(i) / static_cast<float>(rate);
  // Half of the change: the phase is what adds up on the way there.
  const float turns = seconds * (note.from + (note.to - note.from) * at / 2);
  // Without the whole ones, which cost std::sin a slower way.
  const float angle = kTurn * (turns - static_cast<float>(static_cast<int>(turns)));
  const float s = std::sin(angle);
  const float left = static_cast<float>(note.ms) / 1000 - seconds;
  // Each comes and goes, or it would click.
  float y = 0;
  switch (timbre) {
    case Timbre::kSoft: {
      const float shape = std::sin(kTurn / 2 * at);
      y = shape * shape * s;
      break;
    }
    case Timbre::kWood:   // a blow that dies away, and its high ring, sooner
      y = 1.25f * std::min({1.0f, seconds / 0.003f, 8 * (1 - at)}) * std::exp(-4 * at) *
          (s + 0.3f * std::exp(-8 * at) * std::sin(4 * angle));
      break;
    case Timbre::kSquare: {
      // The first three parts of a square wave. The third and the fifth come out of the
      // first with no more sines.
      const float s2 = s * s;
      const float third = s * (3 - 4 * s2), fifth = s * (5 - s2 * (20 - 16 * s2));
      y = std::min({1.0f, seconds / 0.004f, left / 0.008f}) * (s + third / 3 + fifth / 5);
      break;
    }
  }
  return static_cast<int16_t>(32767.0f * note.level * y);
}

// The same of all its notes, one after another.
inline int16_t cue_sample(const Note (&notes)[3], Timbre timbre, int i, int rate) {
  for (const Note& note : notes) {
    const int n = note_samples(note, rate);
    if (i < n) return note_sample(note, timbre, i, rate);
    i -= n;
  }
  return 0;
}

}  // namespace buddy
