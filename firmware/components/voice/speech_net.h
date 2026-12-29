#pragma once
// The conversation with the speech providers. Everything here blocks, and is
// called from one task, except speak_soon() and speak_keep(), which have another.
// Private to voice.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

#include "voice.h"

namespace buddy {

// A recording that may still be growing.
struct Recording {
  const int16_t* pcm;
  // How many samples there are now, and whether those are all.
  std::function<size_t(bool* done)> frames;
  // The owner is talking again: whatever this was, nobody wants it.
  std::function<bool()> stale;
};

// Sends the recording while it is being made, so that the connection and the
// upload are done by the time the button is up. Nothing on failure, with the
// reason, or without one if it went stale.
std::optional<std::string> hear(const SpeechAccess& access, const Recording& recording,
                                const char** reason);

// Call it once, before anything else. The WebSocket of ESP-IDF logs its whole
// request when it cannot send it, and the key is in there.
void silence_key_log();

int speech_rate(SpeechProvider provider);

// Little-endian 16-bit mono at speech_rate(), in pieces of any size. Return
// false to stop. Also called with nothing while there is a wait, to ask.
using SpeechSink = std::function<bool(const uint8_t*, size_t)>;

// Connects now, for a sentence that is about to come: speak() waits for it if it is
// not done. It costs nothing to the owner, only what is said is paid. True if there
// is a connection open, which can be the one of the sentence before.
bool speak_soon(const SpeechAccess& access);
// Call it every few seconds: it answers the pings of the connection that waits, and
// closes it when nobody has talked for a while.
void speak_keep();

// Null when all of it was said, or it was stopped; otherwise the reason.
const char* speak(const SpeechAccess& access, const std::string& text, const SpeechSink& sink);

}  // namespace buddy
