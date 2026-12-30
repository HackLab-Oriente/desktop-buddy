#pragma once
// The six technical clocks of clock.style: a circuit board, an oscilloscope, a terminal,
// seven segments, binary and a gauge. Each one also shows that the buddy listens or
// thinks, and the countdowns, without losing the hour. www/clocks.js draws the same while
// nothing happens: change both.
//
// Free of ESP dependencies: host_test/test_lab_clocks.cpp. Everything is drawn again in
// every frame, and Tiles tells which pieces are different and have to go to the panel.
#include "face_text.h"
#include "mono_font.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace buddy {
namespace labclock {

enum class Style { kBoard, kScope, kTerminal, kSegments, kBinary, kGauge };
constexpr int kStyles = 6;

// A word of clock.style. False for the ones that are not drawn here.
inline bool style_of(const std::string& name, Style* out) {
  static constexpr const char* kNames[kStyles] = {"board", "scope", "terminal", "segments", "binary", "gauge"};
  for (int i = 0; i < kStyles; i++)
    if (name == kNames[i]) return *out = static_cast<Style>(i), true;
  return false;
}

// How loud the voice was, 0..1, one for each frame while it listens.
class Levels {
 public:
  static constexpr int kSize = 75;   // three seconds
  void clear() { std::fill(level_, level_ + kSize, 0.f), at_ = 0; }
  void add(float level) { level_[at_ = (at_ + 1) % kSize] = facepaint::clampf(level, 0.f, 1.f); }
  // 0 is the last one.
  float ago(int n) const { return n < 0 || n >= kSize ? 0.f : level_[(at_ + kSize - n) % kSize]; }

 private:
  float level_[kSize] = {};
  int at_ = 0;
};

enum class Doing { kNothing, kHears, kThinks };

struct Now {
  std::string time;   // "10:45"
  std::string date;   // "MAR 29 DIC"
  std::string half;   // "AM", or "" on a 24-hour clock
  int hour = 0, minute = 0, second = 0;   // the hour from 0 to 23
  float part = 0;     // of this second, 0..1
  uint32_t ms = 0;    // since any moment, for what moves
  Doing doing = Doing::kNothing;
  const Levels* voice = nullptr;   // while it listens
  struct Timer {
    uint32_t left_s, total_s;
  } timer[3] = {};    // the next one to end first
  int timers = 0;
  int rssi = 0;       // dBm, 0 without WiFi
  int free_kb = 0;    // of internal RAM
  uint32_t up_s = 0;  // since it was turned on
};

// "mar 29 dic" in capitals: ASCII and the letters of Latin-1.
inline std::string capitals(std::string s) {
  bool accent = false;
  for (char& c : s) {
    const unsigned char u = static_cast<unsigned char>(c);
    if ((c >= 'a' && c <= 'z') || (accent && u >= 0xA0 && u != 0xB7 && u != 0xBF)) c = static_cast<char>(u - 0x20);
    accent = u == 0xC3;
  }
  return s;
}

// Which pieces of the frame are not as on the panel.
class Tiles {
 public:
  static constexpr int kSide = 24, kAcross = facepaint::W / kSide, kDown = facepaint::H / kSide;

  void forget() { known_ = false; }

  // f(x, y, w, h) for each run of them.
  template <typename F>
  void each_changed(const uint16_t* fb, F&& f) {
    for (int row = 0; row < kDown; row++) {
      int from = -1;
      for (int col = 0; col <= kAcross; col++) {
        bool changed = false;
        if (col < kAcross) {
          const uint32_t now = sum(fb, col, row);
          changed = !known_ || now != sum_[row][col];
          sum_[row][col] = now;
        }
        if (changed && from < 0) from = col;
        if (!changed && from >= 0) {
          f(from * kSide, row * kSide, (col - from) * kSide, kSide);
          from = -1;
        }
      }
    }
    known_ = true;
  }

 private:
  // FNV over pairs of pixels. The shift is what lets the high bits of a pixel reach the low ones.
  static uint32_t sum(const uint16_t* fb, int col, int row) {
    uint32_t h = 2166136261u;
    for (int y = 0; y < kSide; y++) {
      const uint16_t* p = fb + (row * kSide + y) * facepaint::W + col * kSide;
      for (int x = 0; x < kSide; x += 2) {
        h = (h ^ (p[x] | static_cast<uint32_t>(p[x + 1]) << 16)) * 16777619u;
        h ^= h >> 15;
      }
    }
    return h;
  }
  uint32_t sum_[kDown][kAcross] = {};
  bool known_ = false;
};

// ===== shapes. A pixel is centred at a half: 0 is the edge of the panel =====

using namespace facepaint;
constexpr float kTurn = 6.2831853f;

// `k` over `under`, already mixed: on a plain background it costs nothing more.
inline uint16_t mix(uint16_t under, uint16_t k, float a) { return blend565(under, k, clampf(a, 0.f, 1.f)); }

inline void fill(uint16_t* fb, uint16_t c) { std::fill(fb, fb + W * H, to_store(c)); }

// Part of a row, with soft ends.
inline void run(uint16_t* fb, int y, float x0, float x1, uint16_t c, float cover = 1) {
  x0 = clampf(x0, 0, W), x1 = clampf(x1, 0, W);
  if (y < 0 || y >= H || x1 <= x0 || cover <= 0) return;
  const uint16_t stored = to_store(c);
  for (int x = static_cast<int>(x0); x < x1; x++) {
    const float a = (lesser(x + 1, x1) - greater(x, x0)) * cover;
    if (a > 0.99f) fb[y * W + x] = stored;
    else blend_at(fb, x, y, c, a);
  }
}
inline void rect(uint16_t* fb, float x, float y, float w, float h, uint16_t c) {
  y = clampf(y, 0, H), h = lesser(h, H - y);
  for (int row = static_cast<int>(y); row < y + h; row++)
    run(fb, row, x, x + w, c, lesser(row + 1, y + h) - greater(row, y));
}

inline void disc(uint16_t* fb, float cx, float cy, float r, uint16_t c, float a = 1) {
  const float far2 = (r + 0.5f) * (r + 0.5f), in = greater(r - 0.5f, 0), in2 = in * in;
  each_pixel(cx - r - 1, cy - r - 1, cx + r + 1, cy + r + 1, [&](int x, int y) {
    const float dx = x + 0.5f - cx, dy = y + 0.5f - cy, d2 = dx * dx + dy * dy;
    if (d2 < far2) blend_at(fb, x, y, c, d2 <= in2 ? a : a * (r + 0.5f - sqrtf(d2)));
  });
}

// f(x, y, distance) for each pixel closer than `far` to a line, row by row: only those
// are looked at, however it leans.
template <typename F>
void near_line(float x0, float y0, float x1, float y1, float far, F&& f) {
  const float ex = x1 - x0, ey = y1 - y0, len2 = ex * ex + ey * ey, per = len2 > 0 ? 1 / len2 : 0;
  const float len = sqrtf(len2), slope = fabsf(ey) > 0.01f ? ex / ey : 0, wide = slope ? far * len / fabsf(ey) : 1e6f;
  const int top = static_cast<int>(clampf(lesser(y0, y1) - far, 0, H)), end = static_cast<int>(clampf(greater(y0, y1) + far + 1, 0, H));
  const float left = lesser(x0, x1) - far, right = greater(x0, x1) + far;
  for (int y = top; y < end; y++) {
    const float dy = y + 0.5f - y0, mid = x0 + dy * slope;
    const int from = static_cast<int>(clampf(greater(left, mid - wide), 0, W)), to = static_cast<int>(clampf(lesser(right, mid + wide) + 1, 0, W));
    for (int x = from; x < to; x++) {
      const float dx = x + 0.5f - x0, t = clampf((dx * ex + dy * ey) * per, 0.f, 1.f);
      const float px = dx - ex * t, py = dy - ey * t, d2 = px * px + py * py;
      if (d2 < far * far) f(x, y, sqrtf(d2));
    }
  }
}
inline void stroke(uint16_t* fb, float x0, float y0, float x1, float y1, float w, uint16_t c) {
  near_line(x0, y0, x1, y1, w / 2 + 0.5f, [&](int x, int y, float d) { blend_at(fb, x, y, c, w / 2 + 0.5f - d); });
}

// Light over light is not brighter: where two pieces of a beam meet there is no knot.
inline void light(uint16_t* fb, int x, int y, uint16_t c, float a) {
  if (x < 0 || x >= W || y < 0 || y >= H || a <= 0) return;
  uint16_t& p = fb[y * W + x];
  const uint16_t was = from_store(p), now = blend565(was, c, a > 1 ? 1 : a), full = blend565(0, c, a > 1 ? 1 : a);
  const int r = std::max(was & 0xF800, std::min(now & 0xF800, (full & 0xF800) + 0x1000));
  const int g = std::max(was & 0x07E0, std::min(now & 0x07E0, (full & 0x07E0) + 0x0080));
  const int b = std::max(was & 0x001F, std::min(now & 0x001F, (full & 0x001F) + 0x0002));
  p = to_store(static_cast<uint16_t>(r | g | b));
}
// How bright a beam is at a distance from its centre.
inline float beam_at(float d, float half) {
  const float core = half + 0.5f - d, halo = 0.34f * (1 - d / (half + 4));
  return greater(core, halo);
}
inline void beam(uint16_t* fb, float x0, float y0, float x1, float y1, float w, uint16_t c) {
  near_line(x0, y0, x1, y1, w / 2 + 4, [&](int x, int y, float d) { light(fb, x, y, c, beam_at(d, w / 2)); });
}
// y(x) from one column to another, as a beam. `bright(x)`: 0..1.
template <typename F, typename B>
void signal(uint16_t* fb, int x0, int x1, float w, uint16_t c, F&& y_at, B&& bright) {
  float y0 = y_at(x0);
  for (int x = x0; x < x1; x++) {
    const float y1 = y_at(x + 1), lo = lesser(y0, y1), hi = greater(y0, y1), far = w / 2 + 4;
    const int end = static_cast<int>(clampf(hi + far + 1, 0, H));
    const float lit = bright(x);
    for (int y = static_cast<int>(clampf(lo - far, 0, H)); y < end && lit > 0; y++) {
      const float at = y + 0.5f, d = at < lo ? lo - at : at > hi ? at - hi : 0;
      light(fb, x, y, c, lit * lesser(beam_at(d, w / 2), 1));
    }
    y0 = y1;
  }
}
template <typename F>
void signal(uint16_t* fb, int x0, int x1, float w, uint16_t c, F&& y_at) {
  signal(fb, x0, x1, w, c, y_at, [](int) { return 1.f; });
}

// Part of a ring, clockwise from the top: 0..1.
inline void arc(uint16_t* fb, float r, float w, float part, uint16_t on, uint16_t off) {
  part = clampf(part, 0.f, 1.f);
  const float out = r + w / 2 + 0.5f, in = r - w / 2 - 0.5f, ex = sinf(part * kTurn), ey = -cosf(part * kTurn);
  for (int y = static_cast<int>(CY - out); y < CY + out; y++) {
    const float dy = y + 0.5f - CY, hole2 = in * in - dy * dy, edge2 = out * out - dy * dy;
    if (edge2 <= 0) continue;
    const int hole = hole2 > 0 ? static_cast<int>(sqrtf(hole2)) : 0, edge = static_cast<int>(sqrtf(edge2)) + 1;
    for (int x = CX - edge; x < CX + edge; x++) {
      if (hole && x == CX - hole) x = CX + hole;
      const float dx = x + 0.5f - CX, d2 = dx * dx + dy * dy;
      if (d2 <= in * in || d2 >= out * out) continue;
      const bool before = dx * ey - dy * ex < 0;   // of its end
      const bool lit = part >= 1 || (part > 0.5f ? dx >= 0 || before : part > 0 && dx >= 0 && before);
      blend_at(fb, x, y, lit ? on : off, w / 2 + 0.5f - fabsf(sqrtf(d2) - r));
    }
  }
}

enum class Side { kLeft, kCentre, kRight };
inline void text(uint16_t* fb, const facetext::Face& face, const std::string& s, int x, int y, uint16_t c, Side side = Side::kCentre) {
  const int w = facetext::width(face, s);
  facetext::draw(fb, face, s, side == Side::kLeft ? x + w / 2 : side == Side::kRight ? x - w + w / 2 : x, y, c);
}

// ===== what the six share =====

template <typename... Args>
std::string print(const char* format, Args... args) {
  char out[40];
  snprintf(out, sizeof out, format, args...);
  return out;
}

// "4:05", or "2h05" from a hundred minutes on: there is room for four digits.
inline bool in_hours(uint32_t left_s) { return left_s >= 6000; }
inline std::string left(uint32_t s) {
  return in_hours(s) ? print("%uh%02u", static_cast<unsigned>(s / 3600), static_cast<unsigned>(s / 60 % 60))
                     : print("%u:%02u", static_cast<unsigned>(s / 60), static_cast<unsigned>(s % 60));
}
// What goes where the date was.
inline std::string below(const Now& t, const std::string& otherwise) {
  return t.timers ? "T1 " + left(t.timer[0].left_s) : otherwise;
}
inline float part_left(const Now::Timer& t) {
  return t.total_s ? clampf(static_cast<float>(t.left_s) / t.total_s, 0.f, 1.f) : 0.f;
}
inline float level(const Now& t, int ago) { return t.voice ? t.voice->ago(ago) : 0.f; }
// 0..1, always the same for the same two.
inline float chance(uint32_t i, uint32_t j) {
  uint32_t h = i * 374761393u + j * 668265263u;
  h = (h ^ h >> 13) * 1274126177u;
  return ((h ^ h >> 16) & 0xFFFF) / 65536.f;
}
// Turning once every `ms`, 0..1.
inline float phase(uint32_t now, uint32_t ms) { return static_cast<float>(now % ms) / ms; }

constexpr float kShade[3] = {1.f, 0.62f, 0.36f};   // of each timer of the gauge, over the background

// The timers in a row, each one as a little clock that empties and what is left of it. The
// ones that do not fit are a "+1" at the end.
inline void little_clocks(uint16_t* fb, const Now& t, int y, int room, uint16_t bg, uint16_t k) {
  constexpr int kR = 6, kGap = 7;
  const facetext::Face& face = t.timers == 1 ? facetext::kMono : facetext::kMonoTiny;
  std::string words[3];
  int width[3], shown = 0, all = -kGap;
  for (; shown < t.timers; shown++) {
    words[shown] = left(t.timer[shown].left_s);
    width[shown] = 2 * kR + 4 + facetext::width(face, words[shown]);
    if (all + kGap + width[shown] > room) break;
    all += kGap + width[shown];
  }
  const std::string more = shown < t.timers ? print("+%d", t.timers - shown) : "";
  if (!more.empty()) all += kGap + facetext::width(face, more);
  int x = CX - all / 2;
  for (int i = 0; i < shown; i++) {
    const float cx = x + kR, part = part_left(t.timer[i]), ex = sinf(part * kTurn), ey = -cosf(part * kTurn);
    each_pixel(cx - kR - 1, y - kR - 1, cx + kR + 1, y + kR + 1, [&](int px, int py) {
      const float dx = px + 0.5f - cx, dy = py + 0.5f - y, d = sqrtf(dx * dx + dy * dy);
      const bool before = dx * ey - dy * ex < 0;
      const bool lit = part >= 1 || (part > 0.5f ? dx >= 0 || before : part > 0 && dx >= 0 && before);
      blend_at(fb, px, py, d > kR - 1.3f || lit ? k : mix(bg, k, 0.15f), kR + 0.5f - d);
    });
    text(fb, face, words[i], x + 2 * kR + 4, y, k, Side::kLeft);
    x += width[i] + kGap;
  }
  if (!more.empty()) text(fb, face, more, x, y, mix(bg, k, 0.7f), Side::kLeft);
}

// What only changes with the hour, kept from one frame to the next. Two of the clocks are
// mostly that, and move twenty times a second: drawing it again was half of a core.
class Backdrop {
 public:
  // Room for a whole frame, or null to draw everything every time.
  void use(uint16_t* pixels) { pixels_ = pixels, key_.clear(); }

  bool keeps() const { return pixels_; }

  // Leaves in `fb` what `draw()` draws. `key` says what that depends on.
  template <typename F>
  void put(uint16_t* fb, const std::string& key, F&& draw) {
    if (pixels_ && key == key_) {
      std::copy(pixels_, pixels_ + W * H, fb);
      return;
    }
    draw();
    if (!pixels_) return;
    std::copy(fb, fb + W * H, pixels_);
    key_ = key;
  }
  // A part of it again, over what moves.
  void again(uint16_t* fb, int x0, int y0, int x1, int y1) const {
    if (!pixels_) return;
    for (int y = y0; y < y1; y++) std::copy(pixels_ + y * W + x0, pixels_ + y * W + x1, fb + y * W + x0);
  }

 private:
  uint16_t* pixels_ = nullptr;
  std::string key_;
};

// ===== the board =====

// From the chip to a contact on the rim, always with corners of 45 degrees.
struct Track {
  float x[4], y[4], at[4];   // `at`: how far along it is
  explicit Track(int i) {
    const float turn = (i * 3 + 1.5f) * kTurn / 60, cx = sinf(turn), cy = -cosf(turn);
    const bool side = fabsf(cx) * 46 > fabsf(cy) * 82;
    const float ex = CX + cx * 103, ey = CY + cy * 103;
    x[0] = side ? CX + copysignf(82, cx) : CX + clampf((ex - CX) * 0.72f, -70, 70);
    y[0] = side ? CY + clampf((ey - CY) * 0.62f, -34, 34) : CY + copysignf(46, cy);
    const float dx = ex - x[0], dy = ey - y[0], k = lesser(fabsf(dx), fabsf(dy));
    x[1] = side ? ex - copysignf(k, dx) : x[0];
    y[1] = side ? y[0] : ey - copysignf(k, dy);
    x[2] = side ? ex : x[0] + copysignf(k, dx);
    y[2] = side ? y[0] + copysignf(k, dy) : ey;
    x[3] = ex, y[3] = ey;
    at[0] = 0;
    for (int j = 1; j < 4; j++) {
      const float px = x[j] - x[j - 1], py = y[j] - y[j - 1];
      at[j] = at[j - 1] + sqrtf(px * px + py * py);
    }
  }
  float length() const { return at[3]; }
  void point(float d, float* px, float* py) const {
    int j = 1;
    while (j < 3 && d > at[j]) j++;
    const float all = at[j] - at[j - 1], u = all > 0 ? clampf((d - at[j - 1]) / all, 0.f, 1.f) : 0.f;
    *px = x[j - 1] + (x[j] - x[j - 1]) * u;
    *py = y[j - 1] + (y[j] - y[j - 1]) * u;
  }
  // From `d` to its end, on the rim.
  void paint(uint16_t* fb, float d, uint16_t c) const {
    float px, py;
    point(d, &px, &py);
    for (int j = 1; j < 4; j++) {
      if (at[j] <= d) continue;
      stroke(fb, px, py, x[j], y[j], 3, c);
      px = x[j], py = y[j];
    }
  }
  // A pulse with its tail, `d` of the way from the chip.
  void pulse(uint16_t* fb, float d, uint16_t c) const {
    for (int i = 13; i >= 0; i--) {
      const float q = d - i * 0.025f;
      if (q <= 0 || q > 1) continue;
      float px, py;
      point(q * length(), &px, &py);
      disc(fb, px, py, 3.4f - i * 0.18f, c, 1 - i / 14.f);
    }
  }
};

constexpr uint16_t kBoardInk = rgb(255, 207, 90);

// The chip with its pins: it covers where the tracks begin.
inline void chip(uint16_t* fb, const Now& t) {
  constexpr uint16_t pin = rgb(185, 195, 189);
  for (int i = 0; i < 11; i++)
    for (const int y : {66, 165}) rect(fb, 48 + i * 13.7f, y, 7, 9, pin);
  for (int i = 0; i < 5; i++)
    for (const int x : {27, 204}) rect(fb, x, 88 + i * 14, 9, 7, pin);
  each_pixel(35, 74, 205, 166, [&](int x, int y) {
    const float d = round_box(x + 0.5f - 120, y + 0.5f - 120, 85, 46, 6);
    if (d < 0.5f) blend_at(fb, x, y, d > -1.5f ? rgb(52, 60, 57) : rgb(16, 19, 18), 0.5f - d);
  });
  disc(fb, 45, 84, 2.6f, rgb(52, 60, 57));
  text(fb, facetext::kMonoTime, t.time, CX, 111, rgb(238, 244, 239));
  if (t.timers) little_clocks(fb, t, 149, 158, rgb(16, 19, 18), kBoardInk);
  else text(fb, facetext::kMono, t.half.empty() ? t.date : t.date + "  " + t.half, CX, 150, kBoardInk);
}

inline void board(uint16_t* fb, const Now& t, Backdrop& still) {
  constexpr int kTracks = 20;
  constexpr uint16_t bg = rgb(7, 38, 28), k = kBoardInk, copper = rgb(20, 82, 60);
  std::string key = "board " + t.time + t.date + t.half;
  for (int i = 0; i < t.timers; i++)
    key += print(" %u/%u", static_cast<unsigned>(t.timer[i].left_s), static_cast<unsigned>(t.timer[i].total_s));
  still.put(fb, key, [&] {
    fill(fb, bg);
    for (int i = 0; i < kTracks; i++) Track(i).paint(fb, 0, copper);
    if (still.keeps()) chip(fb, t);
  });
  const bool rests = t.doing == Doing::kNothing;
  for (int i = 0; i < 60; i++) {
    const float x = CX + sinf(i * kTurn / 60) * 111, y = CY - cosf(i * kTurn / 60) * 111;
    disc(fb, x, y, i % 5 ? 2.6f : 4, !rests ? mix(bg, k, 0.45f) : i <= t.second ? k : rgb(43, 95, 73));
    if (i % 5 == 0) disc(fb, x, y, 1.4f, bg);
  }
  if (rests) {
    Track(t.second / 3 % kTracks).pulse(fb, t.part * 1.5f, k);
  } else {
    for (int i = 0; i < kTracks; i++) {
      const Track track(i);
      if (t.doing == Doing::kThinks) {
        track.pulse(fb, phase(t.ms + static_cast<uint32_t>(chance(i, 3) * 2100), 2100) * 3, k);
      } else if (const float v = level(t, i * 7 % 5); v > 0.03f) {
        track.paint(fb, track.length() * (1 - v), k);
      }
    }
  }
  // They come out from under it. Not its corners, where there are lights of the rim.
  if (still.keeps()) still.again(fb, 28, 67, 212, 173);
  else chip(fb, t);
}

// ===== the oscilloscope =====

inline void scope(uint16_t* fb, const Now& t, Backdrop& still) {
  constexpr uint16_t bg = rgb(2, 13, 7), k = rgb(77, 255, 136);
  const uint16_t dim = mix(bg, k, 0.12f), axis = mix(bg, k, 0.3f), soft = mix(bg, k, 0.65f);
  still.put(fb, "scope " + t.time, [&] {
    fill(fb, bg);
    for (int i = 1; i < 10; i++) {
      rect(fb, i * 24, 0, 1, H, i == 5 ? axis : dim);
      rect(fb, 0, i * 24, W, 1, i == 5 ? axis : dim);
    }
    for (int i = 1; i < 50; i++) rect(fb, i * 4.8f, 118, 1, 5, axis);
    // Each digit is one line without lifting the beam, on a grid of 10 x 20.
    struct Point { uint8_t x, y; };
    struct Stroke { uint8_t n; Point p[7]; };
    static constexpr Stroke kDigit[10] = {
        {5, {{0, 0}, {10, 0}, {10, 20}, {0, 20}, {0, 0}}},
        {3, {{2, 4}, {6, 0}, {6, 20}}},
        {6, {{0, 0}, {10, 0}, {10, 10}, {0, 10}, {0, 20}, {10, 20}}},
        {7, {{0, 0}, {10, 0}, {10, 10}, {3, 10}, {10, 10}, {10, 20}, {0, 20}}},
        {5, {{0, 0}, {0, 10}, {10, 10}, {10, 0}, {10, 20}}},
        {6, {{10, 0}, {0, 0}, {0, 10}, {10, 10}, {10, 20}, {0, 20}}},
        {6, {{10, 0}, {0, 0}, {0, 20}, {10, 20}, {10, 10}, {0, 10}}},
        {3, {{0, 0}, {10, 0}, {4, 20}}},
        {7, {{0, 10}, {0, 0}, {10, 0}, {10, 20}, {0, 20}, {0, 10}, {10, 10}}},
        {6, {{10, 10}, {0, 10}, {0, 0}, {10, 0}, {10, 20}, {0, 20}}},
    };
    float x = CX - (t.time.size() == 5 ? 95 : 72);
    for (const char ch : t.time) {
      if (ch == ':') {
        disc(fb, x + 6, 72, 2.6f, k);
        disc(fb, x + 6, 94, 2.6f, k);
        x += 20;
      } else if (ch >= '0' && ch <= '9') {
        const Stroke& s = kDigit[ch - '0'];
        for (int i = 1; i < s.n; i++)
          beam(fb, x + s.p[i - 1].x * 3.3f, 53 + s.p[i - 1].y * 2.9f, x + s.p[i].x * 3.3f, 53 + s.p[i].y * 2.9f, 2.6f, k);
        x += 46;
      }
    }
  });
  std::string foot = "1 s/div";
  if (t.doing == Doing::kHears) {
    // The voice of now is in the middle, and goes away to both sides.
    signal(fb, 0, W, 1.4f, k, [&](int i) {
      if (i % 2) return 162.f;
      return 162 + 34 * level(t, abs(i - CX) / 4) * (i / 2 % 2 ? 1 : -1);
    });
    foot = "CH1 micrófono";
  } else if (t.doing == Doing::kThinks) {
    const float f = 9 + 4 * sinf(phase(t.ms, 5600) * kTurn), go = phase(t.ms, 1000) * kTurn;
    signal(fb, 0, W, 2, k, [&](int i) { return 162 + 20 * sinf((i - CX) / f + go) * sinf(i * kTurn / 2 / W); });
    foot = "pensando...";
  } else if (t.timers) {
    const int top = t.timers > 1 ? 140 : 160;
    for (int j = 0; j < t.timers; j++) {
      const int y = top + j * 23, end = 52 + static_cast<int>(100 * part_left(t.timer[j]));
      rect(fb, 52, y, 100, 1, mix(bg, k, 0.2f));
      signal(fb, 52, end, 1.6f, k, [&](int i) { return y + ((i + t.ms / 60) / 8 % 2 ? -4.f : 4.f); });
      text(fb, facetext::kMonoTiny, print("T%d", j + 1), 36, y, mix(bg, k, 0.7f));
      text(fb, facetext::kMono, left(t.timer[j].left_s), 180, y, k);
    }
  } else {
    // A beat for each second. What the beam drew fades until it comes by again.
    const auto beat = [](int i) {
      const auto bump = [](float u, float narrow) { return expf(-u * u * narrow); };
      const float u = (i - 120) / 12.f;
      return 166 + 6 * bump(u + 3, 1) - 34 * bump(u, 2.4f) + 13 * bump(u - 1.5f, 3) + 7 * bump(u - 4.6f, 0.6f);
    };
    const int head = std::clamp(static_cast<int>(t.part * W), 0, W);
    signal(fb, 0, W, 2, k, beat, [head](int x) {
      const float left = 1 - static_cast<float>(x < head ? head - x : head - x + W) / W;
      return left * (2 - left);   // slowly at first
    });
    disc(fb, head, beat(head), 4, 0xFFFF);
  }
  const bool rests = t.doing == Doing::kNothing;
  const std::string date = t.half.empty() ? t.date : t.date + " " + t.half;
  if (rests && t.timers > 1) return text(fb, facetext::kMono, date, CX, 211, k);
  text(fb, facetext::kMono, rests ? date : below(t, date), CX, 205, k);
  text(fb, facetext::kMonoTiny, foot, CX, 222, soft);
}

// ===== the terminal =====

inline void terminal(uint16_t* fb, const Now& t) {
  constexpr uint16_t bg = rgb(5, 7, 6), k = rgb(77, 255, 136);
  const uint16_t soft = mix(bg, k, 0.55f), off = mix(bg, k, 0.12f), ghost = mix(bg, k, 0.07f);
  const bool blink = t.part < 0.5f, rests = t.doing == Doing::kNothing;
  fill(fb, bg);
  text(fb, facetext::kMonoTiny,
       std::string("buddy@hacklab:~$ ") + (t.doing == Doing::kHears ? "rec" : t.doing == Doing::kThinks ? "pensar" : t.timers ? "timer" : "date"),
       CX, 42, soft);
  // Five by seven, a row in each byte.
  static constexpr uint8_t kDots[10][7] = {
      {14, 17, 19, 21, 25, 17, 14}, {4, 12, 4, 4, 4, 4, 14},   {14, 17, 1, 2, 4, 8, 31},  {31, 2, 4, 2, 1, 17, 14},
      {2, 6, 10, 18, 31, 2, 2},     {31, 16, 30, 1, 1, 17, 14}, {6, 8, 16, 30, 17, 17, 14}, {31, 1, 2, 4, 8, 8, 8},
      {14, 17, 17, 14, 17, 17, 14}, {14, 17, 17, 15, 1, 2, 12}};
  const int digits = static_cast<int>(t.time.size()) - 1;
  int x = CX - (digits * 36 + 3) / 2;
  for (const char ch : t.time) {
    if (ch == ':') {
      if (blink) rect(fb, x - 3, 84, 5, 5, k), rect(fb, x - 3, 102, 5, 5, k);
      x += 8;
    } else if (ch >= '0' && ch <= '9') {
      for (int row = 0; row < 7; row++)
        for (int col = 0; col < 5; col++)
          rect(fb, x + col * 6, 73 + row * 6, 5, 5, kDots[ch - '0'][row] >> (4 - col) & 1 ? k : ghost);
      x += 36;
    }
  }
  text(fb, facetext::kMono, rests ? t.date + print(" %02ds", t.second) + (t.half.empty() ? "" : " " + t.half) : below(t, t.date), CX, 135, k);
  if (t.doing == Doing::kHears) {
    for (int i = 0; i < 19; i++) {
      const int from = abs(i - 9), lit = static_cast<int>(clampf(level(t, from) * (1 - from / 13.f), 0.f, 1.f) * 7);
      for (int j = 0; j < 8; j++) rect(fb, 54 + i * 7, 196 - j * 6, 5, 4, j <= lit ? k : off);
    }
  } else if (t.doing == Doing::kThinks) {
    std::string dots(t.ms / 350 % 4, '.');
    dots.resize(3, ' ');
    text(fb, facetext::kMono, std::string(1, "|/-\\"[t.ms / 120 % 4]) + " pensando" + dots, CX, 166, k);
    rect(fb, 60, 184, 120, 6, off);
    rect(fb, 60 + phase(t.ms, 1600) * 92, 184, 28, 6, k);
  } else if (t.timers) {
    for (int i = 0; i < t.timers; i++) {
      const int y = 158 + i * 17;
      text(fb, facetext::kMonoTiny, print("t%d", i + 1), 50, y, soft, Side::kLeft);
      for (int j = 0; j < 12; j++) rect(fb, 72 + j * 6, y - 5, 5, 9, j < part_left(t.timer[i]) * 12 ? k : off);
      text(fb, facetext::kMonoTiny, left(t.timer[i].left_s), 190, y, k, Side::kRight);
    }
  } else {
    const unsigned minutes = static_cast<unsigned>(t.up_s / 60);
    const std::string facts[3][2] = {
        {"wifi", t.rssi ? print("%d dBm", t.rssi) : "sin red"},
        {"ram", print("%d KB", t.free_kb)},
        {"up", minutes < 1440 ? print("%uh %02um", minutes / 60, minutes % 60) : print("%ud %02uh", minutes / 1440, minutes / 60 % 24)}};
    for (int i = 0; i < 3; i++) {
      text(fb, facetext::kMonoTiny, facts[i][0], 58, 158 + i * 17, soft, Side::kLeft);
      text(fb, facetext::kMonoTiny, facts[i][1], 182, 158 + i * 17, k, Side::kRight);
    }
  }
  text(fb, facetext::kMono, "$", 108, 213, soft);
  if (blink) rect(fb, 116, 206, 8, 14, k);
}

// ===== seven segments =====

// One digit, leaning a little. Anything else is dark.
inline void segments(uint16_t* fb, char ch, float x, float y, float w, float h, float thick, uint16_t on, uint16_t off) {
  static constexpr uint8_t kLit[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};
  const int lit = ch >= '0' && ch <= '9' ? kLit[ch - '0'] : 0;
  constexpr float g = 1.3f;   // half the gap between two
  const float mid = h / 2, half = thick / 2;
  const float at[7][4] = {{g, 0, w - g, 0}, {w, g, w, mid - g}, {w, mid + g, w, h - g}, {g, h, w - g, h},
                          {0, mid + g, 0, h - g}, {0, g, 0, mid - g}, {g, mid, w - g, mid}};
  for (int i = 0; i < 7; i++) {
    const uint16_t c = lit >> i & 1 ? on : off;
    const float x0 = at[i][0], y0 = at[i][1], x1 = at[i][2], y1 = at[i][3];
    const bool upright = x0 == x1;
    const float top = y + y0 - (upright ? 0 : half), end = y + y1 + (upright ? 0 : half);
    for (int row = static_cast<int>(floorf(top)); row < end; row++) {
      const float v = row + 0.5f - y, lean = x + (mid - v) * 0.06f;
      if (upright) {   // pointed at both ends
        const float wide = lesser(half, lesser(v - y0, y1 - v) + 0.5f);
        run(fb, row, lean + x0 - wide, lean + x0 + wide, c);
      } else {
        const float in = fabsf(v - y0);
        run(fb, row, lean + x0 + in, lean + x1 - in, c, clampf(half + 0.5f - in, 0.f, 1.f));
      }
    }
  }
}
// Two and two, with their colon apart.
inline void four_segments(uint16_t* fb, const std::string& s, const float (&x)[4], float y, float w, float h, float thick, uint16_t on, uint16_t off) {
  const std::string five = std::string(5 - std::min<size_t>(s.size(), 5), ' ') + s;
  for (int i = 0; i < 4; i++) segments(fb, five[i < 2 ? i : i + 1], x[i], y, w, h, thick, on, off);
}

inline void segment_clock(uint16_t* fb, const Now& t) {
  constexpr uint16_t bg = rgb(12, 4, 4), k = rgb(255, 59, 47);
  const uint16_t off = mix(bg, k, 0.09f);
  const bool rests = t.doing == Doing::kNothing;
  fill(fb, bg);
  const float loud = level(t, 0);
  const int head = static_cast<int>(t.ms / 20 % 60);
  for (int i = 0; i < 60; i++) {
    const float lit = t.doing == Doing::kHears ? (abs(i - 30) < loud * 30 ? 1.f : 0.15f)
                      : t.doing == Doing::kThinks ? greater(0.15f, 1 - (head - i + 60) % 60 / 22.f)
                                                  : i <= t.second ? 1.f : 0.17f;
    const float x = CX + sinf(i * kTurn / 60) * 109, y = CY - cosf(i * kTurn / 60) * 109;
    if (rests && i == t.second) disc(fb, x, y, 7, mix(bg, k, 0.3f));
    disc(fb, x, y, i % 5 ? 2.6f : 4, mix(bg, k, lit));
  }
  // Higher with a timer: it needs its name and its bar.
  const float up = t.timers ? 12 : 0;
  four_segments(fb, t.time, {30, 72, 130, 172}, 82 - up, 32, 68, 8, k, off);
  const uint16_t colon = t.part < 0.5f ? k : off;
  disc(fb, 118, 104 - up, 4.5f, colon);
  disc(fb, 116, 130 - up, 4.5f, colon);
  if (t.timers) {
    // Three seconds each: together they would be too small to read.
    const int which = static_cast<int>(t.ms / 3000 % t.timers);
    const Now::Timer& timer = t.timer[which];
    text(fb, facetext::kMonoTiny, print(in_hours(timer.left_s) ? "TIMER %d, HORAS" : "TIMER %d", which + 1), CX, 155, mix(bg, k, 0.85f));
    const uint32_t s = timer.left_s;
    four_segments(fb, in_hours(s) ? left(s / 60) : left(s), {79, 99, 126, 146}, 167, 14, 26, 4, k, off);
    disc(fb, 119.5f, 175, 1.8f, k);
    disc(fb, 118.5f, 186, 1.8f, k);
    for (int i = 0; i < 12; i++) rect(fb, 78 + i * 7, 202, 5, 5, i < part_left(timer) * 12 ? k : off);
  } else {
    segments(fb, static_cast<char>('0' + t.second / 10 % 10), 101, 172, 14, 26, 4, k, off);
    segments(fb, static_cast<char>('0' + t.second % 10), 123, 172, 14, 26, 4, k, off);
  }
  text(fb, facetext::kMono, t.half.empty() ? t.date : t.date + " " + t.half, CX, t.timers ? 48 : 58, mix(bg, k, 0.85f));
}

// ===== binary =====

inline void binary(uint16_t* fb, const Now& t) {
  constexpr uint16_t bg = rgb(4, 10, 6), k = rgb(77, 255, 136);
  const uint16_t off = mix(bg, k, 0.13f), halo = mix(bg, k, 0.22f);
  fill(fb, bg);
  const size_t colon = std::min(t.time.find(':'), t.time.size());
  const std::string hour = t.time.substr(0, colon);
  const int digit[6] = {hour.size() > 1 ? hour[0] - '0' : 0, hour.empty() ? 0 : hour.back() - '0',
                        t.minute / 10, t.minute % 10, t.second / 10, t.second % 10};
  static constexpr uint8_t kMost[6] = {2, 9, 5, 9, 5, 9};
  const bool rests = t.doing == Doing::kNothing, hears = t.doing == Doing::kHears;
  const float head = phase(t.ms, 1300) * 16;   // around the edge, which has 16 lights
  for (int i = 0; i < 6; i++) {
    const float x = 48 + i * 27 + i / 2 * 9, v = level(t, abs(2 * i - 5) / 2);
    for (int bit = 0; bit < 4; bit++) {
      if (rests && 1 << bit > kMost[i]) continue;   // it never lights
      const float y = 134 - bit * 26;
      float lit = digit[i] >> bit & 1;
      if (hears) {
        lit = v > (bit + 0.4f) / 4;
      } else if (!rests) {
        // Clockwise from the top left one. The ones inside stay dark.
        const int at = bit == 3 ? i : i == 5 ? 8 - bit : bit == 0 ? 13 - i : i == 0 ? 12 + bit : -1;
        const float behind = head - at + (at > head ? 16 : 0);
        lit = at < 0 ? 0 : greater(0, 1 - behind / 6);
      }
      if (lit > 0.5f) disc(fb, x, y, 12.5f, halo);
      disc(fb, x, y, 8.5f, lit > 0 ? mix(bg, k, greater(lit, 0.13f)) : off);
    }
  }
  if (rests)
    for (int bit = 0; bit < 4; bit++)
      text(fb, facetext::kMonoTiny, print("%d", 1 << bit), 26, 135 - bit * 26, mix(bg, k, 0.5f));
  text(fb, facetext::kMonoHour, t.time, CX, 174, rgb(239, 251, 242));
  if (!rests) text(fb, facetext::kMono, hears ? "escuchando" : "pensando", CX, 206, k);
  else if (t.timers) little_clocks(fb, t, 205, 148, bg, k);
  else text(fb, facetext::kMono, t.half.empty() ? t.date : t.date + " " + t.half, CX, 206, k);
}

// ===== the gauge =====

inline void gauge(uint16_t* fb, const Now& t) {
  constexpr uint16_t bg = rgb(8, 10, 6), k = rgb(198, 255, 74);
  const bool hears = t.doing == Doing::kHears, thinks = t.doing == Doing::kThinks;
  const float second = (t.second + t.part) / 60, sweep = thinks ? phase(t.ms, 900) : second;
  fill(fb, bg);
  for (int i = 0; i < 120; i++) {
    const float x = sinf(i * kTurn / 120), y = -cosf(i * kTurn / 120);
    const float v = hears ? level(t, std::min(i, 120 - i) / 4) : 0;
    float behind = sweep - i / 120.f;
    if (behind < 0) behind += 1;
    const float in = 117 - (hears ? 4 + 30 * v : i % 10 == 0 ? 11 : i % 2 ? 4 : 7);
    const float bright = hears ? 0.35f + 0.65f * v : 0.22f + 0.78f * greater(0, 1 - behind * (thinks ? 2.5f : 5));
    stroke(fb, CX + x * 117, CY + y * 117, CX + x * in, CY + y * in, 1.6f, mix(bg, k, bright));
  }
  // What each ring counts, where it begins.
  const auto name = [&](int r, const std::string& letter) {
    rect(fb, CX - 6, CY - r - 5, 12, 10, bg);
    text(fb, facetext::kMonoTiny, letter, CX, CY - r, k);
  };
  if (!hears) {
    if (t.timers) {
      for (int j = 0; j < t.timers; j++) {
        arc(fb, 97 - j * 10, 6, part_left(t.timer[j]), mix(bg, k, kShade[j]), mix(bg, k, 0.1f));
        name(97 - j * 10, print("%d", j + 1));
      }
    } else {
      arc(fb, 97, 6, (t.minute + second) / 60, k, mix(bg, k, 0.13f));
      arc(fb, 86, 6, (t.hour % 12 + t.minute / 60.f) / 12, k, mix(bg, k, 0.13f));
      name(97, "M");
      name(86, "H");
    }
    const float x = sinf(sweep * kTurn), y = -cosf(sweep * kTurn);
    stroke(fb, CX + x * 103, CY + y * 103, CX + x * 118, CY + y * 118, 3, 0xFFFF);
  }
  text(fb, t.timers > 1 ? facetext::kMonoHour : facetext::kMonoTime, t.time, CX, 116, rgb(244, 248, 234));
  text(fb, facetext::kMono, below(t, t.date), CX, 150, k);
  text(fb, facetext::kMono, t.half.empty() ? print("%02d s", t.second) : print("%02d s ", t.second) + t.half, CX, 82, mix(bg, k, 0.7f));
  text(fb, facetext::kMonoTiny, hears ? "mic" : thinks ? "pensando" : t.rssi ? print("%d dBm", t.rssi) : "sin red", CX, 168, mix(bg, k, 0.6f));
}

// How long until the next frame. Three of them only change twice a second at rest, at the
// second and at its half. `ms`: of this second.
inline int frame_ms(Style style, Doing doing, int ms) {
  if (doing != Doing::kNothing) return 40;
  switch (style) {
    case Style::kBoard:
    case Style::kScope: return 50;
    case Style::kGauge: return 100;
    default: return 500 - ms % 500;
  }
}

inline void paint(uint16_t* fb, Style style, const Now& t, Backdrop& still) {
  switch (style) {
    case Style::kBoard: return board(fb, t, still);
    case Style::kScope: return scope(fb, t, still);
    case Style::kTerminal: return terminal(fb, t);
    case Style::kSegments: return segment_clock(fb, t);
    case Style::kBinary: return binary(fb, t);
    case Style::kGauge: return gauge(fb, t);
  }
}

}  // namespace labclock
}  // namespace buddy
