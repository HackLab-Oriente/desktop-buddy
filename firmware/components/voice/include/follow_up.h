#pragma once
// Whether the buddy listens again after an answer, without the button or the wake word.
// Apart from the hardware so that host_test/test_talk_gate.cpp can.

#include <string>

namespace buddy {

// The end of a question, whatever signs come after the mark: "?!", "?)", a quote, an
// emoji.
inline bool ends_asking(const std::string& said) {
  for (size_t i = said.size(); i-- > 0;) {
    const unsigned char c = static_cast<unsigned char>(said[i]);
    if (c == '?') return true;
    if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) return false;
    // The first byte of a longer one. Signs begin with these, and letters with others.
    if (c >= 0xC0 && c != 0xC2 && c != 0xE2 && c != 0xEF && c < 0xF0) return false;
  }
  return false;
}

// `when` is voice.follow_up in the settings: always, question or off. `waits` is what
// Claude says of its own words, and a question at the end is one whatever it says.
inline bool follows_up(const std::string& when, const std::string& said, bool waits) {
  return when == "always" || (when == "question" && (waits || ends_asking(said)));
}

}  // namespace buddy
