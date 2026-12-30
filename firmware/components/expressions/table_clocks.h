#pragma once
// Three of the clocks of lab_clocks.h, which is what includes this: a county that is built
// with tiles, a mosaic, and a map of the world with a plane. They keep what does not move in
// the Backdrop and add to it. www/clocks.js draws the same at rest: change both.
#include "barlow_font.h"
#include "cinzel_font.h"
#include "josefin_font.h"

namespace buddy {
namespace labclock {

inline std::string doing_or_date(const Now& t) {
  if (t.doing == Doing::kHears) return "escuchando";
  if (t.doing == Doing::kThinks) return "pensando";
  return t.half.empty() ? t.date : t.date + "  " + t.half;
}

// The timers in a row, closer to each other where there is no room: f(i, x) draws the one that empties, in the middle of `icon` pixels.
template <typename F>
void timers_in_a_row(uint16_t* fb, const Now& t, const facetext::Face& face, int icon, int gap, int room, int y, uint16_t c, F&& f) {
  std::string words[3];
  int all = 0;
  for (int i = 0; i < t.timers; i++) {
    words[i] = left(t.timer[i].left_s);
    all += icon + 2 + facetext::width(face, words[i]);
  }
  if (t.timers > 1) gap = std::clamp((room - all) / (t.timers - 1), 2, gap);
  int x = CX - (all + gap * (t.timers - 1)) / 2;
  for (int i = 0; i < t.timers; i++) {
    f(i, x + icon / 2.f);
    text(fb, face, words[i], x + icon + 2, y, c, Side::kLeft);
    x += icon + 2 + facetext::width(face, words[i]) + gap;
  }
}

// ===== the county =====

// Tiles of 24 x 23 above and below a strip with the hour. One more or less every minute.
struct County {
  static constexpr int kTiles = 68, kRows = 8, kCols = 10;
  enum Edge : uint8_t { kField, kRoad, kCity };
  struct Tile {
    uint8_t row, col;
    Edge edge[4];    // up, right, down and left
    uint8_t any;     // to choose what else it has
    float x() const { return col * 24; }
    float y() const { return row < 4 ? row * 23 : 148 + (row - 4) * 23; }
  } tile[kTiles];
  int n = 0;
  uint32_t seed = 0;

  // Always the same one for the same seed. Each tile goes next to another, from the middle,
  // and its edges are those of its neighbours.
  void build(uint32_t with) {
    if (n && seed == with) return;
    seed = with, n = 0;
    bool open[kRows][kCols] = {}, put[kRows][kCols] = {};
    for (int r = 0; r < kRows; r++)
      for (int q = 0; q < kCols; q++) {
        const float y = r < 4 ? r * 23 + 23 : 148 + (r - 4) * 23, x = q < 5 ? q * 24 + 24 : q * 24;
        open[r][q] = (x - CX) * (x - CX) + (y - CY) * (y - CY) < 119 * 119;
      }
    int r = 3, q = 4;
    while (n < kTiles) {
      put[r][q] = true;
      tile[n++] = {static_cast<uint8_t>(r), static_cast<uint8_t>(q),
                   {r == 4 ? kField : edge(r, q, 0), edge(r, q + 1, 1), r == 3 ? kField : edge(r + 1, q, 0), edge(r, q, 1)},
                   static_cast<uint8_t>(chance(seed, 2000 + r * 32 + q) * 256)};
      const auto can = [&](int a, int b) {
        const auto there = [&](int c, int d) { return c >= 0 && c < kRows && d >= 0 && d < kCols && put[c][d]; };
        return open[a][b] && !put[a][b] && (there(a - 1, b) || there(a + 1, b) || there(a, b - 1) || there(a, b + 1));
      };
      int could = 0;
      for (int a = 0; a < kRows; a++)
        for (int b = 0; b < kCols; b++) could += can(a, b);
      if (!could) break;
      int nth = static_cast<int>(chance(seed, 3000 + n) * could);
      for (int a = 0; a < kRows; a++)
        for (int b = 0; b < kCols; b++)
          if (can(a, b) && nth-- == 0) r = a, q = b;
    }
  }

  // How many there are at a minute: the last one completes it.
  static int by(int minute) { return (std::clamp(minute, 0, 59) + 1) * kTiles / 60; }

 private:
  Edge edge(int r, int q, int axis) const {
    const float v = chance(seed, r * 32 + q * 2 + axis);
    return v < 0.3f ? kCity : v < 0.66f ? kRoad : kField;
  }
};

constexpr uint16_t kBark = rgb(93, 58, 28), kParchment = rgb(244, 228, 188), kSepia = rgb(51, 36, 15);

// What there is on a tile, from its middle: its sides are at 12.
class TileArt {
 public:
  explicit TileArt(const County::Tile& tile) : any_(tile.any) {
    for (int i = 0; i < 4; i++) {
      if (tile.edge[i] == County::kRoad) road_[roads_++] = i;
      if (tile.edge[i] == County::kCity) city_[cities_++] = i;
      else field_[fields_++] = i;
      speck_[i][0] = chance(any_, i) * 22 - 12, speck_[i][1] = chance(any_, i + 4) * 22 - 12;
    }
    beside_ = cities_ == 2 && (city_[0] + city_[1]) % 2;
    for (int i = 0; i < cities_; i++) house(kX[city_[i]] * 7.4f, kY[city_[i]] * 7.4f, 0.95f);
    if (cities_ > 1) house(0, 0, 1.1f);
    if (cities_) return;
    if (roads_ == 0 && any_ < 128) house(0, 1, 1.7f), chapel_ = true;
    else if (roads_ == 0) trees_ = true;
    else if (roads_ != 2) house(0, -0.5f, 1.25f);
  }

  // `per`: how many of its units a pixel of the panel is.
  uint16_t at(float x, float y, float per) const {
    const float sharp = 1 / per;
    const auto in = [&](float d) { return 0.5f - d * sharp; };   // how much of a pixel is inside
    uint16_t c = rgb(134, 184, 76);
    for (const auto& s : speck_)
      if (x >= s[0] && x < s[0] + 2.2f && y >= s[1] && y < s[1] + 1) c = rgb(111, 160, 58);
    if (roads_) {
      const float d = to_road(x, y);
      if (d < 3 + per) c = mix(mix(c, rgb(160, 138, 86), in(d - 2.5f)), rgb(248, 237, 200), in(d - 1.6f));
    }
    if (cities_) {
      const float d = to_city(x, y), wall = fabsf(d);
      c = mix(c, rgb(207, 146, 80), in(d));
      if (wall < 2 + per) c = mix(mix(c, kBark, in(wall - 1.7f)), rgb(246, 227, 180), in(wall - 0.9f));
    }
    if (trees_)
      for (const auto& [a, b] : {std::array{-5.f, -3.f}, {4, -5}, {0, 4}, {7, 4}}) {
        const float dx = x - a, dy = y - b, d2 = dx * dx + dy * dy;
        if (d2 > 16) continue;
        c = mix(c, rgb(61, 122, 49), in(sqrtf(d2) - 3.2f));
        c = mix(c, rgb(95, 160, 74), in(sqrtf((dx + 0.8f) * (dx + 0.8f) + (dy + 0.9f) * (dy + 0.9f)) - 1.7f));
      }
    for (int i = 0; i < houses_; i++) {
      const float s = house_[i][2], dx = fabsf(x - house_[i][0]), dy = y - house_[i][1];
      if (dx > 4 * s || fabsf(dy) > 4 * s) continue;
      c = mix(c, rgb(255, 241, 207), in(greater(dx - 2.2f * s, fabsf(dy - 1.5f * s) - 1.5f * s)));
      c = mix(c, rgb(196, 56, 42), in(greater((dx * 3.5f - (dy + 3.2f * s) * 3.2f) / 4.74f, dy - 0.3f * s)));
    }
    if (chapel_) c = mix(c, kBark, in(greater(fabsf(x) - 0.6f, fabsf(y + 6) - 2)));
    return mix(c, rgb(40, 30, 10), 0.45f * in(11.2f - greater(fabsf(x), fabsf(y))));
  }

 private:
  static constexpr float kX[4] = {0, 1, 0, -1}, kY[4] = {-1, 0, 1, 0};

  void house(float x, float y, float s) { house_[houses_][0] = x, house_[houses_][1] = y, house_[houses_++][2] = s; }

  float to_road(float x, float y) const {
    if (roads_ == 2) {
      const int a = road_[0], b = road_[1];
      if (b - a == 2) return fabsf(a ? y : x);
      const float dx = x - 12 * (kX[a] + kX[b]), dy = y - 12 * (kY[a] + kY[b]);   // around that corner
      return fabsf(sqrtf(dx * dx + dy * dy) - 12);
    }
    float most = 1e6f;
    for (int i = 0; i < roads_; i++) {
      const float ux = kX[road_[i]], uy = kY[road_[i]];
      most = lesser(most, x * ux + y * uy > 0 ? fabsf(x * uy - y * ux) : sqrtf(x * x + y * y));
    }
    return most;
  }
  // From an arc between the two corners of a side, `deep` inside of the tile.
  static float to_side(int i, float deep, float x, float y) {
    const float r = (144 + deep * deep) / (2 * deep), dx = x - kX[i] * (12 - deep + r), dy = y - kY[i] * (12 - deep + r);
    return sqrtf(dx * dx + dy * dy) - r;
  }
  float to_city(float x, float y) const {
    if (cities_ == 1) return to_side(city_[0], 7, x, y);
    if (beside_) {
      const float dx = x - 14 * (kX[city_[0]] + kX[city_[1]]), dy = y - 14 * (kY[city_[0]] + kY[city_[1]]);
      return sqrtf(dx * dx + dy * dy) - 26.08f;
    }
    float d = -9;
    for (int i = 0; i < fields_; i++) d = greater(d, -to_side(field_[i], cities_ == 3 ? 6 : 4.5f, x, y));
    return d;
  }

  uint8_t any_;
  int road_[4], city_[4], field_[4], roads_ = 0, cities_ = 0, fields_ = 0, houses_ = 0;   // `field_`: no city there
  bool beside_ = false, chapel_ = false, trees_ = false;
  float speck_[4][2], house_[5][3];
};

inline void county_tile(uint16_t* fb, const County::Tile& tile) {
  const TileArt art(tile);
  const float x0 = tile.x(), y0 = tile.y();
  each_pixel(x0, y0, x0 + 23, y0 + 22, [&](int x, int y) {
    put_at(fb, x, y, to_store(art.at(x + 0.5f - x0 - 12, (y + 0.5f - y0 - 11.5f) * (24 / 23.f), 1)));
  });
}
// Bigger, turned, and with a shadow. `half`: of its side. `frame`: around it, in parchment.
inline void loose_tile(uint16_t* fb, const County::Tile& tile, float cx, float cy, float half, float turn, float frame) {
  const TileArt art(tile);
  const float co = cosf(turn), si = sinf(turn), out = half + frame, far = out * (fabsf(co) + fabsf(si)), per = 12 / half;
  each_pixel(cx - far - 1, cy - far - 1, cx + far + 5, cy + far + 6, [&](int px, int py) {
    const auto inside = [&](float x, float y) { return out + 0.5f - greater(fabsf(co * x + si * y), fabsf(co * y - si * x)); };
    const float x = px + 0.5f - cx, y = py + 0.5f - cy, a = inside(x, y);
    if (a < 1) blend_at(fb, px, py, 0, 0.35f * clampf(inside(x - 4, y - 5), 0.f, 1.f));
    if (a <= 0) return;
    const float u = co * x + si * y, v = co * y - si * x;
    const bool edge = greater(fabsf(u), fabsf(v)) > half;
    blend_at(fb, px, py, edge && frame > 0 ? kParchment : art.at(u * per, v * per, per), a);
  });
}

// Where the pawn is at each second: clockwise around the strip, from the top.
inline void on_track(int second, float* x, float* y) {
  constexpr float left = 11, right = 229, top = 96, end = 144;
  if (second < 12) *x = CX + second * (right - CX) / 11.5f, *y = top;
  else if (second < 18) *x = right, *y = top + (second - 11.5f) * 8;
  else if (second < 42) *x = right - (second - 17.5f) * (right - left) / 24, *y = end;
  else if (second < 48) *x = left, *y = end - (second - 41.5f) * 8;
  else *x = left + (second - 48) * (CX - left) / 12, *y = top;
}

inline void pawn(uint16_t* fb, float x, float y) {
  constexpr uint16_t dark = rgb(58, 15, 8), red = rgb(255, 90, 60);
  convex(fb, {{x - 1.8f, y - 5}, {x + 1.8f, y - 5}, {x + 4.4f, y + 4}, {x - 4.4f, y + 4}}, dark);
  disc(fb, x, y - 6.5f, 4, dark);
  convex(fb, {{x - 1.1f, y - 5}, {x + 1.1f, y - 5}, {x + 3.2f, y + 3}, {x - 3.2f, y + 3}}, red);
  disc(fb, x, y - 6.5f, 2.9f, red);
}

// What has a shape with the same sides left and right, filled from below up to `part`.
template <typename F>
void vessel(uint16_t* fb, float cx, float top, float end, float wide, float part, uint16_t full, uint16_t empty, uint16_t rim, F&& half_at) {
  const float level = end - (end - top) * part;
  each_pixel(cx - wide - 2, top - 1, cx + wide + 2, end + 1, [&](int x, int y) {
    const float at = y + 0.5f, d = greater(fabsf(x + 0.5f - cx) - half_at(clampf(at, top, end)), greater(top - at, at - end));
    blend_at(fb, x, y, mix(empty, full, at - level + 0.5f), 0.5f - d);
    blend_at(fb, x, y, rim, 1.15f - fabsf(d));
  });
}

inline void county(uint16_t* fb, const Now& t, Backdrop& still) {
  static County land;
  uint32_t seed = 2166136261u;   // another one every hour of every day
  for (const char c : t.date) seed = (seed ^ static_cast<uint8_t>(c)) * 16777619u;
  land.build(seed + t.hour);
  const int all = std::min(land.n, County::by(t.minute));
  const int before = t.minute > 0 ? County::by(t.minute - 1) : 0, down = t.turn < 1 ? std::min(before, all) : all;
  if (still.has > static_cast<uint32_t>(down)) still.forget();   // they cannot be taken away
  const bool drawn = still.put(fb, print("county %u", static_cast<unsigned>(land.seed)), [&] {
    constexpr uint16_t wood = rgb(74, 47, 29);
    fill(fb, wood);
    for (int i = 1; i < 9; i++) rect(fb, 0, i * 28, W, 1, rgb(60, 37, 22));
    for (int i = 0; i < land.n; i++) {   // where one will go
      const float x = land.tile[i].x() + 1, y = land.tile[i].y() + 1;
      constexpr uint16_t line = rgb(98, 72, 50);
      rect(fb, x, y, 22, 1, line), rect(fb, x, y + 20, 22, 1, line);
      rect(fb, x, y, 1, 21, line), rect(fb, x + 21, y, 1, 21, line);
    }
    for (int i = 0; i < down; i++) county_tile(fb, land.tile[i]);
  });
  if (!drawn)
    for (int i = static_cast<int>(still.has); i < down; i++) county_tile(fb, land.tile[i]), county_tile(still.pixels(), land.tile[i]);
  still.has = down;

  for (int i = down; i < all; i++) {
    const County::Tile& tile = land.tile[i];
    const float up = 1 - clampf(t.turn, 0.f, 1.f);
    loose_tile(fb, tile, tile.x() + 12, tile.y() + 11.5f, 12 * (1 + 1.4f * up * up), 0, 0);
  }
  if (t.doing == Doing::kThinks && land.n) {
    const uint32_t turns = t.ms / 450;
    const float u = lesser((t.ms % 450) / 200.f, 1);
    loose_tile(fb, land.tile[turns * 7 % land.n], CX, 48, 25, (turns % 4 + u) * kTurn / 4, 2);
  }

  rect(fb, 0, 91, W, 58, rgb(138, 90, 43));
  rect(fb, 0, 92.5f, W, 55, kParchment);
  const float loud = level(t, 0) * 118;
  for (int i = 0; i < 60; i++) {
    float x, y;
    on_track(i, &x, &y);
    const bool lit = t.doing == Doing::kHears ? fabsf(x - CX) < loud : i <= t.second;
    rect(fb, x - 3.3f, y - 2.6f, 6.6f, 5.2f, lit ? rgb(210, 58, 38) : rgb(211, 185, 129));
  }
  if (t.doing != Doing::kHears) {   // under what is written, which it would cover
    float x, y;
    on_track(std::clamp(t.second, 0, 59), &x, &y);
    pawn(fb, x, y);
  }
  text(fb, facetext::kCinzelTime, t.time, CX, 112, kSepia);
  if (t.timers && t.doing == Doing::kNothing)
    timers_in_a_row(fb, t, facetext::kCinzel, 11, 9, 200, 135, kSepia, [&](int i, float x) {
      constexpr uint16_t colour[3] = {rgb(210, 58, 38), rgb(44, 103, 181), rgb(63, 138, 53)};
      vessel(fb, x, 129, 141, 5, part_left(t.timer[i]), colour[i], rgb(205, 178, 122), kSepia, [](float y) {
        const float down = (y - 134) / 7;
        return down <= 0 ? 5 : 5 * sqrtf(1 - down * down);
      });
    });
  else
    text(fb, facetext::kCinzel, doing_or_date(t), CX, 135, rgb(122, 74, 28));
}

// ===== the mosaic =====

// The digits, in three columns and five rows: the first one is the highest bit.
constexpr uint16_t kMosaic[10] = {31599, 11415, 29671, 29647, 23497, 31183, 31215, 29330, 31727, 31695};

// One of five glazed tiles, `s` on each side. `wide`: 0..1, for one that is being turned over.
inline void glaze(uint16_t* fb, float left, float top, float s, int kind, float wide = 1, float a = 1) {
  static constexpr uint16_t kGlaze[5][2] = {{rgb(29, 92, 192), rgb(143, 192, 255)}, {rgb(243, 179, 36), rgb(255, 240, 176)},
      {rgb(214, 63, 44), rgb(255, 192, 164)}, {rgb(27, 143, 140), rgb(168, 236, 223)}, {rgb(39, 51, 73), rgb(157, 178, 214)}};
  wide = greater(wide, 0.05f);
  const float cx = left + s / 2, cy = top + s / 2, half = s * 0.44f, r = s * 0.12f, per = 1 / wide;
  const uint16_t base = kGlaze[kind][0], over = kGlaze[kind][1];
  each_pixel(cx - half * wide - 1, top, cx + half * wide + 1, top + s, [&](int px, int py) {
    const float x = fabsf(px + 0.5f - cx) * per, dy = py + 0.5f - cy, y = fabsf(dy);
    const float d = round_box(x, dy, half, half, r), cover = clampf(0.5f - d, 0.f, 1.f);
    if (cover < 1) blend_at(fb, px, py, rgb(10, 25, 60), 0.35f * a * clampf(0.5f - round_box(x, dy - s * 0.06f, half, half, r), 0.f, 1.f));
    if (cover <= 0) return;
    float on = 0;
    switch (kind) {
      case 0: {
        const float e = (x + y - s * 0.3f) * 0.7071f;
        on = lesser(0.5f - e, 0.5f + e + s * 0.113f);
        break;
      }
      case 1: {
        const float u = greater(x, y) - s * 0.17f, v = lesser(x, y);
        on = 0.5f + s * 0.13f - sqrtf(u * u + v * v);
        break;
      }
      case 2: on = lesser(0.5f + s * 0.06f - fabsf(x - y) * 0.7071f, 0.5f + s * 0.38f - (x + y) * 0.7071f); break;
      case 3: on = 0.5f + s * 0.065f - fabsf(sqrtf(x * x + y * y) - s * 0.205f); break;
      default: {
        const float u = x - s * 0.2f, v = y - s * 0.2f;
        on = 0.5f + s * 0.1f - sqrtf(u * u + v * v);
      }
    }
    uint16_t c = mix(base, over, on);
    // The light on its upper edge.
    c = mix(c, 0xFFFF, 0.45f * clampf(0.5f + s * 0.035f - fabsf(dy + s * 0.369f), 0.f, 1.f) * clampf(0.5f + s * 0.35f - x, 0.f, 1.f));
    blend_at(fb, px, py, c, cover * a);
  });
}

constexpr uint16_t kPlaster = rgb(251, 248, 238), kNoTile = rgb(221, 227, 226);

inline void round_rect(uint16_t* fb, float x, float y, float w, float h, float r, uint16_t c) {
  each_pixel(x - 1, y - 1, x + w + 1, y + h + 1, [&](int px, int py) {
    blend_at(fb, px, py, c, 0.5f - round_box(px + 0.5f - x - w / 2, py + 0.5f - y - h / 2, w / 2, h / 2, r));
  });
}

// A digit of the hour, over whatever was in its place. `turn`: from `was` to it.
inline void mosaic_digit(uint16_t* fb, int i, char ch, char was = 0, float turn = 1) {
  const auto has = [](char c, int cell) { return c >= '0' && c <= '9' && kMosaic[c - '0'] >> (14 - cell) & 1; };
  for (int cell = 0; cell < 15; cell++) {
    const int row = cell / 3, col = cell % 3, x = 15 + i * 56 + col * 14, y = 80 + row * 14;
    const float u = turn < 1 ? clampf(turn * 1.8f - (row + col) * 0.13f, 0.f, 1.f) : 1;
    rect(fb, x, y, 14, 14, kPlaster);
    if (has(u < 0.5f ? was : ch, cell)) glaze(fb, x, y, 14, i < 2 ? 0 : 2, fabsf(cosf(u * kTurn / 2)));
    else rect(fb, x + 2, y + 2, 10, 10, rgb(236, 231, 214));
  }
}

inline void mosaic(uint16_t* fb, const Now& t, Backdrop& still) {
  const auto four = [](const std::string& s) {
    std::string out;
    for (const char ch : s)
      if (ch >= '0' && ch <= '9' && out.size() < 4) out += ch;
    return std::string(4 - out.size(), ' ') + out;
  };
  const std::string now = four(t.time), was = t.turn < 1 ? four(t.was) : now;
  const bool panel = t.doing == Doing::kHears || (t.doing == Doing::kNothing && !t.timers);
  const int second = std::clamp(t.second, 0, 59);
  const float fallen = lesser(t.part * 4, 1);
  const uint32_t placed = !panel || t.doing != Doing::kNothing ? 0 : second + (fallen >= 1);
  const auto of_a_second = [](uint16_t* to, int i, float up, float a) {
    glaze(to, 54 + i % 12 * 11, 162 + i / 12 * 11 - up, 11, i / 12, 1, a);
  };
  uint32_t shown = 0;
  for (const char ch : now) shown = shown << 8 | static_cast<uint8_t>(ch);

  const auto empty_panel = [&](uint16_t* to) {
    for (int i = 0; panel && i < 60; i++) rect(to, 55.5f + i % 12 * 11, 163.5f + i / 12 * 11, 8, 8, kNoTile);
  };
  constexpr uint32_t kPanel = 256;   // in `more`, beside how many are placed
  const bool drawn = still.put(fb, "mosaic", [&] {
    // The wall is the same every 28 pixels, across and down. No table of it: the stack is small.
    for (int y = 0; y < 28; y++)
      for (int x = 0; x < 28; x++) {
        const int u = (x + 6) % 28, v = (y + 2) % 28;
        const float dx = 13.5f - (u < 14 ? u : 27 - u), dy = 13.5f - (v < 14 ? v : 27 - v);
        const uint16_t c = u % 14 == 0 || v % 14 == 0 ? rgb(213, 222, 230) : rgb(238, 241, 238);
        fb[y * W + x] = to_store(mix(c, rgb(188, 208, 230), 1 - fabsf(sqrtf(dx * dx + dy * dy) - 9)));
      }
    for (int y = 0; y < H; y++) {
      uint16_t* row = fb + y * W;
      if (y >= 28) std::copy(row - 28 * W, row - 27 * W, row);
      else for (int x = 28; x < W; x++) row[x] = row[x - 28];
    }
    round_rect(fb, 10, 77, 220, 80, 6, rgb(201, 211, 220));
    round_rect(fb, 10, 75, 220, 80, 6, kPlaster);
    for (int i = 0; i < 4; i++) mosaic_digit(fb, i, now[i]);
    for (const int y : {94, 122}) glaze(fb, 113, y, 14, 1);
    empty_panel(fb);
    for (uint32_t i = 0; i < placed; i++) of_a_second(fb, i, 0, 1);
  });
  if (!drawn) {
    const uint32_t had = still.more % kPanel;
    const bool clear = had > placed || (still.more >= kPanel) != panel;   // they cannot be taken away
    for (uint16_t* to : {fb, still.pixels()}) {
      for (int i = 0; i < 4; i++)
        if ((still.has ^ shown) >> (24 - i * 8) & 0xFF) mosaic_digit(to, i, now[i]);
      if (clear) {   // the wall again, from above, where nothing is kept over it
        for (int y = 162; y < 218; y++) std::copy_n(to + y % 28 * W + 54, 133, to + y * W + 54);
        empty_panel(to);
      }
      for (uint32_t i = clear ? 0 : had; i < placed; i++) of_a_second(to, i, 0, 1);
    }
  }
  still.has = shown, still.more = placed | (panel ? kPanel : 0);

  for (int i = 0; i < 4; i++)
    if (now[i] != was[i]) mosaic_digit(fb, i, now[i], was[i], t.turn);

  const std::string words = doing_or_date(t);
  const int wide = facetext::width(facetext::kJosefin, words) + 20;
  round_rect(fb, CX - wide / 2, 48, wide, 21, 4, rgb(29, 92, 192));
  text(fb, facetext::kJosefin, words, CX, 59, 0xFFFF);

  if (t.doing == Doing::kHears) {
    for (int col = 0; col < 12; col++) {
      const int away = col < 6 ? 5 - col : col - 6;
      const float high = level(t, away) * (1.1f - away * 0.1f) * 5;
      static constexpr int kKind[5] = {3, 0, 1, 1, 2};
      for (int row = 0; row < 5 && row < high; row++) glaze(fb, 54 + col * 11, 206 - row * 11, 11, kKind[row]);
    }
  } else if (t.doing == Doing::kThinks) {
    disc(fb, CX, 195, 31, rgb(159, 176, 196));
    disc(fb, CX, 192, 31, 0xFFFF);
    disc(fb, CX, 192, 27, rgb(223, 231, 239));
    const float turn = phase(t.ms, 2640) * kTurn, r = 14 + 2.5f * sinf(phase(t.ms, 1320) * kTurn);
    for (int i = 0; i < 4; i++) {
      const float a = turn + i * kTurn / 4;
      glaze(fb, CX + cosf(a) * r - 8, 192 + sinf(a) * r - 8, 16, (i + t.ms / 840) % 5);
    }
  } else if (t.timers) {
    for (int i = 0; i < t.timers; i++) {
      const int y = (t.timers == 1 ? 182 : t.timers == 2 ? 173 : 166) + i * 16;
      const float whole = part_left(t.timer[i]) * 10;
      static constexpr int kKind[3] = {0, 2, 3};
      for (int q = 0; q < 10; q++) {
        if (q < whole) glaze(fb, 46 + q * 9.5f, y, 9.5f, kKind[i]);
        else rect(fb, 47 + q * 9.5f, y + 1, 7.5f, 7.5f, rgb(211, 219, 221));
      }
      text(fb, facetext::kJosefin, left(t.timer[i].left_s), 148, y + 5, rgb(18, 38, 74), Side::kLeft);
    }
  } else if (fallen < 1) {
    of_a_second(fb, second, (1 - fallen) * 9, fallen);
  }
}

// ===== the outbreak =====

// The land, from Natural Earth, which is in the public domain: 72 dots across, from 170 W and
// 78 N, each one 5 degrees by 4.
constexpr int kMapRows = 31, kMapCols = 72;
constexpr const char* kMap[kMapRows] = {
    "00127ffc0600000000", "006101fc00041f0000", "789d71f80301ffffc0", "7fff95e60fbfffffff", "7ffe20c01bfffffff8",
    "21fe1c0009fffffc00", "01fffe00cffffffa40", "00fffa003ffffffe00", "007ff8003f37fffc00", "007ff000eb3ffff000",
    "007fe000c3f7ffd000", "003fc000707fffc000", "001f4000ffffffc000", "000e0001fff7ffc000", "00040001ffbcff8000",
    "00072001fff8660000", "00008001ffd0432000", "00001c01fff0400000", "00001e00dff0004000", "00003f000fe000c000",
    "00003f800fc0028c00", "00003fe00fc0000200", "00003fe007c0000000", "00001fc00fc0000a00", "00000fc00f90003e04",
    "00000fc00790007f00", "00000f000780007f80", "00000f000700007f80", "00000e000000004300", "00001c000000000304",
    "000018000000000108",
};
inline bool land_at(int row, int col) {
  const char c = kMap[row][col / 4];
  return (c <= '9' ? c - '0' : c - 'a' + 10) >> (3 - col % 4) & 1;
}

struct City { float lon, lat; int hue; };
constexpr int kCities = 15, kLinks = 20;
constexpr City kCity[kCities] = {{-75.6f, 6.2f, 1}, {-99, 19, 1}, {-118, 34, 1}, {-74, 41, 0}, {-4, 40, 0}, {2, 49, 0}, {37, 56, 2}, {31, 30, 2},
    {77, 28, 2}, {100, 14, 3}, {140, 36, 3}, {151, -33, 3}, {28, -26, 1}, {3, 7, 1}, {-46.6f, -23, 1}};   // the first one is Medellín
constexpr uint8_t kLink[kLinks][2] = {{0, 1}, {1, 2}, {1, 3}, {3, 4}, {3, 5}, {4, 5}, {5, 6}, {6, 7}, {4, 7}, {7, 8},
    {6, 8}, {8, 9}, {9, 10}, {9, 11}, {7, 13}, {13, 12}, {13, 14}, {14, 0}, {12, 14}, {4, 14}};
constexpr uint8_t kTrip[kCities] = {0, 1, 2, 3, 5, 6, 8, 10, 11, 9, 7, 12, 13, 14, 4};   // four seconds each
constexpr HexAt city_at(int i) { return {13.5f + (kCity[i].lon + 170) * 0.6f, 39.5f + (78 - kCity[i].lat) * 0.75f}; }

// The way from one city to another, and where it is at `u` of it.
inline HexAt way_at(HexAt a, HexAt b, float u) {
  const float dx = b.x - a.x, dy = b.y - a.y, mx = (a.x + b.x) / 2, my = (a.y + b.y) / 2 - sqrtf(dx * dx + dy * dy) * 0.22f, v = 1 - u;
  return {v * v * a.x + 2 * v * u * mx + u * u * b.x, v * v * a.y + 2 * v * u * my + u * u * b.y};
}
inline void way(uint16_t* fb, HexAt a, HexAt b, float to, float w, uint16_t c, float alpha) {
  constexpr int kPieces = 12;
  HexAt p = a;
  for (int i = 1; i <= kPieces; i++) {
    const HexAt q = way_at(a, b, to * i / kPieces);
    const float ex = q.x - p.x, ey = q.y - p.y, len2 = ex * ex + ey * ey;
    near_line(p.x, p.y, q.x, q.y, w / 2 + 0.5f, [&](int x, int y, float d) {
      // Each piece is only what is beside it: light over light would be a knot.
      const float along = (x + 0.5f - p.x) * ex + (y + 0.5f - p.y) * ey;
      if (along >= 0 && along < len2) blend_at(fb, x, y, c, alpha * lesser(w / 2 + 0.5f - d, 1));
    });
    p = q;
  }
}

inline void ripple(uint16_t* fb, HexAt at, float r, uint16_t c, float a) {
  const float out = r + 1.5f, in = greater(r - 1.5f, 0);
  for (int y = static_cast<int>(greater(at.y - out, 0)); y < at.y + out && y < H; y++) {
    const float dy = y + 0.5f - at.y, far2 = out * out - dy * dy, hole2 = in * in - dy * dy;
    if (far2 <= 0) continue;
    const int far = static_cast<int>(sqrtf(far2)) + 1, hole = hole2 > 0 ? static_cast<int>(sqrtf(hole2)) - 1 : 0;
    for (int i = std::max(hole, 0); i <= far; i++) {
      const auto one = [&](int x) {
        const float dx = x + 0.5f - at.x;
        blend_at(fb, x, y, c, a * clampf(1.5f - fabsf(sqrtf(dx * dx + dy * dy) - r), 0.f, 1.f));
      };
      const int mid = static_cast<int>(at.x);
      one(mid + i);
      if (i) one(mid - i);
    }
  }
}

inline void plane(uint16_t* fb, HexAt at, float turn, float big, uint16_t c) {
  const float co = cosf(turn), si = sinf(turn);
  const auto p = [&](float x, float y) { return HexAt{at.x + (co * x - si * y) * big, at.y + (si * x + co * y) * big}; };
  const HexAt nose = p(6.5f, 0), tail = p(-2, 0);
  for (const float side : {-4.f, 4.f}) {
    const HexAt wing = p(-4.5f, side);
    convex(fb, {{nose.x, nose.y}, {wing.x, wing.y}, {tail.x, tail.y}}, c);
  }
  stroke(fb, nose.x, nose.y, tail.x, tail.y, 1, c);   // between the two halves
}

inline void outbreak(uint16_t* fb, const Now& t, Backdrop& still) {
  constexpr uint16_t night = rgb(7, 26, 48), hue[4] = {rgb(70, 166, 255), rgb(255, 210, 62), rgb(201, 212, 226), rgb(255, 90, 77)};
  const bool rest = t.doing == Doing::kNothing;
  const float trip = clampf((t.second + t.part) / 4, 0.f, kCities - 0.001f);
  const int leg = static_cast<int>(trip);
  const auto flown = [&](uint16_t* to, int i) { way(to, city_at(kTrip[i]), city_at(kTrip[i + 1]), 1, 1.3f, 0xFFFF, 0.55f); };
  const uint32_t legs = rest ? leg : 0;

  if (still.has > legs) still.forget();   // they cannot be taken away
  const bool drawn = still.put(fb, "outbreak", [&] {
    fill(fb, night);
    for (int row = 0; row < kMapRows; row++)
      for (int col = 0; col < kMapCols; col++)
        if (land_at(row, col)) rect(fb, 13 + col * 3, 39 + row * 3, 2, 2, rgb(43, 92, 134));
    for (const auto& link : kLink) way(fb, city_at(link[0]), city_at(link[1]), 1, 1, rgb(127, 190, 235), 0.28f);
    for (uint32_t i = 0; i < legs; i++) flown(fb, i);
  });
  if (!drawn)
    for (uint32_t i = still.has; i < legs; i++) flown(fb, i), flown(still.pixels(), i);
  still.has = legs;

  const HexAt home = city_at(0);
  const bool hears = t.doing == Doing::kHears;
  if (hears || t.turn < 1)   // the voice goes out from home, and so does a new minute
    for (int row = 0; row < kMapRows; row++)
      for (int col = 0; col < kMapCols; col++) {
        if (!land_at(row, col)) continue;
        const float dx = 14 + col * 3 - home.x, dy = 40 + row * 3 - home.y, far = sqrtf(dx * dx + dy * dy);
        const float ago = far * 0.1125f;
        const float a = clampf(hears ? level(t, static_cast<int>(ago)) * 1.25f - far / 260 : 1 - fabsf(far - t.turn * 210) / 16, 0.f, 1.f);
        if (a > 0.04f) rect(fb, 13 + col * 3, 39 + row * 3, 2, 2, mix(rgb(43, 92, 134), rgb(213, 242, 255), a));
      }
  if (t.doing == Doing::kThinks) {
    const uint32_t tries = t.ms / 260;
    for (int j = 3; j >= 0; j--) {
      const auto& link = kLink[static_cast<int>(chance(tries - j, 3) * kLinks)];
      way(fb, city_at(link[0]), city_at(link[1]), j ? 1 : phase(t.ms, 260), 2.2f, 0xFFFF, 1 - j * 0.25f);
    }
  }
  for (int i = 0; i < kCities; i++) {
    const City& city = kCity[kTrip[i]];
    const HexAt at = city_at(kTrip[i]);
    if (rest && i > leg) {
      disc(fb, at.x, at.y, 2.6f, rgb(93, 134, 170));
      continue;
    }
    disc(fb, at.x, at.y, 6.5f, hue[city.hue], 0.27f);
    disc(fb, at.x, at.y, 3.8f, hue[city.hue]);
    disc(fb, at.x - 1, at.y - 1, 1.2f, 0xFFFF);
  }
  if (hears)
    for (int i = 0; i < 3; i++) {
      const float r = 90 * phase(t.ms + i * 270, 810);
      ripple(fb, home, r, hue[1], level(t, 0) * (1 - r / 90));
    }
  if (rest) {
    const HexAt a = city_at(kTrip[leg]), b = city_at(kTrip[(leg + 1) % kCities]);
    const float u = lesser((trip - leg) / 0.85f, 1);
    way(fb, a, b, u, 1.8f, 0xFFFF, 1);
    const HexAt from = way_at(a, b, greater(u - 0.02f, 0)), to = way_at(a, b, lesser(u + 0.02f, 1));
    const float turn = atan2f(to.y - from.y, to.x - from.x);
    plane(fb, way_at(a, b, u), turn, 1.35f, night);
    plane(fb, way_at(a, b, u), turn, 1, 0xFFFF);
  }
  text(fb, facetext::kBarlowTime, t.time, CX, 166, 0xFFFF);
  if (t.timers && rest)
    timers_in_a_row(fb, t, facetext::kBarlow, 13, 8, 158, 201, 0xFFFF, [&](int i, float x) {
      constexpr uint16_t glass = rgb(232, 244, 255);
      constexpr int kHue[3] = {3, 1, 0};
      vessel(fb, x, 193, 208, 6, part_left(t.timer[i]), hue[kHue[i]], rgb(18, 48, 79), glass, [](float y) {
        return y < 198.5f ? 2.2f : lesser(2.2f + (y - 198.5f) * 0.5f, 6);
      });
      rect(fb, x - 3.5f, 192, 7, 1.6f, glass);
    });
  else
    text(fb, facetext::kBarlow, doing_or_date(t), CX, 204, rgb(143, 228, 255));
}

}  // namespace labclock
}  // namespace buddy
