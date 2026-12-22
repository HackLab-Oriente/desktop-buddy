#pragma once
// From "what the reader saw on this poll" to "a card arrived / a card left".
// No ESP-IDF headers, so it runs in host_test/test_nfc_presence.cpp.
//
// The registry promises that a card left on the reader does not repeat events,
// and three things get in the way:
//   - A single missed poll is RF noise, not a departure.
//   - With two cards in a wallet the reader may answer with either one.
//   - Phones and some bank cards make up a new UID every time they power up,
//     and the driver cuts the field between polls.
// So the card that is there leaves only after three polls (~700 ms) without
// it, whether the reader saw nothing or something else, and all made-up UIDs
// count as the same card.
#include <cstring>

namespace buddy {

class NfcPresence {
 public:
  struct Step {
    bool gone;      // publish nfc.gone, and first when both are set
    bool arrived;   // publish nfc.tag
  };

  // `uid` is the hex string of the card on the reader, or nullptr for none.
  Step update(const char* uid) {
    if (current_[0]) {
      if (uid && same(uid, current_)) {
        misses_ = 0;
        return {false, false};
      }
      if (++misses_ < 3) return {false, false};
    }
    const bool gone = lost();
    if (!uid) return {gone, false};
    strncpy(current_, uid, sizeof current_ - 1);
    return {gone, true};
  }

  // Forget the card. True when there was one, so nfc.gone is due.
  bool lost() {
    const bool had = current_[0] != '\0';
    memset(current_, 0, sizeof current_);
    misses_ = 0;
    return had;
  }

 private:
  // ISO 14443-3 keeps 4-byte UIDs that start with 08 for the made-up ones.
  static bool random_id(const char* uid) {
    return strlen(uid) == 8 && strncmp(uid, "08", 2) == 0;
  }
  static bool same(const char* a, const char* b) {
    return strcmp(a, b) == 0 || (random_id(a) && random_id(b));
  }

  char current_[16] = {0};                 // 14 hex digits and the NUL
  int misses_ = 0;
};

}  // namespace buddy
