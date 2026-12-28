#pragma once
// Letters on the panel. Header-only and free of ESP dependencies, like face_paint.h,
// so that the host tests lay out and draw the real thing under sanitizers.
//
// The faces are in face_font.h, which tools/make_font.py writes.
#include "face_paint.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace buddy {
namespace facetext {

struct Glyph {
  uint32_t at;        // its first byte in alpha
  uint8_t w, h;
  uint8_t advance;
  int8_t dx, dy;      // from the pen, on the baseline, to its top left
};
struct Face {
  const uint8_t* alpha;   // 4 bits per pixel, the first in the high half
  const Glyph* glyphs;
  uint16_t first, last;
  int cap;                // how tall a capital is
  int pitch;              // from one line to the next
};

// The next character of a string, and past it. 0 at the end. What is not UTF-8 comes
// out as itself, one byte at a time: it never reads past the end.
inline uint32_t next_char(const char*& p, const char* end) {
  if (p == end) return 0;
  const unsigned char c = static_cast<unsigned char>(*p++);
  if ((c & 0xE0) == 0xC0 && p != end && (static_cast<unsigned char>(*p) & 0xC0) == 0x80)
    return (c & 0x1Fu) << 6 | (static_cast<unsigned char>(*p++) & 0x3Fu);
  return c;
}

inline const Glyph* glyph(const Face& face, uint32_t c) {
  return c < face.first || c > face.last ? nullptr : &face.glyphs[c - face.first];
}

inline int width(const Face& face, const std::string& text) {
  int w = 0;
  const char *p = text.data(), *end = p + text.size();
  while (p != end)
    if (const Glyph* g = glyph(face, next_char(p, end))) w += g->advance;
  return w;
}

// Centred on cx, with its capitals centred on cy.
inline void draw(uint16_t* fb, const Face& face, const std::string& text, int cx, int cy, uint16_t color) {
  int x = cx - width(face, text) / 2;
  const int baseline = cy + face.cap / 2;
  const char *p = text.data(), *end = p + text.size();
  while (p != end) {
    const Glyph* g = glyph(face, next_char(p, end));
    if (!g) continue;
    for (int i = 0; i < g->w * g->h; i++) {
      const uint8_t two = face.alpha[g->at + i / 2];
      const int a = i % 2 ? two & 15 : two >> 4;
      if (a) facepaint::blend_at(fb, x + g->dx + i % g->w, baseline + g->dy + i / g->w, color, a / 15.f);
    }
    x += g->advance;
  }
}

// How wide line i of n can be on a round panel, with a margin.
inline int room(const Face& face, int i, int n) {
  constexpr float kRadius = 112;
  const float top = (i - n / 2.f) * face.pitch;
  const float far = fmaxf(fabsf(top), fabsf(top + face.pitch));
  return far >= kRadius ? 0 : static_cast<int>(2 * sqrtf(kRadius * kRadius - far * far));
}

// The text in exactly n lines, or false if it does not fit: then what is left at the
// end is missing. With `cut`, a word too long for any line goes on in the next one.
inline bool wrap(const Face& face, const std::string& text, int n, bool cut, std::vector<std::string>* out) {
  out->clear();
  size_t at = 0;
  for (int i = 0; i < n; i++) {
    const int max = room(face, i, n);
    std::string line;
    for (;;) {
      while (at < text.size() && text[at] == ' ') at++;
      if (at == text.size()) break;
      const std::string word = text.substr(at, text.find(' ', at) - at);
      const std::string longer = line.empty() ? word : line + ' ' + word;
      if (width(face, longer) <= max) {
        line = longer;
        at += word.size();
        continue;
      }
      if (!line.empty()) break;
      if (!cut) return false;
      if (width(face, word) <= room(face, n / 2, n)) break;   // there is a wider line
      const char *p = word.data(), *end = p + word.size();
      const char* fits = p;
      while (p != end) {
        next_char(p, end);
        if (width(face, std::string(word.data(), p)) > max) break;
        fits = p;
      }
      line.assign(word.data(), fits);
      at += line.size();
      break;
    }
    out->push_back(line);
  }
  while (at < text.size() && text[at] == ' ') at++;
  return at == text.size();
}

// The text in the biggest of the faces that holds all of it, in as few lines as it
// takes. They go from big to small.
inline const Face* fit(const std::string& text, const std::vector<const Face*>& faces,
                       std::vector<std::string>* lines) {
  for (const Face* face : faces)
    for (int n = 1; room(*face, 0, n) > 0; n++)
      if (wrap(*face, text, n, false, lines)) return face;
  const Face& last = *faces.back();
  for (int n = 1; room(last, 0, n) > 0 && !wrap(last, text, n, true, lines);) n++;
  return &last;
}

}  // namespace facetext
}  // namespace buddy
