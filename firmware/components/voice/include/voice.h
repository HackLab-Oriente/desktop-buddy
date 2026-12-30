#pragma once
// Voice: the ears and the mouth. Hold the button and talk, say the wake word and go
// on (BUDDY_WAKE_WORD), or go on after an answer (follow_up.h); what was understood goes to the brain as a question of the
// owner, and every speech.say comes out of the speaker, unless
// VoiceConfig::aloud says no.
//
// Consumes: speech.say      (the words to say out loud)
//           config.changed  (another sound of voice.cues: it is heard once)
// Emits:    voice.listening (the microphone is open for somebody)
//           voice.thinking  (they are done: the wait begins)
//           voice.idle      (it ended with nothing to ask) and then, unless
//                           it was without the button and nobody talked, or after an
//                           answer and there were no words,
//           voice.error     (payload: why, one of the reasons below)
//
// A sentence that could not be SPOKEN is only logged. It is already on the
// screen, and a pack answers voice.error with another sentence, which would
// fail the same way for ever.
//
// Half-duplex in hardware: the amplifier is shut down whenever the microphone
// is open, and the I2S port is rebuilt on every change of direction. So it does not
// hear the wake word while it talks: to cut in there is the button.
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
  // For speaking only: the owner's voice, if `voice` is one that the pack asks for. It
  // takes over when the provider refuses that one. Empty: there is no other.
  std::string own_voice = {};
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
  // A sentence was sent whole to the speaker: whether to listen after it, without the
  // button. Only for the answer to the last of those questions, or a reflex that
  // talks would open the microphone too.
  bool (*goes_on)(const std::string& said);
  // Which sounds say when it listens after an answer, and when it no longer does: one of
  // chirp.h, or "off".
  std::string (*cues)();
  // Whether what it says has a sound. A voice_notice() always does.
  bool (*aloud)();
  // Not all of this could be said, and nobody cut in: whoever hid the words shows them.
  void (*unsaid)(const std::string& text);
  // How loud every 32 ms is while it listens, in dBFS. It must return at once,
  // and not write to flash either.
  void (*level)(float dbfs);
  // The voice of the buddy: on from before the first sound comes until the last of it,
  // however it ends. And how loud each piece is. As quick as the one above.
  void (*voice_on)(bool on);
  void (*voice_level)(float dbfs);
};

// False when there is no audio: bad pins, no PSRAM, no memory. Optional
// hardware must not cost the creature its face.
bool voice_start(const VoiceConfig& cfg);

// A sentence that must not be lost, like the end of a countdown: it waits for
// whoever is talking, and goes before other sentences. face_notice() shows it.
// Several together are cut at 400 bytes. The hours of silence, when there are any, are not
// for these: the owner asked for them. From any task; nothing happens without audio.
void voice_notice(const std::string& text);

// Why the last sentence was not said, in the same words, or "no_audio" if
// voice_start() failed or the amplifier could not be opened. Null when all is well. For the settings page and not an
// event: a pack that answered it with another sentence would never stop.
const char* voice_problem();

// The provider refused the voice of the pack a while ago, and the owner's is in its
// place. For the settings page.
bool voice_pack_refused();

}  // namespace buddy
