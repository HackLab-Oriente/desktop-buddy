#pragma once
// The mood model — what the LED ring does, as data.
//
// The animation vocabulary is a CLOSED short list on purpose. This is 12 LEDs
// updating next to a face that renders in ~30 ms; a mini-language for ring
// animation is a burrow with very little prize. Expressiveness lives in the
// parameters (colours, period, floor, direction). If a pack genuinely needs
// something these six cannot express, add a seventh primitive — not an
// interpreter.
//
// Mood NAMES, by contrast, are open: a pack invents as many as it likes. That
// is what stops led.mood from being a second closed vocabulary competing with
// the expression set (#19).
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace buddy {

// The ring's frame time, and the period floor that follows from it. Below two
// frames the phase advances by a whole cycle or more per frame, floor() snaps
// it back to zero, and the animation stops dead instead of going fast. The
// parser clamps to kMinPeriodMs so a pack cannot ask for that.
constexpr int kRingFrameMs = 40;
constexpr int kMinPeriodMs = 2 * kRingFrameMs;

// Flow: the colours travel around the ring, all of it lit.
enum class Anim { Solid, Breathe, Spin, Pulse, Flow, Off };

struct Rgb { uint8_t r = 0, g = 0, b = 0; };

struct Mood {
  std::string name;
  Anim anim = Anim::Breathe;
  int period_ms = 3200;   // full cycle; for Spin and Flow, one lap
  float floor = 0.06f;    // dimmest point of Breathe/Pulse, 0..1
  int dir = 1;            // Spin, Flow: +1 clockwise, -1 counter-clockwise
  // Empty means "follow the face" — the ring takes the current expression's
  // colour, which is what keeps eyes and halo agreeing by default. A pack that
  // sets colours here is deliberately breaking that tie.
  std::vector<Rgb> colors;
  bool spread = false;    // `colors` around the ring at once, not one after another
  // `dir` was present and was neither "cw" nor "ccw". Kept so the loader can
  // say so once: a typo there renders the wrong direction and nothing else.
  bool unknown_dir = false;
};

// As emotions(): keep the copy for as long as anything from it is in use.
using Moods = std::shared_ptr<const std::vector<Mood>>;
Moods moods();
int mood_index(const Moods& table, const char* name);
inline int mood_index(const char* name) { return mood_index(moods(), name); }

// The table of a buddy whose pack brings none.
const std::vector<Mood>& builtin_moods();

// Replace the table, from any task. Ignored (false) if `v` is empty.
bool set_moods(std::vector<Mood> v);
void set_moods(Moods table);

}  // namespace buddy
