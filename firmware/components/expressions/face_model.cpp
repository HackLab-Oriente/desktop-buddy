#include "face_model.h"

#include <cstring>
#include <utility>

namespace buddy {
namespace {

// The fallback set. A board with no pack — or with a pack that fails to
// parse — still has a face. See set_emotions() for why "neutral" is required.
const std::vector<Emotion>& builtins() {
  static const std::vector<Emotion> v = {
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
  return v;
}

std::vector<Emotion>& table() {
  static std::vector<Emotion> t = builtins();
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

// Set once the render task exists. From then on the table's storage is being
// read every frame and must not move.
bool s_frozen = false;

}  // namespace

const Emotion* emotions() { return table().data(); }
int emotion_count() { return static_cast<int>(table().size()); }

int emotion_index(const char* name) {
  const std::vector<Emotion>& t = table();
  for (size_t i = 0; i < t.size(); i++)
    if (t[i].name == name) return static_cast<int>(i);
  return -1;
}

int emotion_index_any_case(const char* name) {
  const int exact = emotion_index(name);
  if (exact >= 0) return exact;
  const std::string wanted = lower(name);
  const std::vector<Emotion>& t = table();
  for (size_t i = 0; i < t.size(); i++)
    if (lower(t[i].name) == wanted) return static_cast<int>(i);
  return -1;
}

void freeze_emotions() { s_frozen = true; }
bool emotions_frozen() { return s_frozen; }

bool set_emotions(std::vector<Emotion> v) {
  if (s_frozen) return false;   // a swap here would free the table mid-frame
  if (v.empty()) return false;
  // "neutral" is required AND canonised to slot 0. The render task starts at
  // s_emotion == 0 and holds there until the first face.emotion event, which
  // does not arrive until after the network is up. Without this, a pack that
  // lists another expression first would show it for the whole splash; requiring
  // neutral only guarantees it exists somewhere, not that it is what boots.
  size_t idx = v.size();
  for (size_t i = 0; i < v.size(); i++)
    if (v[i].name == "neutral") { idx = i; break; }
  if (idx == v.size()) return false;
  if (idx != 0) std::swap(v[0], v[idx]);
  table() = std::move(v);
  return true;
}

}  // namespace buddy
