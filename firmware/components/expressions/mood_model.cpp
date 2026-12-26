#include "mood_model.h"

#include <mutex>
#include <utility>

namespace buddy {

// The fallback set: exactly the four that were hard-coded before packs, so a
// board with no pack behaves as it always did.
const std::vector<Mood>& builtin_moods() {
  static const std::vector<Mood> v = {
      {"calm",     Anim::Breathe, 3200, 0.06f, 1, {}},
      {"excited",  Anim::Breathe,  700, 0.18f, 1, {}},
      {"thinking", Anim::Spin,     480, 0.0f,  1, {}},
      {"off",      Anim::Off,        0, 0.0f,  1, {}},
  };
  return v;
}

namespace {

std::mutex s_mu;
Moods& table() {
  static Moods t = std::make_shared<const std::vector<Mood>>(builtin_moods());
  return t;
}

}  // namespace

Moods moods() {
  std::lock_guard<std::mutex> lock(s_mu);
  return table();
}

int mood_index(const Moods& table, const char* name) {
  const std::vector<Mood>& t = *table;
  for (size_t i = 0; i < t.size(); i++)
    if (t[i].name == name) return static_cast<int>(i);
  return -1;
}

bool set_moods(std::vector<Mood> v) {
  if (v.empty()) return false;
  set_moods(std::make_shared<const std::vector<Mood>>(std::move(v)));
  return true;
}

void set_moods(Moods next) {
  std::lock_guard<std::mutex> lock(s_mu);
  table().swap(next);
}

}  // namespace buddy
