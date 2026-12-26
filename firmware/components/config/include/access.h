#pragma once
// What a browser has to show before it changes anything here, in the mode the
// owner chose (docs/config-api.md). The rules are in access_gate.h.
//
// None of this goes through the bus. Packs hear every event, and a reflex that
// floods the queue would keep the PIN off the screen, which is what the owner
// needs to replace that reflex.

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
PinAnswer access_show_pin();

// The six digits to show now, or empty. The face asks in every pass.
std::string access_pin();

// `token` is only set when it answers kIn.
LoginAnswer access_login(const std::string& typed, std::string* token);

// Everyone has to come in again. config_apply() calls it when the mode or the
// password change.
void access_revoke();

}  // namespace buddy
