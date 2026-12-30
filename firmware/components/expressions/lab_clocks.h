#pragma once
// The clocks of clock.style that draw their own screen: a circuit board, an oscilloscope, a
// terminal, seven segments, binary, a gauge, an island of hexagons, and the three of table_clocks.h. Each one also shows
// that the buddy listens or thinks, and the countdowns, without losing the hour. www/clocks.js draws the same while
// nothing happens: change both.
//
// Free of ESP dependencies: host_test/test_lab_clocks.cpp. Everything is drawn again in
// every frame, and Tiles tells which pieces are different and have to go to the panel.
#include "face_text.h"
#include "mono_font.h"
#include "slab_font.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace buddy {
namespace labclock {

enum class Style { kBoard, kScope, kTerminal, kSegments, kBinary, kGauge, kIsland, kCounty, kMosaic, kOutbreak };
constexpr int kStyles = 10;

// A word of clock.style. False for the ones that are not drawn here.
inline bool style_of(const std::string& name, Style* out) {
  static constexpr const char* kNames[kStyles] = {"board", "scope", "terminal", "segments", "binary", "gauge",
                                                  "island", "county", "mosaic", "outbreak"};
  for (int i = 0; i < kStyles; i++)
    if (name == kNames[i]) return *out = static_cast<Style>(i), true;
  return false;
}

// The ones that have their own way to change the minute, instead of the glitch.
constexpr bool changes_by_itself(Style style) { return style >= Style::kIsland; }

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
  std::string was;    // the time before that one, and how far the change is
  float turn = 1;     // 0..1, for the ones of changes_by_itself()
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
inline uint16_t mix(uint16_t under, uint16_t k, float a) { return a <= 0 ? under : blend565(under, k, lesser(a, 1)); }

inline void fill(uint16_t* fb, uint16_t c) { std::fill(fb, fb + W * H, to_store(c)); }

// Part of a row, with soft ends.
inline void run(uint16_t* fb, int y, float x0, float x1, uint16_t c, float cover = 1) {
  x0 = clampf(x0, 0, W), x1 = clampf(x1, 0, W);
  if (y < 0 || y >= H || x1 <= x0 || cover <= 0) return;
  const uint16_t stored = to_store(c);
  if (const int from = static_cast<int>(x0), to = static_cast<int>(x1); cover > 0.99f && from == x0 && to == x1) {
    std::fill(fb + y * W + from, fb + y * W + to, stored);
    return;
  }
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
  const uint16_t stored = to_store(c);
  each_pixel(cx - r - 1, cy - r - 1, cx + r + 1, cy + r + 1, [&](int x, int y) {
    const float dx = x + 0.5f - cx, dy = y + 0.5f - cy, d2 = dx * dx + dy * dy;
    if (d2 <= in2 && a >= 1) fb[y * W + x] = stored;
    else if (d2 < far2) blend_at(fb, x, y, c, d2 <= in2 ? a : a * (r + 0.5f - sqrtf(d2)));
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

// ===== what they share =====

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

// What only changes with the hour, kept from one frame to the next. Three of the clocks are
// mostly that, and move many times a second: drawing it again was half of a core.
class Backdrop {
 public:
  // Room for a whole frame, or null to draw everything every time.
  void use(uint16_t* pixels) { pixels_ = pixels, key_.clear(); }

  bool keeps() const { return pixels_; }

  // Leaves in `fb` what `draw()` draws. `key` says what that depends on. True if it had to
  // be drawn.
  template <typename F>
  bool put(uint16_t* fb, const std::string& key, F&& draw) {
    if (pixels_ && key == key_) {
      std::copy(pixels_, pixels_ + W * H, fb);
      return false;
    }
    draw();
    if (!pixels_) return true;
    std::copy(fb, fb + W * H, pixels_);
    key_ = key;
    return true;
  }
  // To add a piece to what is kept, which costs less than all of it again.
  uint16_t* pixels() { return pixels_; }
  void forget() { key_.clear(); }
  uint32_t has = 0, more = 0;   // the pieces it has, for whoever adds them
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

// ===== the island =====

// A closed outline without dents. Between its edges a row is written at once.
template <int N>
void convex(uint16_t* fb, const float (&p)[N][2], uint16_t c) {
  float area = 0, top = H, end = 0, left = W, right = 0;
  for (int i = 0; i < N; i++) {
    const float* a = p[i];
    const float* b = p[(i + 1) % N];
    area += a[0] * b[1] - b[0] * a[1];
    top = lesser(top, a[1]), end = greater(end, a[1]), left = lesser(left, a[0]), right = greater(right, a[0]);
  }
  float ex[N], ey[N], at[N];   // how far inside of each edge: ex * x + ey * y + at
  for (int i = 0; i < N; i++) {
    const float* a = p[i];
    const float* b = p[(i + 1) % N];
    const float dx = b[0] - a[0], dy = b[1] - a[1], per = copysignf(1, area) / greater(sqrtf(dx * dx + dy * dy), 0.001f);
    ex[i] = -dy * per, ey[i] = dx * per, at[i] = -(ex[i] * a[0] + ey[i] * a[1]);
  }
  const uint16_t stored = to_store(c);
  each_pixel(0, top - 1, 0, end + 1, [&](int, int y) {
    float x0 = left - 1, x1 = right + 1, in0 = x0, in1 = x1;   // touched, and whole
    for (int i = 0; i < N; i++) {
      const float row = ey[i] * (y + 0.5f) + at[i];
      if (fabsf(ex[i]) < 0.001f) {
        if (row <= -0.5f) return;
        if (row < 0.5f) in1 = in0;
        continue;
      }
      const float touch = (-0.5f - row) / ex[i], whole = (0.5f - row) / ex[i];
      if (ex[i] > 0) x0 = greater(x0, touch), in0 = greater(in0, whole);
      else x1 = lesser(x1, touch), in1 = lesser(in1, whole);
    }
    const int from = static_cast<int>(clampf(x0 - 0.5f, 0, W)), to = static_cast<int>(clampf(x1 + 0.5f, 0, W));
    for (int x = from; x < to; x++) {
      if (x + 0.5f >= in0 && x + 0.5f <= in1) {
        fb[y * W + x] = stored;
        continue;
      }
      float d = 0.5f;
      for (int i = 0; i < N; i++) d = lesser(d, ex[i] * (x + 0.5f) + ey[i] * (y + 0.5f) + at[i]);
      blend_at(fb, x, y, c, d + 0.5f);
    }
  });
}

constexpr int kHexes = 10;   // three, four and three
struct HexAt { float x, y; };
constexpr HexAt hex_at(int i) {
  return i < 3 ? HexAt{70.f + i * 50, 76.65f} : i < 7 ? HexAt{45.f + (i - 3) * 50, 120} : HexAt{70.f + (i - 7) * 50, 163.35f};
}
inline void hexagon(uint16_t* fb, float x, float y, float r, uint16_t c) {
  const float w = r * 0.8660254f, h = r / 2;
  convex(fb, {{x, y - r}, {x + w, y - h}, {x + w, y + h}, {x, y + r}, {x - w, y + h}, {x - w, y - h}}, c);
}

enum class Land : uint8_t { kWood, kSheep, kWheat, kBrick, kRock, kSand };
constexpr Land kLands[kHexes] = {Land::kWood, Land::kSheep, Land::kWheat, Land::kBrick, Land::kRock,
                                 Land::kWheat, Land::kWood, Land::kSheep, Land::kBrick, Land::kRock};

// What grows on a hexagon, or what is taken from it.
inline void land(uint16_t* fb, Land what, float x, float y) {
  constexpr uint16_t trunk = rgb(91, 53, 23);
  switch (what) {
    case Land::kWood:
      for (const auto& [a, b, s] : {std::array{-11.f, 2.f, 1.f}, {10, 1, 1}, {0, -6, 1}, {-3, 11, 1.1f}, {12, 12, 0.8f}, {-14, 12, 0.7f}}) {
        const float cx = x + a, tip = y + b - 9 * s, foot = y + b + 4 * s;
        rect(fb, cx - 1.2f, foot, 2.4f, 4 * s, trunk);
        convex(fb, {{cx, tip}, {cx + 6.5f * s, foot}, {cx - 6.5f * s, foot}}, rgb(15, 81, 40));
        convex(fb, {{cx, tip}, {cx + 1, foot}, {cx - 6.5f * s, foot}}, rgb(54, 163, 90));
      }
      break;
    case Land::kSheep:
      for (const auto& [a, b] : {std::array{-8.f, -7.f}, {9, 0}, {-7, 11}}) {
        const float cx = x + a, cy = y + b;
        for (const float leg : {-4.f, 2.5f}) rect(fb, cx + leg, cy + 3, 1.8f, 5, rgb(51, 38, 28));
        for (const auto& [p, q] : {std::array{-4.f, 0.f}, {0, -2}, {4, 0}, {0, 2}}) disc(fb, cx + p, cy + q, 4, 0xFFFF);
        disc(fb, cx + 7.5f, cy - 1.5f, 2.7f, rgb(51, 38, 28));
      }
      break;
    case Land::kWheat:
      for (int j = 0; j < 3; j++)
        for (int i = 0; i < 5; i++) {
          const float a = x - 15 + i * 7 + j % 2 * 2, b = y - 7 + j * 10;
          stroke(fb, a, b + 6, a, b - 4, 1.5f, rgb(168, 106, 10));
          for (int k = 0; k < 3; k++) {
            const float at = b - 1 - k * 2.4f;
            stroke(fb, a, at, a - 2.6f, at - 3, 1.6f, rgb(255, 240, 168));
            stroke(fb, a, at, a + 2.6f, at - 3, 1.6f, rgb(168, 106, 10));
          }
        }
      break;
    case Land::kBrick:
      for (int j = 0; j < 4; j++)
        for (int i = 0; i < 3; i++) {
          const float a = x - 19 + i * 12 + j % 2 * 5, b = y - 13 + j * 7;
          rect(fb, a, b, 11, 6.4f, rgb(141, 55, 18));
          rect(fb, a, b, 11, 4.4f, rgb(244, 160, 108));
        }
      break;
    case Land::kRock:
      for (const auto& [a, b, s] : {std::array{9.f, -2.f, 0.85f}, {-8, 0, 1}, {5, 13, 0.9f}}) {
        const float cx = x + a, cy = y + b, tip = cy - 15 * s, foot = cy + 6 * s;
        convex(fb, {{cx, tip}, {cx + 13 * s, foot}, {cx - 12 * s, foot}}, rgb(82, 94, 105));
        convex(fb, {{cx, tip}, {cx + s, foot}, {cx - 12 * s, foot}}, rgb(188, 199, 208));
        convex(fb, {{cx, tip}, {cx + 4 * s, cy - 8.5f * s}, {cx, cy - 6 * s}, {cx - 4 * s, cy - 8 * s}}, 0xFFFF);
      }
      break;
    case Land::kSand: {   // and who stands on it
      for (int i = 0; i < 3; i++) {
        const float a = x - 15 + i * 10, up = i % 2 ? 0 : 3;
        stroke(fb, a, y + 11 + up, a + 10, y + 14 - up, 2, rgb(180, 143, 71));
      }
      constexpr uint16_t dark = rgb(44, 47, 56);
      convex(fb, {{x - 4, y - 6}, {x + 4, y - 6}, {x + 9, y + 13}, {x - 9, y + 13}}, dark);
      convex(fb, {{x - 4, y - 6}, {x - 1, y - 6}, {x - 3, y + 13}, {x - 9, y + 13}}, rgb(90, 96, 112));
      disc(fb, x, y - 10, 6.5f, dark);
      disc(fb, x - 2, y - 12, 2.2f, rgb(107, 114, 132));
      break;
    }
  }
}

// A disc as wide as `s` of itself: one that is being turned over.
inline void coin(uint16_t* fb, float cx, float cy, float r, float s, uint16_t c, float a = 1) {
  if (s >= 1) return disc(fb, cx, cy, r, c, a);   // asks for a root only at its edge
  const float per = 1 / s;
  each_pixel(cx - r * s - 1, cy - r - 1, cx + r * s + 1, cy + r + 1, [&](int x, int y) {
    const float dx = (x + 0.5f - cx) * per, dy = y + 0.5f - cy, d = r - sqrtf(dx * dx + dy * dy);
    // Next to its sides a pixel is `per` of them.
    blend_at(fb, x, y, c, a * clampf(d * (fabsf(dx) > fabsf(dy) ? s : 1) + 0.5f, 0.f, 1.f));
  });
}

constexpr uint16_t kPaper = rgb(255, 243, 212), kInk = rgb(43, 26, 13);

// A digit, with a dot for each of the ways two dice add up to it.
inline void number_coin(uint16_t* fb, float cx, float cy, char ch, float s) {
  static constexpr uint8_t kWays[10] = {0, 0, 1, 2, 3, 4, 5, 0, 5, 4};   // of 7 there are six, and no coin has it
  const facetext::Glyph* g = facetext::glyph(facetext::kSlabDigits, static_cast<unsigned char>(ch));
  if (!g) return;
  s = clampf(s, 0.06f, 1.f);
  const int ways = kWays[ch - '0'];
  const uint16_t ink = ways == 5 ? rgb(196, 35, 26) : kInk;
  coin(fb, cx + 1, cy + 3, 21, s, rgb(30, 20, 10), 0.4f);
  coin(fb, cx, cy, 21, s, rgb(211, 178, 122));
  coin(fb, cx, cy, 19.4f, s, kPaper);
  const float left = cx + (g->dx - g->advance / 2.f) * s;
  const int top = static_cast<int>(cy) + facetext::kSlabDigits.cap / 2 + g->dy - (ways ? 3 : 0);
  for (int x = static_cast<int>(left); x < left + g->w * s; x++) {
    const int col = static_cast<int>((x + 0.5f - left) / s);
    if (col < 0 || col >= g->w) continue;
    for (int row = 0; row < g->h; row++) {
      const int i = row * g->w + col;
      const uint8_t two = facetext::kSlabDigits.alpha[g->at + i / 2];
      blend_at(fb, x, top + row, ink, (i % 2 ? two & 15 : two >> 4) / 15.f);
    }
  }
  for (int i = 0; i < ways; i++) coin(fb, cx + (i - (ways - 1) / 2.f) * 4.6f * s, cy + 14.2f, 1.6f, s, ink);
}

// The sides of the hexagons that look at the sea, clockwise from the top.
struct Coast {
  static constexpr int kMax = 22;
  struct Side { float x0, y0, x1, y1, turn; } side[kMax];   // `turn`: where it is, 0..1
  int n = 0;
  Coast() {
    constexpr float r = 28.9f, w = 25, h = r / 2;
    constexpr HexAt corner[6] = {{0, -r}, {w, -h}, {w, h}, {0, r}, {-w, h}, {-w, -h}};
    for (int i = 0; i < kHexes; i++)
      for (int j = 0; j < 6; j++) {
        const HexAt at = hex_at(i), a = corner[j], b = corner[(j + 1) % 6];
        const float mx = at.x + (a.x + b.x) / 2, my = at.y + (a.y + b.y) / 2;
        int next_to = 0;
        for (int o = 0; o < kHexes; o++) {
          const float dx = hex_at(o).x - mx, dy = hex_at(o).y - my;
          next_to += dx * dx + dy * dy < r * r;
        }
        if (next_to > 1 || n == kMax) continue;
        const float turn = atan2f(mx - CX, CY - my) / kTurn;
        side[n++] = {at.x + a.x, at.y + a.y, at.x + b.x, at.y + b.y, turn < 0 ? turn + 1 : turn};
      }
    std::sort(side, side + n, [](const Side& a, const Side& b) { return a.turn < b.turn; });
  }
};

// The sea grows from the rim with the voice: the one of now is at the bottom, and it goes
// up by both sides. Between the island and the rim, and one half is the mirror of the other.
inline void surf(uint16_t* fb, const Now& t) {
  constexpr int kSteps = 60;
  constexpr uint16_t deep = rgb(10, 95, 142);
  float edge[kSteps + 2], low = W, high = 0;
  for (int i = 0; i < kSteps + 2; i++) {
    const float ago = i / 4.f, u = ago - static_cast<int>(ago);
    const float v = level(t, static_cast<int>(ago)) * (1 - u) + level(t, static_cast<int>(ago) + 1) * u;
    const float ripple = 1.2f * sinf(i * 1.1f + phase(t.ms, 900) * kTurn);
    // The corners of the island are close at a quarter of the way.
    const float room = clampf((8 - fabsf(i - kSteps / 2.f)) / 3, 0.f, 1.f);
    edge[i] = greater(115.5f + ripple - 14.5f * v, 101 + 6 * room);
    low = lesser(low, edge[i]), high = greater(high, edge[i]);
  }
  constexpr float kTo = 120.5f;
  const float from = low - 0.6f, all2 = (high + 5.1f) * (high + 5.1f);
  const uint16_t solid = to_store(deep);
  for (int y = 0; y < H; y++) {
    const float dy = y + 0.5f - CY, hole2 = from * from - dy * dy;
    for (int i = hole2 > 0 ? static_cast<int>(sqrtf(hole2)) : 0; i < W / 2; i++) {
      const float dx = i + 0.5f, d2 = dx * dx + dy * dy;
      if (d2 > kTo * kTo) break;
      if (d2 >= all2) {
        fb[y * W + CX + i] = fb[y * W + CX - 1 - i] = solid;
        continue;
      }
      // The angle from the bottom, within a tenth of a step.
      const float ay = fabsf(dy), z = lesser(dx, ay) / greater(dx, ay);
      float turn = z * (0.9724f - 0.1919f * z * z);
      if (dx > ay) turn = kTurn / 4 - turn;
      if (dy < 0) turn = kTurn / 2 - turn;
      const float at = clampf(turn * (kSteps * 2 / kTurn), 0.f, static_cast<float>(kSteps));
      const int j = static_cast<int>(at);
      const float e = d2 - 110 * 110;   // its root, within a twentieth of a pixel from 100 to 121
      const float d = 110 + e * (1 / 220.f) - e * e * (1 / 10648000.f) - edge[j] - (edge[j + 1] - edge[j]) * (at - j);
      if (d <= -0.5f) continue;
      for (const int x : {CX + i, CX - 1 - i}) {
        if (d >= 5) {
          fb[y * W + x] = solid;
        } else {
          blend_at(fb, x, y, 0xFFFF, d + 0.5f);
          blend_at(fb, x, y, deep, d - 4);
        }
      }
    }
  }
}

inline void die(uint16_t* fb, float cx, float cy, int n, float turn, uint16_t c, uint16_t dots) {
  const float co = cosf(turn), si = sinf(turn);
  each_pixel(cx - 26, cy - 26, cx + 28, cy + 30, [&](int x, int y) {
    const auto far = [&](float sx, float sy) { return round_box(co * sx + si * sy, co * sy - si * sx, 17, 17, 7); };
    const float sx = x + 0.5f - cx, sy = y + 0.5f - cy;
    if (sx * sx + sy * sy > 484 && (sx - 1.5f) * (sx - 1.5f) + (sy - 4) * (sy - 4) > 484) return;
    const float d = far(sx, sy);
    if (d > -0.5f) blend_at(fb, x, y, 0, 0.35f * clampf(0.5f - far(sx - 1.5f, sy - 4), 0.f, 1.f));
    blend_at(fb, x, y, c, 0.5f - d);
  });
  const auto pip = [&](float x, float y) { disc(fb, cx + co * x - si * y, cy + si * x + co * y, 3.3f, dots); };
  if (n % 2) pip(0, 0);
  if (n >= 2) pip(-9, -9), pip(9, 9);
  if (n >= 4) pip(9, -9), pip(-9, 9);
  if (n >= 6) pip(-9, 0), pip(9, 0);
}

inline void island(uint16_t* fb, const Now& t, Backdrop& still) {
  const auto four = [](const std::string& s) {   // "9:05" is " 905"
    std::string out;
    for (const char ch : s)
      if (ch >= '0' && ch <= '9' && out.size() < 4) out += ch;
    return std::string(4 - out.size(), ' ') + out;
  };
  const std::string now = four(t.time), was = t.turn < 1 ? four(t.was) : now;
  static const Coast coast;
  const float minute = (t.second + t.part) / 60;
  // What is added to the island during the minute: four coins, but for the ones that are
  // turning, and then each side of the road.
  uint32_t pieces = 0;
  for (int i = 0; i < 4; i++) pieces |= (now[i] != ' ' && now[i] == was[i] ? 1u : 0u) << i;
  for (int i = 0; i < coast.n && coast.side[i].turn <= minute; i++) pieces |= 1u << (4 + i);
  const auto add = [&](uint16_t* to, uint32_t which) {
    for (int i = 0; i < 4; i++)
      if (which >> i & 1) number_coin(to, hex_at(3 + i).x, hex_at(3 + i).y, now[i], 1);
    for (int i = 0; i < coast.n; i++) {
      if (!(which >> (4 + i) & 1)) continue;
      const Coast::Side& s = coast.side[i];
      const float dx = (s.x1 - s.x0) * 0.24f, dy = (s.y1 - s.y0) * 0.24f;
      near_line(s.x0 + dx, s.y0 + dy, s.x1 - dx, s.y1 - dy, 4, [&](int x, int y, float d) {
        blend_at(to, x, y, rgb(109, 21, 9), 4 - d);
        blend_at(to, x, y, rgb(239, 74, 43), 2.8f - d);
      });
    }
  };
  if (still.has & ~pieces) still.forget();   // they cannot be taken away
  const bool drawn = still.put(fb, "island " + now, [&] {
    fill(fb, rgb(27, 143, 196));
    disc(fb, CX, CY, 108, rgb(47, 169, 218));
    for (int i = 0; i < 14; i++) {   // small waves, where nothing is written
      const float a = i * kTurn / 14 + 0.2f, r = i % 2 ? 113 : 104, x = CX + cosf(a) * r, y = CY + sinf(a) * r;
      if (i % 2 == 0 && fabsf(cosf(a)) < 0.62f) continue;
      constexpr uint16_t foam = rgb(127, 208, 239);
      stroke(fb, x - 5, y, x - 2, y - 2, 1.4f, foam);
      stroke(fb, x - 2, y - 2, x + 1, y, 1.4f, foam);
      stroke(fb, x + 1, y, x + 4, y - 2, 1.4f, foam);
    }
    for (int i = 0; i < kHexes; i++) hexagon(fb, hex_at(i).x, hex_at(i).y + 3, 32.9f, rgb(15, 111, 158));
    for (int i = 0; i < kHexes; i++) hexagon(fb, hex_at(i).x, hex_at(i).y, 32.4f, rgb(246, 224, 168));
    static constexpr uint16_t kGround[6][2] = {
        {rgb(31, 122, 61), rgb(15, 81, 40)},    {rgb(143, 206, 74), rgb(106, 169, 47)}, {rgb(246, 194, 47), rgb(207, 143, 18)},
        {rgb(217, 113, 58), rgb(168, 74, 30)}, {rgb(147, 160, 171), rgb(100, 113, 125)}, {rgb(236, 212, 154), rgb(207, 174, 104)}};
    for (int i = 0; i < kHexes; i++) {
      const HexAt at = hex_at(i);
      const bool middle = i >= 3 && i < 7, empty = middle && now[i - 3] == ' ';
      const Land what = empty ? Land::kSand : kLands[i];
      hexagon(fb, at.x, at.y, 28.1f, kGround[static_cast<int>(what)][1]);
      hexagon(fb, at.x, at.y - 0.8f, 26.3f, kGround[static_cast<int>(what)][0]);
      if (!middle || empty) land(fb, what, at.x, at.y);
    }
    // Between the hour and the minutes, a road of somebody else.
    stroke(fb, CX, 112, CX, 128, 6, rgb(11, 63, 138));
    stroke(fb, CX, 112, CX, 128, 3.6f, rgb(63, 140, 255));
    add(fb, pieces);
  });
  if (const uint32_t missing = drawn ? 0 : pieces & ~still.has) add(fb, missing), add(still.pixels(), missing);
  still.has = pieces;
  if (t.doing == Doing::kHears) surf(fb, t);

  for (int i = 0; i < 4; i++) {
    if (now[i] == was[i] || now[i] == ' ') continue;
    const HexAt at = hex_at(3 + i);
    number_coin(fb, at.x, at.y, t.turn < 0.5f && was[i] != ' ' ? was[i] : now[i], fabsf(cosf(t.turn * kTurn / 2)));
  }

  for (int i = 0; i < t.timers; i++) {
    const HexAt at = hex_at(t.timers == 1 ? 8 : t.timers == 2 ? 7 + i * 2 : 7 + i);
    const float part = part_left(t.timer[i]), ex = sinf(part * kTurn), ey = -cosf(part * kTurn);
    coin(fb, at.x + 1, at.y + 3, 22, 1, rgb(30, 20, 10), 0.4f);
    each_pixel(at.x - 23, at.y - 23, at.x + 23, at.y + 23, [&](int x, int y) {
      const float dx = x + 0.5f - at.x, dy = y + 0.5f - at.y, d2 = dx * dx + dy * dy;
      if (d2 >= 22.5f * 22.5f) return;
      const float d = d2 < 17.7f * 17.7f ? 0 : sqrtf(d2);
      const bool before = dx * ey - dy * ex < 0;
      const bool lit = part >= 1 || (part > 0.5f ? dx >= 0 || before : part > 0 && dx >= 0 && before);
      if (d > 0) blend_at(fb, x, y, lit ? rgb(255, 210, 62) : rgb(90, 42, 20), 22.5f - d);
      blend_at(fb, x, y, kPaper, 18.7f - d);
    });
    const std::string words = left(t.timer[i].left_s);
    text(fb, words.size() > 4 || in_hours(t.timer[i].left_s) ? facetext::kSlabTiny : facetext::kSlab, words, static_cast<int>(at.x), static_cast<int>(at.y), kInk);
  }

  if (t.doing == Doing::kThinks) {
    const uint32_t roll = t.ms / 150;
    const float up = 9 * fabsf(sinf(phase(t.ms, 600) * kTurn));
    const auto face = [&](uint32_t which) { return 1 + static_cast<int>(chance(roll, which) * 6); };
    die(fb, 100, 72 - up, face(1), (chance(roll, 3) - 0.5f) * 0.9f, rgb(224, 58, 36), 0xFFFF);
    die(fb, 140, 63 + up, face(2), (chance(roll, 4) - 0.5f) * 0.9f, rgb(255, 210, 62), rgb(58, 36, 16));
  }
  text(fb, facetext::kSlab, t.half, CX, 36, 0xFFFF);
  text(fb, facetext::kSlab, t.doing == Doing::kHears ? "escuchando" : t.doing == Doing::kThinks ? "pensando" : t.date, CX, 206, 0xFFFF);

  if (t.doing == Doing::kHears) return;   // the sea is rough
  const float sx = sinf(minute * kTurn), x = CX + sx * 107, y = CY - cosf(minute * kTurn) * 107, to = y < CY ? 1 : -1;
  constexpr uint16_t wood = rgb(107, 59, 22);
  convex(fb, {{x - 8 * to, y + 2}, {x + 8 * to, y + 2}, {x + 5 * to, y + 7}, {x - 6 * to, y + 7}}, wood);
  rect(fb, x - 0.8f, y - 9, 1.6f, 11, wood);
  convex(fb, {{x + to, y - 9}, {x + 8 * to, y - 1}, {x + to, y}}, 0xFFFF);
  convex(fb, {{x - to, y - 7}, {x - 6 * to, y}, {x - to, y}}, rgb(255, 217, 201));
}

}  // namespace labclock
}  // namespace buddy

#include "table_clocks.h"   // which uses what is above

namespace buddy {
namespace labclock {

// How long until the next frame. Three of them only change twice a second at rest, at the
// second and at its half. `ms`: of this second.
inline int frame_ms(Style style, Doing doing, int ms) {
  if (doing != Doing::kNothing) return 40;
  switch (style) {
    case Style::kBoard:
    case Style::kScope: return 50;
    case Style::kGauge:
    case Style::kIsland:
    case Style::kOutbreak: return 100;
    case Style::kMosaic: return ms < 300 ? 50 : std::min(500, 1000 - ms);   // while one falls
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
    case Style::kIsland: return island(fb, t, still);
    case Style::kCounty: return county(fb, t, still);
    case Style::kMosaic: return mosaic(fb, t, still);
    case Style::kOutbreak: return outbreak(fb, t, still);
  }
}

}  // namespace labclock
}  // namespace buddy
