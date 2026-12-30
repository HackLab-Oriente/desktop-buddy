#pragma once
// How the face moves: from one expression to the next, the way each one comes in, the
// blinks, where it looks and the mouth that talks. It only says what to draw: face_paint.h
// draws it. Free of ESP dependencies, so that host_test/test_face_motion.cpp can watch it.
#include "face_paint.h"
#include "face_text.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace buddy {

// Where a gesture has the face, over what it was doing.
struct Act {
  float x = 0, y = 0, turn = 0;
  float look_x = 0, look_y = 0;
  float open = 1, wide = 1, tall = 1;
  bool holds_look = false;   // the eyes go where it says, and not around
  bool slow = false;         // the shapes change like somebody who is tired
  bool fast = false;         // it needs every frame
};

// `t`: seconds since the expression came.
inline Act act(Gesture gesture, float t) {
  using facepaint::clampf;
  constexpr float kTurn = 6.2831853f;
  // Up and back in `lasts` seconds, from `from`.
  const auto bump = [t](float from, float lasts) {
    const float u = (t - from) / lasts;
    return u <= 0.f || u >= 1.f ? 0.f : sinf(kTurn / 2 * u);
  };
  const auto in = [t](float lasts) { return clampf(t / lasts, 0.f, 1.f); };
  Act a;
  switch (gesture) {
    case Gesture::Hop:
      a.y = -20 * bump(0, 0.3f) - 11 * bump(0.32f, 0.24f);
      a.tall = 1 + 0.12f * bump(0, 0.3f) - 0.16f * bump(0.27f, 0.12f);
      a.wide = 1 + 0.12f * bump(0.27f, 0.12f);
      a.fast = t < 0.6f;
      break;
    case Gesture::Shake:
      if (t < 1.2f) a.x = 7 * sinf(t * 52) * expf(t * -4.5f);
      a.y = 5 * in(0.17f);
      a.wide = 1 + 0.05f * in(0.17f);
      a.fast = t < 1.25f;
      break;
    case Gesture::Sink:
      a.y = 10 * in(0.9f);
      a.look_y = 7 * in(0.9f);
      a.slow = true;
      a.fast = t < 0.95f;
      break;
    case Gesture::Jump:
      a.y = -12 * bump(0, 0.5f);
      a.wide = 1 + 0.2f * bump(0, 0.34f);
      a.tall = 1 + 0.26f * bump(0, 0.34f);
      a.fast = t < 0.55f;
      break;
    case Gesture::Lean:
      a.turn = -0.16f;
      a.look_x = 9 * in(0.2f);
      a.look_y = -4;
      break;
    case Gesture::Doze: {   // nods off, and wakes up with a start
      const float c = fmodf(t, 5.f), fell = c < 3.6f ? (c / 3.6f) * (c / 3.6f) : clampf(1 - (c - 3.6f) / 0.16f, 0.f, 1.f);
      a.y = 11 * fell;
      a.open = c < 3.6f ? 1 - 0.7f * fell : 1;
      a.slow = true;
      a.fast = c > 3.5f && c < 3.8f;
      break;
    }
    case Gesture::Sweep:   // one side, and then the other
      a.look_x = t < 0.15f ? 0.f : t < 1 ? -15.f : t < 1.9f ? 15.f : 0.f;
      a.holds_look = t < 1.9f;
      break;
    case Gesture::Away:
      if (t < 1.6f) a.look_x = -17, a.turn = 0.09f, a.holds_look = true;
      break;
    case Gesture::Roll:   // of the eyes
      if (t < 0.9f) {
        a.look_x = -15 * cosf(kTurn / 2 * t / 0.9f);
        a.look_y = -16 * sinf(kTurn / 2 * t / 0.9f);
        a.holds_look = a.fast = true;
      } else {
        a.turn = 0.08f;
      }
      break;
    case Gesture::Stare:
      a.open = t > 0.25f && t < 1.1f ? 0.25f : 1.f;
      a.turn = 0.06f;
      a.fast = t < 1.3f;
      break;
    case Gesture::Beat: {
      const float c = fmodf(t, 0.95f), u = c / 0.2f, v = (c - 0.24f) / 0.2f;
      const float beat = 0.13f * (u < 1 ? sinf(kTurn / 2 * u) : 0.f) + 0.08f * (v > 0 && v < 1 ? sinf(kTurn / 2 * v) : 0.f);
      a.wide = a.tall = 1 + beat;
      a.fast = c < 0.46f && t < 6;   // and then only its breath
      if (t >= 6) a.wide = a.tall = 1;
      break;
    }
    case Gesture::Drop:
      a.y = -14 * bump(0, 0.25f) + 12 * in(0.33f);
      a.turn = 0.2f * in(0.33f);
      a.holds_look = true;
      a.fast = t < 0.4f;
      break;
    case Gesture::Waddle:
      if (t < 1.6f) {
        const float s = sinf(t * kTurn / 0.8f);
        a.x = 11 * s;
        a.turn = 0.13f * s;
        a.y = -7 * fabsf(s);
        a.fast = true;
      }
      break;
    case Gesture::None: break;
  }
  return a;
}

// How open the mouth is, 0..1, from how loud the speaker is. Against the loudest of the
// last words, as VoiceRing: the volume of a voice is its owner's business.
class Lips {
 public:
  void rest() { open_ = 0, loudest_ = kFaint; }
  // The loudest piece since the last time, in dBFS.
  float step(float dbfs, int ms) {
    using facepaint::clampf;
    dbfs = clampf(dbfs, -100.f, 0.f);
    loudest_ = std::max({kFaint, loudest_ - 0.006f * ms, dbfs});
    const float to = clampf((dbfs - loudest_ + 22) / 20, 0.f, 1.f);
    open_ += (to - open_) * (1 - expf(ms / (to > open_ ? -18.f : -55.f)));
    return open_;
  }

 private:
  static constexpr float kFaint = -40;
  float open_ = 0, loudest_ = kFaint;
};

// What it says, a few words at a time under the face.
class Subtitles {
 public:
  static constexpr int kY = 188, kHalfH = 20;   // where they are centred, and what they cover
  static constexpr const facetext::Face& kFace = facetext::kMedium;

  // `width`: the most that a line can take.
  void set(const std::string& text, int width) {
    pages_.clear();
    page_ = 0;
    at_ = 0;
    size_t from = 0;
    std::string line;
    while (from < text.size()) {
      const size_t space = std::min(text.find(' ', from), text.size());
      std::string word = text.substr(from, space - from);
      from = space + 1;
      if (word.empty()) continue;
      const std::string longer = line.empty() ? word : line + ' ' + word;
      if (facetext::width(kFace, longer) <= width) {
        line = longer;
        continue;
      }
      if (!line.empty()) pages_.push_back(line);
      while (facetext::width(kFace, word) > width) {   // a word that is a page and more
        const char *p = word.c_str(), *end = p + word.size(), *fits = p;
        while (p != end) {
          facetext::next_char(p, end);
          if (facetext::width(kFace, std::string(word.c_str(), p)) > width) break;
          fits = p;
        }
        if (fits == word.c_str()) fits = p;   // not even one letter: never for ever
        pages_.emplace_back(word.c_str(), fits);
        word.erase(0, pages_.back().size());
      }
      line = word;
    }
    if (!line.empty()) pages_.push_back(line);
  }
  void again() { page_ = 0, at_ = 0; }   // the voice begins now

  // `spoken`: a voice reads them. Otherwise somebody does.
  void step(int ms, bool spoken) {
    if (page_ + 1 >= pages_.size()) return;
    at_ += ms;
    const int lasts = time(pages_[page_], spoken);
    if (at_ < lasts) return;
    at_ -= lasts;
    page_++;
  }
  const std::string& line() const {
    static const std::string none;
    return pages_.empty() ? none : pages_[page_];
  }
  size_t pages() const { return pages_.size(); }
  int reading_ms() const {
    int all = 0;
    for (const std::string& page : pages_) all += time(page, false);
    return all;
  }

 private:
  // Letters, and not bytes: an á is two. A voice stops at the end of a sentence.
  static int time(const std::string& page, bool spoken) {
    int letters = 1;
    for (const char c : page) letters += (c & 0xC0) != 0x80;
    const bool stops = page.find_last_of(".?!,") == page.size() - 1;
    return spoken ? letters * 66 + (stops ? 200 : 0) : 450 + letters * 60;
  }
  std::vector<std::string> pages_;
  size_t page_ = 0;
  int at_ = 0;   // ms of this page
};

class FaceMotion {
 public:
  explicit FaceMotion(uint32_t (*random)()) : random_(random) {}

  struct Now {
    bool listens = false, thinks = false;
    bool talks = false;          // there are words under the face
    bool sounds = false;         // and a voice says them: `voice` is how open the mouth is, 0..1
    float voice = 0;
    bool looks = false;          // somebody said where to look
    float look_x = 0, look_y = 0;
    int sway = 10;               // how far it looks around on its own, in pixels
  };
  struct Frame {
    facepaint::Look look;
    float open = 100, gaze_x = 0, gaze_y = 0;
    bool fast = true;            // it is in the middle of something: another one soon
  };

  // The expression, as soon as it is another one. Holds it.
  void face(std::shared_ptr<const Emotion> to) {
    if (to == to_) return;
    const bool first = !to_;
    to_ = std::move(to);
    since_ = 0;
    if (first) {
      now_ = facepaint::Look(*to_);
      return;
    }
    // It blinks between the two, and changes behind the lids what cannot be half of each.
    // Already closing, or shut, this one is the blink.
    if (blink_ < 0) blink_ = 0;
    else if (blink_ >= kUpFromMs) blink_ = kDownMs * sqrtf(1 - lid(blink_));
    changes_ = true;
  }
  Frame step(int ms, const Now& in) {
    using facepaint::clampf;
    const Emotion& to = *to_;
    const facepaint::Look want(to);
    const int waited = std::clamp(ms, 1, 1000);   // while it listens it draws less often, and blinks as much
    ms = std::min(waited, kMaxStepMs);
    clock_ = (clock_ + ms) % kBreathMs;
    since_ += ms / 1000.f;
    if (since_ > 5000) since_ -= 4000;   // whole cycles of Doze, and the others are over
    Frame f;
    f.fast = false;

    // Whoever listens or thinks is not acting. But a reflex changes the face and asks at
    // once, and then the gesture goes first.
    const bool thinks = in.thinks && !in.listens && (to.gesture == Gesture::None || since_ >= kActsFor);
    const Act a = in.listens || thinks ? Act{} : act(to.gesture, since_);
    f.fast |= a.fast;

    // The shapes, as springs: they go a little further than where they stop.
    const bool swaps_shape = want.shape != now_.shape || want.count != now_.count;
    if (!(changes_ && swaps_shape)) {
      const float w = a.slow ? 9.f : 22.f, z = a.slow ? 1.f : 0.5f;
      each([&](float facepaint::Look::*field, int i) {
        float& at = now_.*field;
        const float end = want.*field;
        for (int left = ms; left > 0; left -= 5) {
          const float dt = std::min(left, 5) / 1000.f;
          speed_[i] += (-2 * z * w * speed_[i] - w * w * (at - end)) * dt;
          at += speed_[i] * dt;
        }
        if (fabsf(at - end) < 0.02f && fabsf(speed_[i]) < 0.3f) at = end, speed_[i] = 0;
        else f.fast = true;
      });
    }
    const float tint = 1 - expf(ms / -70.f);
    for (float facepaint::Look::*c : {&facepaint::Look::r, &facepaint::Look::g, &facepaint::Look::b,
                                      &facepaint::Look::r2, &facepaint::Look::g2, &facepaint::Look::b2}) {
      const float left = want.*c - now_.*c;
      if (fabsf(left) < 1) now_.*c = want.*c;
      else now_.*c += left * tint, f.fast = true;
    }
    // The mouth shrinks, changes and grows.
    const bool same = now_.mouth == want.mouth;
    const float size = same ? 1 : 0;
    if (fabsf(now_.mouth_size - size) > 0.01f) {
      now_.mouth_size += (size - now_.mouth_size) * (1 - expf(ms / -38.f));
      f.fast = true;
    } else {
      now_.mouth_size = size;
    }
    if (!same && now_.mouth_size < 0.15f) now_.mouth = want.mouth;

    // Down, shut for a frame, and up slower.
    if (blink_ >= 0) blink_ += std::min(ms, static_cast<int>(kDownMs));   // a slow face is seen shut too
    else if ((next_blink_ -= waited) <= 0) blink_ = 0;
    if (blink_ >= kDownMs && changes_) {
      changes_ = false;
      if (swaps_shape) {
        now_.shape = want.shape;
        now_.count = want.count;
        each([&](float facepaint::Look::*field, int i) { now_.*field = want.*field, speed_[i] = 0; });
      }
      now_.fill = want.fill;
      now_.flow = want.flow;
      now_.cheeks = want.cheeks;
      now_.pupil = want.pupil;
      now_.pupil_size = want.pupil_size;
    }
    if (blink_ >= kBlinkMs) {
      blink_ = -1;
      const int period = std::max(to.blink_period_ms, 1);
      // Now and then, two in a row.
      next_blink_ = random_() % 7 == 0 ? 160 : period / 2 + static_cast<int>(random_() % period);
    }
    f.fast |= blink_ >= 0;
    f.open = 100 * a.open * (blink_ >= 0 ? lid(blink_) : 1.f);

    // Where it looks.
    if ((next_look_ -= waited) <= 0) {
      const float wide = in.listens ? 3.f : in.talks ? 5.f : in.sway;
      rest_x_ = wide * around();
      rest_y_ = wide * 0.45f * around();
      next_look_ = random_() % 10 < 3 ? 260 : 900 + static_cast<int>(random_() % 2400);
    }
    float lx = clampf(rest_x_, -in.sway, in.sway), ly = rest_y_, turn = a.turn;
    if (thinks) {   // up, from one side to the other, as who looks for a word
      think_ = (think_ + ms) % 2400;
      const bool right = think_ < 1300;
      lx = right ? 13 : -11;
      ly = -17;
      turn = right ? 0.09f : -0.09f;
    } else {
      think_ = 0;
    }
    if (in.listens) turn = -0.1f;
    if (a.holds_look) lx = ly = 0;
    lx += a.look_x;
    ly += a.look_y;
    if (in.looks) lx = in.look_x, ly = in.look_y;
    const float was_x = gaze_x_, was_y = gaze_y_;
    f.fast |= glide(gaze_x_, lx, ms, 42, 0.1f);
    f.fast |= glide(gaze_y_, ly, ms, 42, 0.1f);
    f.fast |= glide(turn_, turn, ms, 83, 0.002f);
    f.fast |= glide(talk_, in.talks ? 1.f : 0.f, ms, 90, 0.01f);
    f.fast |= in.sounds;

    // It stretches the way it goes, the eye on that side is nearer, and it breathes.
    const float rush = clampf((fabsf(gaze_x_ - was_x) - fabsf(gaze_y_ - was_y)) / ms * 0.55f, -0.12f, 0.16f);
    const float breath = in.listens ? 0.f : sinf(clock_ * (6.2831853f / kBreathMs));
    f.look = now_;
    // A spring goes past where it stops, and there is no eye of less than nothing: it would
    // be drawn out of its box.
    for (float facepaint::Look::*least : {&facepaint::Look::width, &facepaint::Look::height, &facepaint::Look::openness})
      f.look.*least = std::max(now_.*least, 1.f);
    f.look.second = std::max(now_.second, 10.f);
    f.look.lift = std::max(now_.lift, 0.f);
    f.look.corner = std::max(now_.corner, 0.f);
    // An eye that grew must not be over the other one.
    if (now_.count != 1) f.look.gap = std::max(now_.gap, f.look.width * facepaint::S / 2 * std::max(1.f, f.look.second / 100) + 4);
    f.look.at_x = a.x;
    f.look.at_y = a.y + 1.3f * breath - talk_ * 30 - (in.sounds ? 3 * in.voice : 0);
    f.look.turn = turn_;
    f.look.size = 1 - 0.12f * talk_;
    f.look.wide = a.wide * (1 + rush);
    f.look.tall = a.tall * (1 - 0.8f * rush) * (1 + 0.013f * breath);
    f.look.near = gaze_x_ * 0.0028f;
    f.look.voice = in.sounds ? in.voice : -1;
    f.gaze_x = gaze_x_;
    f.gaze_y = gaze_y_;
    return f;
  }

  // Whether it is where it talks from, and there is room under it.
  bool up() const { return talk_ > 0.6f; }

  static constexpr int kDownMs = 80, kUpFromMs = 110, kBlinkMs = 280;

 private:
  static constexpr int kMaxStepMs = 150, kBreathMs = 4200;
  static constexpr float kActsFor = 1;   // seconds of a gesture that thinking waits for

  static float lid(int t) {
    if (t < kDownMs) return 1 - (t / static_cast<float>(kDownMs)) * (t / static_cast<float>(kDownMs));
    if (t < kUpFromMs) return 0;
    const float left = 1 - std::min(1.f, (t - kUpFromMs) / static_cast<float>(kBlinkMs - kUpFromMs));
    return 1 - left * left * left;
  }
  // Most of the way in `ms`. True until it is there.
  static bool glide(float& at, float to, int ms, float slow, float near) {
    if (at == to) return false;
    at = to + (at - to) * expf(ms / -slow);
    if (fabsf(at - to) < near) at = to;
    return true;
  }
  template <typename F>
  static void each(F&& f) {
    using facepaint::Look;
    constexpr float Look::*kFields[kShapes] = {&Look::width, &Look::height, &Look::openness, &Look::lift, &Look::brow,
                                               &Look::corner, &Look::gap, &Look::y, &Look::tilt, &Look::second};
    for (int i = 0; i < kShapes; i++) f(kFields[i], i);
  }
  float around() { return static_cast<int>(random_() % 2001) / 1000.f - 1; }

  static constexpr int kShapes = 10;
  uint32_t (*random_)();
  std::shared_ptr<const Emotion> to_;
  facepaint::Look now_;
  float speed_[kShapes] = {};
  bool changes_ = false;         // there is something to change when the eyes are shut
  float since_ = 0;              // seconds since the expression came
  int blink_ = -1;               // ms of a blink. -1: the eyes are open
  int next_blink_ = 2000, next_look_ = 1500, clock_ = 0, think_ = 0;
  float rest_x_ = 0, rest_y_ = 0;
  float gaze_x_ = 0, gaze_y_ = 0, turn_ = 0, talk_ = 0;
};

}  // namespace buddy
