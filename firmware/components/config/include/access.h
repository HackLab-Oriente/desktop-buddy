#pragma once
// What a browser has to show before it changes anything here, in the mode the
// owner chose (docs/config-api.md). The rules are in access_gate.h.
//
// Emits: config.pin (—), the PIN appeared or went away. Never which one: packs
//        hear every event. The face asks access_pin().

#include <cstdint>
#include <string>

#include "access_gate.h"
#include "config.h"

namespace buddy {

enum class AccessMode { kNone, kPin, kPassword };

// Anything that is not clearly one of the other two is kPin, a password mode
// without a password included.
AccessMode access_mode(const Config& config);

// All of these are safe from any task.

// May whoever shows this token change things? Always, in mode "none".
bool access_granted(const std::string& token);

// Puts a PIN on the screen, and in the serial log for a board without one.
// False after too many wrong guesses.
bool access_show_pin();

struct ScreenPin {
  std::string digits;   // empty: none
  int64_t ms_left = 0;
};
ScreenPin access_pin();

// `token` is only set when it answers kIn.
LoginAnswer access_login(const std::string& typed, std::string* token);

// Everyone has to come in again.
void access_revoke();

}  // namespace buddy
