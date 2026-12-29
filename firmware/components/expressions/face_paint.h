#pragma once
// The face as pixels: what an Emotion looks like on the 240x240 panel. Header-only
// and free of ESP dependencies, so that the host tests draw the real thing under
// sanitizers. www/face.js draws the same face in the browser: change both.
//
// In two steps, onto black: paint_still() draws the eyes and the mouth, and
// paint_live() adds what goes over them. Both in every frame, so what is inside of an
// eye is filled by runs and only its edge asks for a distance. face_box() is where all
// of it is, to clear and send no more than that.
#include "face_model.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace buddy {
namespace facepaint {

constexpr int W = 240, H = 240;
constexpr float S = 2.6f;                    // model(128x64) -> panel scale
constexpr int CX = 120, CY = 120;

// How deep the angled upper lid cuts, as a fraction of eye height. This was
// 0.5 for a long time, which removed half the eye and left wedges rather than
// angry eyes — the reason angry/sad/suspicious looked broken since the PoC.
constexpr float kBrowDepth = 0.24f;

// Not fminf() and fmaxf(): those are calls into the library, and per pixel that is a third
// of an eye. Nor a division, which the S3 does in software.
inline float lesser(float a, float b) { return a < b ? a : b; }
inline float greater(float a, float b) { return a > b ? a : b; }
inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

constexpr uint16_t rgb(int r, int g, int b) {
  return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// LovyanGFX stores 16bpp sprites BIG-endian, because that is the order the SPI
// bus consumes. Writing native little-endian into getBuffer() renders flat
// colours as the wrong colour and gradients as horizontal rainbow stripes.
// Verified on hardware with a three-way test card. Convert at the boundary.
inline uint16_t to_store(uint16_t native) { return __builtin_bswap16(native); }
inline uint16_t from_store(uint16_t stored) { return __builtin_bswap16(stored); }

// Ordered dither. RGB565 throws away 3 bits of red/blue and 2 of green, which
// bands a smooth ramp badly — that is why the gradient was removed the first
// time. Nudging each pixel by a Bayer-patterned 1.5 quantisation steps before
// truncation turns the bands into a stipple the eye reads as smooth.
inline constexpr uint8_t kBayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
inline uint16_t rgb_dither(int x, int y, float rf, float gf, float bf) {
  const float t = (kBayer[((y & 3) << 2) | (x & 3)] - 7.5f) * (1.f / 15.0f);
  const int r = static_cast<int>(clampf(rf + t * 12.0f, 0.f, 255.f));
  const int g = static_cast<int>(clampf(gf + t * 6.0f, 0.f, 255.f));
  const int b = static_cast<int>(clampf(bf + t * 12.0f, 0.f, 255.f));
  return rgb(r, g, b);
}

inline uint16_t blend565(uint16_t bg, uint16_t fg, float a) {
  const int br = (bg >> 11) & 0x1F, bgg = (bg >> 5) & 0x3F, bb = bg & 0x1F;
  const int fr = (fg >> 11) & 0x1F, fgg = (fg >> 5) & 0x3F, fbb = fg & 0x1F;
  const int r = br + static_cast<int>((fr - br) * a + 0.5f);
  const int g = bgg + static_cast<int>((fgg - bgg) * a + 0.5f);
  const int b = bb + static_cast<int>((fbb - bb) * a + 0.5f);
  return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

inline void blend_at(uint16_t* fb, int x, int y, uint16_t c, float a) {
  if (x < 0 || x >= W || y < 0 || y >= H || a <= 0.f) return;
  uint16_t& p = fb[y * W + x];
  p = to_store(blend565(from_store(p), c, a > 1.f ? 1.f : a));
}
// Same clip for opaque writes. Every path into the framebuffer goes through
// one of these two, so a draw routine may use screen coordinates freely and
// anything off-screen simply produces nothing.
inline void put_at(uint16_t* fb, int x, int y, uint16_t stored) {
  if (x < 0 || x >= W || y < 0 || y >= H) return;
  fb[y * W + x] = stored;
}

// Calls f(x, y) for each pixel of a box that is on the screen. Clips the SCAN,
// not just the writes: what is off-screen would still pay for its distance.
template <typename F>
void each_pixel(float x0, float y0, float x1, float y1, F&& f) {
  const int ax = static_cast<int>(clampf(x0, 0, W)), bx = static_cast<int>(clampf(x1, -1, W - 1));
  const int ay = static_cast<int>(clampf(y0, 0, H)), by = static_cast<int>(clampf(y1, -1, H - 1));
  for (int y = ay; y <= by; y++)
    for (int x = ax; x <= bx; x++) f(x, y);
}

// ===== shapes, as distances: negative is inside =====

inline float round_box(float x, float y, float hw, float hh, float r) {
  // sqrt is only needed at the four rounded corners, where qx and qy are
  // both positive; everywhere else it was computing sqrtf(0).
  const float qx = fabsf(x) - (hw - r), qy = fabsf(y) - (hh - r);
  const float ay = qy > 0.f ? qy : 0.f;
  float outside;
  if (qx > 0.f) outside = (ay > 0.f) ? sqrtf(qx * qx + ay * ay) : qx;
  else outside = ay;
  return outside + lesser(greater(qx, qy), 0.f) - r;
}

// Straight pieces: a closed outline, or lines with a thickness.
struct Lines {
  static constexpr int kMax = 16;
  struct Piece {
    float x0, y0, x1, y1;
    float per_len2, slope;   // 1 / length squared, and x per y
  } piece[kMax];
  int n = 0;
  float radius = 0.f;    // of the lines; 0 is a filled outline
  float px = 0.f, py = 0.f;

  void move(float x, float y) { px = x; py = y; }
  void line(float x, float y) {
    if (n < kMax) {
      const float ex = x - px, ey = y - py, len2 = ex * ex + ey * ey;
      piece[n++] = {px, py, x, y, len2 > 0.f ? 1.f / len2 : 0.f, ey != 0.f ? ex / ey : 0.f};
    }
    move(x, y);
  }
  void quad(float cx, float cy, float x, float y, int steps) {
    const float ax = px, ay = py;
    for (int i = 1; i <= steps; i++) {
      const float t = static_cast<float>(i) / steps, u = 1.f - t;
      line(u * u * ax + 2 * u * t * cx + t * t * x, u * u * ay + 2 * u * t * cy + t * t * y);
    }
  }
  void cubic(float c0x, float c0y, float c1x, float c1y, float x, float y, int steps) {
    const float ax = px, ay = py;
    for (int i = 1; i <= steps; i++) {
      const float t = static_cast<float>(i) / steps, u = 1.f - t;
      const float a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
      line(a * ax + b * c0x + c * c1x + d * x, a * ay + b * c0y + c * c1y + d * y);
    }
  }

  float beyond = 1e12f;   // squared: how far the pieces are that near() left out, or more

  // Only the pieces that matter from y0 to y1. A distance of kNear or less is still
  // exact, and a longer one is never too long.
  static constexpr float kNear = 8.f;
  void near(float y0, float y1, Lines& out) const {
    out.n = 0;
    out.radius = radius;
    out.beyond = beyond;
    const float reach = kNear + radius;
    for (int i = 0; i < n; i++) {
      const Piece& p = piece[i];
      const float gap = greater(lesser(p.y0, p.y1) - y1, y0 - greater(p.y0, p.y1));
      if (gap > reach) out.beyond = lesser(out.beyond, gap * gap);
      else out.piece[out.n++] = p;
    }
  }

  float distance(float x, float y) const {
    float best = beyond;
    bool inside = false;
    for (int i = 0; i < n; i++) {
      const Piece& p = piece[i];
      const float ex = p.x1 - p.x0, ey = p.y1 - p.y0, wx = x - p.x0, wy = y - p.y0;
      const float t = clampf((wx * ex + wy * ey) * p.per_len2, 0.f, 1.f);
      const float dx = wx - ex * t, dy = wy - ey * t;
      best = lesser(best, dx * dx + dy * dy);
      // Even-odd: how many edges are to one side.
      if ((p.y0 > y) != (p.y1 > y) && wx < wy * p.slope) inside = !inside;
    }
    const float d = sqrtf(best);
    return radius > 0.f ? d - radius : inside ? -d : d;
  }
};

inline bool has_lids(EyeShape s) { return s != EyeShape::Cross && s != EyeShape::Arc; }

// The right half: the left one is its mirror, so ask with |x|.
inline Lines eye_outline(EyeShape shape, float w, float h) {
  Lines l;
  switch (shape) {
    case EyeShape::Heart:
      l.move(0, -h * 0.22f);
      l.cubic(w * 0.5f, -h * 0.72f, w * 0.75f, -h * 0.02f, 0, h / 2, 10);
      break;
    case EyeShape::Star:
      for (int i = 0; i <= 5; i++) {
        const float a = 3.14159265f * (i / 5.f - 0.5f), q = i % 2 ? 0.25f : 0.55f;
        const float x = cosf(a) * w * q, y = sinf(a) * h * q;
        if (i) l.line(x, y);
        else l.move(x, y);
      }
      break;
    case EyeShape::Cross:
      l.move(w / 2.6f, -h / 2.6f);
      l.line(0, 0);
      l.line(w / 2.6f, h / 2.6f);
      break;
    case EyeShape::Arc:
      l.move(0, -h * 0.30833f);   // the middle of a curve that goes from side to side
      l.quad(w / 4, -h * 0.30833f, w / 2, h / 3, 8);
      break;
    case EyeShape::Round: break;
  }
  if (!has_lids(shape)) l.radius = greater(3.f, w * 0.085f);
  return l;
}

// ===== the still part =====

// Where one eye is. side: 0 is the left one on the screen, also the only one.
struct EyeBox {
  float cx, cy;          // of the eye when it is open
  float w, full, open;   // full: the height with no blink; open: what is left of it
};
inline EyeBox eye_box(const EyeStyle& e, int side, float open_pct, float gx, float gy) {
  const float k = S * (side ? e.second / 100.f : 1.f);
  EyeBox b;
  b.cx = CX + gx + (e.count == 1 ? 0 : side ? e.gap : -e.gap);
  b.cy = CY + gy + e.y;
  b.w = e.width * k;
  b.full = e.height * k * (e.openness / 100.f);
  b.open = b.full * (open_pct / 100.f);
  if (b.open < 6.f) b.open = 6.f;
  return b;
}

inline void paint_eye(uint16_t* fb, const Emotion& em, int side, float open_pct, float gx, float gy) {
  const EyeStyle& e = em.eye;
  const EyeBox box = eye_box(e, side, open_pct, gx, gy);
  const float eyeW = box.w, open = box.open;
  // A blink closes DOWNWARD — the lower lid stays put and the upper lid comes
  // down to meet it. Shrinking about the centre reads as a squash, not a blink.
  const float cx = box.cx, cy = (box.cy + box.full / 2) - open / 2;
  const float hw = eyeW / 2, hh = open / 2;
  const float r = lesser(eyeW * (e.corner / 100.f), lesser(hh, hw));
  const bool lids = has_lids(e.shape);
  const float browAmt = e.brow != 0 && lids ? open * kBrowDepth : 0.f;
  // The squint must shrink with the eye. As an absolute offset it sat above
  // the shrunken eye mid-blink and removed all of it — happy did not blink,
  // it vanished and reappeared.
  // full can be zero only if a pack asked for a zero-height or zero-openness
  // eye; the parser floors both at 1, and this is the second lock. Dividing
  // here gave lift_px = inf, which pushed every pixel of BOTH eyes out of
  // range and left the panel completely black.
  const float lift_px =
      lids && box.full > 0.f ? e.lift * (eyeW / e.width) * (open / box.full) : 0.f;
  const Lines outline = eye_outline(e.shape, eyeW, open);
  const float angle = (e.count == 1 ? 0 : side ? -e.tilt : e.tilt) * 3.14159265f / 180.f;
  const float co = cosf(angle), si = sinf(angle);

  // A rainbow is painted white here, and coloured later.
  const bool white = em.fill == Fill::Rainbow;
  const float r1 = white ? 255 : em.r, g1 = white ? 255 : em.g, b1 = white ? 255 : em.b;
  const float dark = white ? 1.f : 0.45f;   // never above 1.0: it would clip
  const bool two = em.fill == Fill::Two;
  const float r2 = two ? em.r2 : r1 * dark, g2 = two ? em.g2 : g1 * dark, b2 = two ? em.b2 : b1 * dark;
  const uint16_t glow_col = rgb(static_cast<int>(r1) / 4, static_cast<int>(g1) / 4, static_cast<int>(b1) / 4);
  const float span = open < 1.f ? 1.f : open;

  const float per_span = 1.f / span, per_w = 1.f / eyeW;
  const float gm = 10;  // glow margin
  const float bw = hw * 1.12f + outline.radius, bh = hh * 1.12f + outline.radius;   // the star sticks out
  const float ex = fabsf(co) * bw + fabsf(si) * bh + gm, ey = fabsf(si) * bw + fabsf(co) * bh + gm;
  const int ax = static_cast<int>(clampf(cx - ex, 0, W)), bx = static_cast<int>(clampf(cx + ex, -1, W - 1));
  const int ay = static_cast<int>(clampf(cy - ey, 0, H)), by = static_cast<int>(clampf(cy + ey, -1, H - 1));
  const bool upright = si == 0.f, deep_right = (e.brow > 0) == (side == 0);
  const bool star = e.shape == EyeShape::Star;
  // How much of a pixel the lids leave, above 1 where they are far. The lid cut applies
  // to the GLOW as well as the eye body: a lid that covers the eye covers its halo.
  const auto brow_cut = [&](float lx, float ly) {
    const float t = clampf((lx + hw) * per_w, 0.f, 1.f);
    return ly + hh - browAmt * (deep_right ? t : 1.f - t) + 0.5f;
  };
  const auto lift_cut = [&](float ly) { return hh - lift_px - ly + 0.5f; };

  Lines row_lines;
  for (int y = ay; y <= by; y++) {
    const float sy = y + 0.5f - cy;
    uint16_t shade[4];   // the dither repeats every four pixels
    const auto shade_at = [&](int x, float ly) {
      if (white) return static_cast<uint16_t>(0xFFFF);
      const float t = clampf((ly + hh) * per_span, 0.f, 1.f);
      return rgb_dither(x, y, r1 + (r2 - r1) * t, g1 + (g2 - g1) * t, b1 + (b2 - b1) * t);
    };
    if (upright)
      for (int i = 0; i < 4; i++) shade[i] = shade_at(i, sy);
    const auto colour = [&](int x, float ly) { return upright ? shade[x & 3] : shade_at(x, ly); };

    // One pixel at `d` from the edge.
    const auto pixel = [&](int x, float lx, float ly, float d) {
      float cut = 1.f;
      if (browAmt > 0.f) cut *= clampf(brow_cut(lx, ly), 0.f, 1.f);
      if (lift_px > 0.f) cut *= clampf(lift_cut(ly), 0.f, 1.f);
      if (cut <= 0.f) return;
      const float ecov = clampf(0.5f - d, 0.f, 1.f) * cut;
      if (ecov >= 0.999f) return put_at(fb, x, y, to_store(colour(x, ly)));
      const float gcov = clampf((7.f - d) * (1.f / 7.f), 0.f, 1.f) * 0.5f * cut;
      if (gcov > 0.f) blend_at(fb, x, y, glow_col, gcov);
      if (ecov > 0.f) blend_at(fb, x, y, colour(x, ly), ecov);
    };

    if (e.shape != EyeShape::Round) {
      const float a = co * sy - si * (ax + 0.5f - cx), b = co * sy - si * (bx + 0.5f - cx);
      outline.near(lesser(a, b), greater(a, b), row_lines);
    }
    for (int x = ax; x <= bx;) {
      const float sx = x + 0.5f - cx;
      const float lx = co * sx + si * sy, ly = co * sy - si * sx;   // in the eye's own axes
      const float d = e.shape == EyeShape::Round ? round_box(lx, ly, hw, hh, r) : row_lines.distance(fabsf(lx), ly);
      // A distance changes by one per pixel at most, so one far from the edge is good
      // for the next pixels of its row too.
      if (d > 7.f) {
        x += std::max(1, static_cast<int>(ceilf(d - 7.f)));
        continue;
      }
      if (d > -0.5f) {
        pixel(x++, lx, ly, d);
        continue;
      }
      int end = x + 1 + static_cast<int>(-0.5f - d);
      // One that stands upright has no hole in its row: as far as this one is mirrored.
      if (upright && e.shape == EyeShape::Round) end = std::max(end, static_cast<int>(floorf(cx - sx - 0.5f)) + 1);
      end = std::min(end, bx + 1);

      // The lids are straight, so the ends of the run say it for all of it. Not in a star,
      // whose tips are out of its box, where the lid is level.
      const float lx1 = lx + co * (end - 1 - x), ly1 = ly - si * (end - 1 - x);
      const float brow0 = browAmt > 0.f ? brow_cut(lx, ly) : 1.f, brow1 = browAmt > 0.f ? brow_cut(lx1, ly1) : 1.f;
      const float lift0 = lift_px > 0.f ? lift_cut(ly) : 1.f, lift1 = lift_px > 0.f ? lift_cut(ly1) : 1.f;
      if (!star && ((brow0 <= 0.f && brow1 <= 0.f) || (lift0 <= 0.f && lift1 <= 0.f))) {
        x = end;
      } else if (!star && brow0 >= 1.f && brow1 >= 1.f && lift0 >= 1.f && lift1 >= 1.f) {
        uint16_t* row = &fb[y * W];
        if (upright) {
          uint16_t stored[4];
          for (int i = 0; i < 4; i++) stored[i] = to_store(shade[i]);
          for (; x < end; x++) row[x] = stored[x & 3];
        } else if (!has_lids(e.shape)) {   // shut, its lines are thicker than its box, where the colour stops
          for (float at = ly; x < end; x++, at -= si) row[x] = to_store(shade_at(x, at));
        } else {
          // The colour goes in a line along the row: whole numbers, 16 bits of fraction.
          const float t = (ly + hh) * per_span * 65536.f, dt = -si * per_span * 65536.f;
          int r = static_cast<int>(r1 * 65536.f + (r2 - r1) * t), g = static_cast<int>(g1 * 65536.f + (g2 - g1) * t);
          int b = static_cast<int>(b1 * 65536.f + (b2 - b1) * t);
          const int dr = static_cast<int>((r2 - r1) * dt), dg = static_cast<int>((g2 - g1) * dt);
          const int db = static_cast<int>((b2 - b1) * dt);
          for (; x < end; x++, r += dr, g += dg, b += db) {
            const int n = kBayer[((y & 3) << 2) | (x & 3)] * 2 - 15;   // as rgb_dither(): 1/30 of it, times 12 and 6
            row[x] = to_store(rgb(std::clamp((r + n * 26214) >> 16, 0, 255), std::clamp((g + n * 13107) >> 16, 0, 255),
                                  std::clamp((b + n * 26214) >> 16, 0, 255)));
          }
        }
      } else {
        for (int i = 0; x < end; x++, i++) pixel(x, lx + co * i, ly - si * i, -1.f);
      }
    }
  }
}

// The first row under the eyes.
inline float under_eyes(const EyeStyle& e) { return CY + e.y + e.height * S / 2 + 20; }

inline float mouth_y(const EyeStyle& e) { return lesser(under_eyes(e) + 6, H - 28); }

inline void paint_mouth(uint16_t* fb, const Emotion& em, float gx, float gy) {
  if (em.mouth == Mouth::None) return;
  const float cx = CX + gx, cy = mouth_y(em.eye) + gy;
  const uint16_t col = em.fill == Fill::Rainbow ? 0xFFFF : rgb(em.r, em.g, em.b);
  Lines l;
  l.radius = 2.5f;
  switch (em.mouth) {
    case Mouth::Smile: l.move(-18, -3); l.quad(0, 16, 18, -3, 10); break;
    case Mouth::Sad: l.move(-16, 7); l.quad(0, -10, 16, 7, 10); break;
    case Mouth::Flat: l.move(-15, 0); l.line(15, 0); break;
    case Mouth::Cat:
      l.move(-17, -2);
      l.quad(-9, 12, 0, -3, 8);
      l.quad(9, 12, 17, -2, 8);
      break;
    case Mouth::Teeth:   // the gaps between them
      l.radius = 1.25f;
      for (const float x : {-12.f, 0.f, 12.f}) { l.move(x, -8); l.line(x, 10); }
      break;
    case Mouth::Open: case Mouth::None: break;
  }
  Lines row;
  int known = -1, clear_to = 0;   // the row that `row` is for, and what is empty in it
  each_pixel(cx - 28, cy - 14, cx + 28, cy + 18, [&](int x, int y) {
    const float lx = x + 0.5f - cx, ly = y + 0.5f - cy;
    if (y != known) {
      known = y;
      clear_to = 0;
      l.near(ly, ly, row);
    }
    float cov;
    if (em.mouth == Mouth::Open) {
      cov = clampf((1.f - sqrtf(lx * lx / 81.f + (ly - 2) * (ly - 2) / 121.f)) * 9.f + 0.5f, 0.f, 1.f);
    } else if (em.mouth == Mouth::Teeth) {
      cov = clampf(0.5f - round_box(lx, ly - 1, 24, 9, 6), 0.f, 1.f);
      if (cov > 0.f) cov *= clampf(0.5f + row.distance(lx, ly), 0.f, 1.f);
    } else {
      if (x < clear_to) return;
      const float d = row.distance(lx, ly);
      if (d > 0.5f) {
        clear_to = x + static_cast<int>(ceilf(d - 0.5f));
        return;
      }
      cov = 0.5f - lesser(greater(d, -0.5f), 0.5f);
    }
    blend_at(fb, x, y, col, cov);
  });
}

// Onto black, which paint_live() takes for empty.
inline void paint_still(uint16_t* fb, const Emotion& em, float open_pct, float gx, float gy) {
  for (int side = 0; side < (em.eye.count == 1 ? 1 : 2); side++)
    paint_eye(fb, em, side, open_pct, gx, gy);
  paint_mouth(fb, em, gx, gy);
}

// ===== the live part =====

// hsl(turn, 95%, 60%), with turn in 0..1 and beyond.
struct Tint { uint8_t r, g, b; };
inline Tint rainbow(float turn) {
  const float h = (turn - floorf(turn)) * 6.f;
  const auto channel = [h](float at) {
    float d = fabsf(h - at);
    if (d > 3.f) d = 6.f - d;                       // around the wheel
    return static_cast<uint8_t>(56.f + 194.f * clampf(2.f - d, 0.f, 1.f));
  };
  return {channel(0.f), channel(2.f), channel(4.f)};
}

// Whether it has to be painted again when nothing else changed.
inline bool moves(const Emotion& em) { return em.fill == Fill::Rainbow && em.flow; }

// Where the moving rainbow is, 0..1. The ring's goes with it.
inline float rainbow_turn(int64_t us) { return (us / 1000 % 14400) / 14400.f; }

// Where the cheeks are, from the middle of the face to each one.
inline float cheeks_x(const EyeStyle& e) { return (e.count == 1 || e.gap < 30 ? 30 : e.gap) + 30; }

// Whole pixels, with x1 and y1 out of it.
struct Box {
  int x0, y0, x1, y1;
  bool empty() const { return x0 >= x1 || y0 >= y1; }
  Box with(const Box& o) const {
    if (empty()) return o;
    if (o.empty()) return *this;
    return {std::min(x0, o.x0), std::min(y0, o.y0), std::max(x1, o.x1), std::max(y1, o.y1)};
  }
  // Whether it goes further from the centre of the screen than that.
  bool reaches(int radius) const {
    const int dx = std::max(CX - x0, x1 - CX), dy = std::max(CY - y0, y1 - CY);
    return !empty() && dx * dx + dy * dy > radius * radius;
  }
};

// Everything a face draws is in here, for any opening.
inline Box face_box(const Emotion& em, float gx, float gy) {
  const EyeStyle& e = em.eye;
  float x0 = W, y0 = H, x1 = 0, y1 = 0;
  const auto add = [&](float cx, float cy, float hw, float hh) {
    x0 = lesser(x0, cx - hw), x1 = greater(x1, cx + hw);
    y0 = lesser(y0, cy - hh), y1 = greater(y1, cy + hh);
  };
  for (int side = 0; side < (e.count == 1 ? 1 : 2); side++) {
    const EyeBox b = eye_box(e, side, 100, gx, gy);
    // paint_eye() has the margins: 12% and the thickness of its lines, then the glow.
    // Shut, it is never under 6 px, and lower by half of that.
    const float line = has_lids(e.shape) ? 0.f : greater(3.f, b.w * 0.085f);
    const float hw = b.w * 0.56f + line, hh = greater(b.full, 6.f) * 0.56f + line;
    const float a = e.count == 1 ? 0.f : e.tilt * 3.14159265f / 180.f;
    const float co = fabsf(cosf(a)), si = fabsf(sinf(a));
    // A blink moves its centre down by half of what it closes: tilted, that can be further
    // than the open eye goes.
    add(b.cx, b.cy, co * hw + si * hh + 10, si * hw + greater(co * hh, b.full / 2 + 0.12f * co * 6 + line) + 13);
  }
  if (em.mouth != Mouth::None) add(CX + gx, mouth_y(e) + gy + 2, 29, 17);
  if (em.cheeks) add(CX + gx, under_eyes(e) - 4 + gy, cheeks_x(e) + 15, 10);
  return {static_cast<int>(clampf(floorf(x0), 0, W)), static_cast<int>(clampf(floorf(y0), 0, H)),
          static_cast<int>(clampf(ceilf(x1) + 1, 0, W)), static_cast<int>(clampf(ceilf(y1) + 1, 0, H))};
}

inline void paint_live(uint16_t* fb, const Emotion& em, float open_pct, float gx, float gy, float turn) {
  if (em.fill == Fill::Rainbow) {
    const Box all = face_box(em, gx, gy);
    Tint tint[W];
    for (int x = all.x0; x < all.x1; x++) tint[x] = rainbow((x - CX) / 200.f + (em.flow ? turn : 0.f));
    for (int y = all.y0; y < all.y1; y++) {
      uint16_t* row = &fb[y * W];
      for (int x = all.x0; x < all.x1; x++) {
        if (!row[x]) continue;
        const int v = ((from_store(row[x]) >> 5) & 0x3F) + 1;   // it was grey: green has the most bits
        row[x] = to_store(rgb(tint[x].r * v >> 6, tint[x].g * v >> 6, tint[x].b * v >> 6));
      }
    }
  }

  if (em.cheeks) {
    const float cy = under_eyes(em.eye) - 4 + gy;
    const float apart = cheeks_x(em.eye);
    for (const float cx : {CX - apart + gx, CX + apart + gx})
      each_pixel(cx - 14, cy - 9, cx + 14, cy + 9, [&](int x, int y) {
        const float lx = (x + 0.5f - cx) / 13.f, ly = (y + 0.5f - cy) / 8.f;
        const float cov = clampf((1.f - sqrtf(lx * lx + ly * ly)) * 8.f + 0.5f, 0.f, 1.f);
        blend_at(fb, x, y, rgb(0xFF, 0x6F, 0x91), cov * 0.4f);
      });
  }

  if (em.pupil == Pupil::None || !has_lids(em.eye.shape)) return;
  for (int side = 0; side < (em.eye.count == 1 ? 1 : 2); side++) {
    const EyeBox b = eye_box(em.eye, side, open_pct, gx, gy);
    const float q = lesser(b.w, b.full) * em.pupil_size / 100.f;
    const float rx = greater(1.f, em.pupil == Pupil::Slit ? q * 0.2f : q / 2);
    const float ry = greater(1.f, em.pupil == Pupil::Slit ? b.full * 0.42f : q / 2);
    // It goes further than the eye does, and never out of it.
    const float mx = greater(0.f, b.w / 2 - rx), my = greater(0.f, b.full / 2 - ry);
    const float cx = b.cx + clampf(gx * 0.9f, -mx, mx), cy = b.cy + clampf(gy * 0.9f, -my, my);
    // A root for each pixel of a big pupil costs more than the push to the panel,
    // so only its edge has one.
    const float edge = lesser(rx, ry), kx = 1.f / (rx * rx), ky = 1.f / (ry * ry);
    const float solid = edge > 0.5f ? (1.f - 0.5f / edge) * (1.f - 0.5f / edge) : 0.f;
    const float none = (1.f + 0.5f / edge) * (1.f + 0.5f / edge);
    const uint16_t dark = rgb(11, 13, 14);
    const float sx = cx - q * 0.16f, sy = cy - q * 0.18f, sr = q * 0.13f;
    each_pixel(cx - rx - 1, cy - ry - 1, cx + rx + 1, cy + ry + 1, [&](int x, int y) {
      uint16_t& p = fb[y * W + x];
      if (!p) return;                               // the lids are black
      const float lx = x + 0.5f - cx, ly = y + 0.5f - cy;
      const float far = lx * lx * kx + ly * ly * ky;
      if (far >= none) return;
      p = to_store(far <= solid ? dark
                                : blend565(from_store(p), dark, clampf((1.f - sqrtf(far)) * edge + 0.5f, 0.f, 1.f)));
      if (em.pupil != Pupil::Shine) return;
      const float dx = x + 0.5f - sx, dy = y + 0.5f - sy;
      if (fabsf(dx) > sr + 1 || fabsf(dy) > sr + 1) return;
      blend_at(fb, x, y, 0xFFFF, clampf(sr - sqrtf(dx * dx + dy * dy) + 0.5f, 0.f, 1.f));
    });
  }
}

}  // namespace facepaint
}  // namespace buddy
