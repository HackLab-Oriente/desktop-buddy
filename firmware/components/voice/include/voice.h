#pragma once
// Voice: the ears and the mouth. Hold the button and talk; what was understood
// goes to the brain as a question of the owner, and every speech.say comes out
// of the speaker. If the owner wants it, after each answer the microphone stays open
// for some seconds, to go on without the button.
//
// Consumes: speech.say      (the words to say out loud)
// Emits:    voice.listening (the microphone is open for the owner)
//           voice.thinking  (they are done: the wait begins)
//           voice.idle      (it ended with nothing to ask)
//           voice.error     (after it, unless nobody talked without the button.
//                            payload: why, one of the reasons below)
//
// A sentence that could not be SPOKEN is only logged. It is already on the
// screen, and a pack answers voice.error with another sentence, which would
// fail the same way for ever.
//
// Half-duplex in hardware: the amplifier is shut down whenever the microphone
// is open, and the I2S port is rebuilt on every change of direction.
//
// Recordings stay in RAM. Neither they nor what was understood go on the bus,
// which every pack can read.

#include <string>

namespace buddy {

// The same words as brain_error and a few more, so that a pack handles both alike.
namespace voice_error {
constexpr char kOffline[] = "offline";
constexpr char kNoKey[] = "no_key";
constexpr char kAuth[] = "auth";
constexpr char kRateLimit[] = "rate_limit";
constexpr char kPlan[] = "plan";         // no credit left, or not in what is paid for
constexpr char kTimeout[] = "timeout";
constexpr char kBadReply[] = "bad_reply";
constexpr char kUnheard[] = "unheard";   // it worked, and there were no words
}  // namespace voice_error

struct VoicePins {
  int bclk, ws, din, dout, amp_sd, ptt;
};

enum class SpeechProvider { kElevenLabs, kOpenAi };

struct SpeechAccess {
  SpeechProvider provider;
  std::string api_key;   // empty: never configured
  std::string voice;     // for speaking only
  std::string language;  // for hearing only: two letters like "es", or empty to guess it
};

struct VoiceConfig {
  VoicePins pins;
  // Asked on every turn, so that what the owner saves is used on the next one.
  // Called from a task of ours.
  SpeechAccess (*hearing)();
  SpeechAccess (*speaking)();
  bool (*online)();
  // What was understood. A call and not an event, see brain_ask_owner(). It must
  // return soon and not write to flash: the stack it runs on is in PSRAM. Whoever
  // takes it ends the wait, with a brain.* event: voice says no more of that turn.
  void (*ask)(const std::string& text);
  // Whether these words answer the last of those. Only then is it listened for more:
  // a reflex says things too.
  bool (*is_answer)(const std::string& text);
  // Whether the owner wants to go on without the button.
  bool (*follow_up)();
};

// False when there is no audio: bad pins, no PSRAM, no memory. Optional
// hardware must not cost the creature its face.
bool voice_start(const VoiceConfig& cfg);

// A sentence that must not be lost, like the end of a countdown: it waits for
// whoever is talking, and goes before other sentences. face_notice() shows it.
// From any task; nothing happens without audio.
void voice_notice(const std::string& text);

// Why the last sentence was not said, in the same words, or "no_audio" if
// voice_start() failed or the amplifier could not be opened. Null when all is well. For the settings page and not an
// event: a pack that answered it with another sentence would never stop.
const char* voice_problem();

}  // namespace buddy
