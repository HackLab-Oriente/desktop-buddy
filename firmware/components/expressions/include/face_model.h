#pragma once
// The parametric face model — renderer-agnostic. Expressions are data (eye
// geometry + blink temperament + colour); the renderer maps them to whatever
// panel it drives, and the colour is shared with the LED ring so the eyes and
// the halo always agree.
//
// The table used to be a C++ constant, which made a group decision one
// person's call. It is now a runtime table: the built-ins below are only the
// fallback, and a pack replaces them at boot (see components/pack).
//
// Still called "emotion" on purpose. Renaming it is #16's decision, not
// firmware's, and `face.emotion` is a published bus event — see
// docs/event-registry.md.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace buddy {

// openness: 0..100 (% of height the lids open). lift: rows the lower lid rises
// ("happy squint"). brow: +1 slants upper lids toward the nose (angry),
// -1 toward the temples (sad), 0 = none. Values are in the abstract 0..100
// model space; renderers scale to their panel.
enum class EyeShape : uint8_t { Round, Heart, Star, Cross, Arc };

struct EyeStyle {
  int width = 26, height = 30, openness = 100, lift = 0, brow = 0;
  EyeShape shape = EyeShape::Round;
  int corner = 42;    // Round only: corner radius, % of the width
  int count = 2;      // 1 is a cyclops
  int gap = 42;       // from the centre of the face to each eye, panel pixels
  int y = 0;          // both eyes and the mouth, panel pixels; + is down
  int tilt = 0;       // degrees, mirrored; + raises the inner corners
  int second = 100;   // the size of the right-hand eye, % of the other
};

enum class Fill : uint8_t { Shade, Two, Rainbow };
enum class Mouth : uint8_t { None, Smile, Sad, Flat, Open, Cat, Teeth };
enum class Pupil : uint8_t { None, Round, Slit, Shine };

// How it comes in. Auto is the one that goes with the name: gesture_of(), in face_motion.h.
enum class Gesture : uint8_t {
  Auto, None, Hop, Shake, Sink, Jump, Lean, Doze, Sweep, Away, Roll, Stare, Beat, Drop, Waddle
};

struct Emotion {
  std::string name;
  EyeStyle eye;
  int blink_period_ms = 3800;      // mean ms between blinks — sets temperament
  uint8_t r = 0, g = 190, b = 255; // the eye tint AND the LED ring colour
  std::string mood;                // LED mood to request with it; empty = none
  Fill fill = Fill::Shade;         // Shade darkens the colour downwards
  uint8_t r2 = 0, g2 = 0, b2 = 0;  // Fill::Two ends in this one
  bool flow = false;               // Fill::Rainbow moves
  Mouth mouth = Mouth::None;
  bool cheeks = false;
  Pupil pupil = Pupil::None;
  int pupil_size = 45;             // % of the smaller side of the eye
  Gesture gesture = Gesture::Auto;
};

// The active table, as it is now. Never null and never empty: it falls back to
// the built-ins. It can be replaced at any moment, so whoever reads more than one
// thing from it keeps this copy meanwhile, and the old one lives until they let go.
using Emotions = std::shared_ptr<const std::vector<Emotion>>;
Emotions emotions();

// The table of a buddy whose pack brings none.
const std::vector<Emotion>& builtin_emotions();

// Index into `table` by name, or -1 if unknown.
int emotion_index(const Emotions& table, const char* name);
inline int emotion_index(const char* name) { return emotion_index(emotions(), name); }

// The same, but falls back to ignoring case, that of accented Latin-1 letters
// included. For a name a model wrote: it may change the case of one it was given.
int emotion_index_any_case(const Emotions& table, const char* name);

// Replace the table, from any task. Ignored (and reported false) if `v` is empty
// or has no entry named "neutral" — the renderer starts there, and a pack that
// cannot render a neutral face is worse than no pack at all. "neutral" is moved
// to slot 0 on install, whatever order the pack listed it in.
bool set_emotions(std::vector<Emotion> v);
// Back to one that emotions() gave before.
void set_emotions(Emotions table);

}  // namespace buddy
