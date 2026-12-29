#pragma once
// Text that goes into a request to an API, which refuses it whole when it is not UTF-8.

#include <cstddef>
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

}  // namespace buddy
