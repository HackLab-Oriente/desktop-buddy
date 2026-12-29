#pragma once
// Text that goes into a request to an API, which refuses it whole when it is not UTF-8.

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace buddy {

// Strict: no overlong forms, no surrogates, nothing past U+10FFFF.
inline bool utf8_ok(std::string_view s) {
  for (size_t i = 0; i < s.size();) {
    const unsigned char c = s[i++];
    if (c < 0x80) continue;
    int more;
    unsigned char lo = 0x80, hi = 0xBF;   // range of the second byte
    if (c >= 0xC2 && c <= 0xDF) more = 1;
    else if (c >= 0xE0 && c <= 0xEF) {
      more = 2;
      if (c == 0xE0) lo = 0xA0;
      if (c == 0xED) hi = 0x9F;
    } else if (c >= 0xF0 && c <= 0xF4) {
      more = 3;
      if (c == 0xF0) lo = 0x90;
      if (c == 0xF4) hi = 0x8F;
    } else return false;
    for (; more > 0; more--, lo = 0x80, hi = 0xBF) {
      if (i >= s.size()) return false;
      const unsigned char d = s[i++];
      if (d < lo || d > hi) return false;
    }
  }
  return true;
}

inline std::string_view trimmed(std::string_view s) {
  const size_t from = s.find_first_not_of(" \t\r\n");
  return from == std::string_view::npos ? std::string_view()
                                        : s.substr(from, s.find_last_not_of(" \t\r\n") - from + 1);
}

// One line of real text. Anything else would be refused by the API with every
// question there is, or would look like another line where it is kept.
inline bool plain_line(std::string_view s, size_t max) {
  if (s.empty() || s.size() > max || !utf8_ok(s)) return false;
  for (const unsigned char c : s)
    if (c < 0x20 || c == 0x7F) return false;
  return true;
}

// The digits at the beginning of a line, nine at most, taken out of it.
inline bool take_number(std::string_view* line, uint32_t* out) {
  size_t i = 0;
  uint32_t n = 0;
  for (; i < line->size() && i < 9 && (*line)[i] >= '0' && (*line)[i] <= '9'; i++)
    n = n * 10 + static_cast<uint32_t>((*line)[i] - '0');
  line->remove_prefix(i);
  *out = n;
  return i > 0;
}

}  // namespace buddy
