#pragma once
// The wake word engine: Espressif's WakeNet, always listening on the chip.
// Private to voice, which owns the microphone.
#include <cstddef>
#include <cstdint>

#include "sdkconfig.h"

namespace buddy {

#if CONFIG_BUDDY_WAKE_WORD
// Loads the model from its partition, to listen in pieces of `samples` at 16 kHz.
// Call it from a task whose stack is in internal RAM. False when there is no
// usable model or no memory.
bool wake_start(size_t samples);

// The next piece. True when it completes the wake word.
bool wake_heard(const int16_t* pcm);

// Forgets what it was hearing, after a gap in the audio.
void wake_reset();
#else
inline bool wake_start(size_t) { return false; }
inline bool wake_heard(const int16_t*) { return false; }
inline void wake_reset() {}
#endif

}  // namespace buddy
