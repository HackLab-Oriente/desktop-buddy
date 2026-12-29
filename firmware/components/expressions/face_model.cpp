#include "face_model.h"

#include <cstring>
#include <iterator>
#include <mutex>
#include <utility>

namespace buddy {

// The fallback set. A board with no pack — or with a pack that fails to
// parse — still has a face. See set_emotions() for why "neutral" is required.
const std::vector<Emotion>& builtin_emotions() {
  static const std::vector<Emotion> v = [] {
    std::vector<Emotion> all = {
        //name          eye {w,h,open,lift,brow}   blink  r    g    b     mood
        {"neutral",    {26, 30, 100,  0,  0},      3800,   0, 190, 255, "calm"},
        {"happy",      {26, 30, 100, 14,  0},      3000,  40, 235, 120, "excited"},
        {"curious",    {30, 34, 100,  0,  0},      2600,   0, 210, 235, "thinking"},
        {"sleepy",     {26, 30,  35,  0,  0},      6000,  90,  90, 200, "off"},
        {"surprised",  {34, 40, 100,  0,  0},      5000, 150, 240, 255, "excited"},
        {"angry",      {28, 28, 100,  0,  1},      3200, 255,  50,  25, "calm"},
        {"sad",        {24, 26,  75,  0, -1},      5200,  50, 110, 255, "calm"},
        {"suspicious", {26, 30,  55,  0,  1},      2200, 255, 180,  20, "calm"},
    };
    constexpr Gesture kActs[] = {Gesture::None, Gesture::Hop, Gesture::Lean, Gesture::Doze,
                                 Gesture::Jump, Gesture::Shake, Gesture::Sink, Gesture::Sweep};
    static_assert(std::size(kActs) == 8);
    for (size_t i = 0; i < all.size(); i++) all[i].gesture = kActs[i];
    return all;
  }();
  return v;
}

namespace {

std::mutex s_mu;
Emotions& table() {
  static Emotions t = std::make_shared<const std::vector<Emotion>>(builtin_emotions());
  return t;
}

std::string lower(const std::string& s) {
  std::string out = s;
  for (size_t i = 0; i < out.size(); i++) {
    const unsigned char c = out[i];
    const unsigned char before = i ? out[i - 1] : 0;
    if (c >= 'A' && c <= 'Z') out[i] = c + 0x20;
    // U+00C0..U+00DE, but not the multiplication sign.
    else if (before == 0xC3 && c >= 0x80 && c <= 0x9E && c != 0x97) out[i] = c + 0x20;
  }
  return out;
}

}  // namespace

Emotions emotions() {
  std::lock_guard<std::mutex> lock(s_mu);
  return table();
}

int emotion_index(const Emotions& table, const char* name) {
  const std::vector<Emotion>& t = *table;
  for (size_t i = 0; i < t.size(); i++)
    if (t[i].name == name) return static_cast<int>(i);
  return -1;
}

int emotion_index_any_case(const Emotions& table, const char* name) {
  const int exact = emotion_index(table, name);
  if (exact >= 0) return exact;
  const std::string wanted = lower(name);
  const std::vector<Emotion>& t = *table;
  for (size_t i = 0; i < t.size(); i++)
    if (lower(t[i].name) == wanted) return static_cast<int>(i);
  return -1;
}

bool set_emotions(std::vector<Emotion> v) {
  // "neutral" is required AND canonised to slot 0: it is what the renderer shows
  // until the first face.emotion, and when the expression it had is gone.
  size_t idx = v.size();
  for (size_t i = 0; i < v.size(); i++)
    if (v[i].name == "neutral") { idx = i; break; }
  if (idx == v.size()) return false;
  if (idx != 0) std::swap(v[0], v[idx]);
  set_emotions(std::make_shared<const std::vector<Emotion>>(std::move(v)));
  return true;
}

void set_emotions(Emotions next) {
  // Swapped and not assigned: the old table is freed after letting go of the lock.
  std::lock_guard<std::mutex> lock(s_mu);
  table().swap(next);
}

}  // namespace buddy
