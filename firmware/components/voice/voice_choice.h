#pragma once
// Which voice a sentence is said with: the one the pack asks for, or the owner's when
// the provider will not say it with that one. A pack is shared, and a voice of
// ElevenLabs belongs to an account: in another it can be missing, or not be in its plan.
//
// No locks and no clock of its own, so that it is tested on the host. Private to voice.

#include <cstdint>
#include <cstring>
#include <string>

#include "voice.h"

namespace buddy {

class VoiceChoice {
 public:
  // After a refusal the pack's voice rests this long: asking every time would put a
  // failed request before every sentence. Not for ever, because the plan can change
  // and a provider has bad moments.
  static constexpr int64_t kRestMs = 10 * 60 * 1000;

  // The access to use now, with the voice already decided.
  SpeechAccess pick(SpeechAccess access, int64_t now_ms) const {
    if (resting(access, now_ms)) access.voice = access.own_voice;
    return access;
  }

  // Whether to say it again with the owner's voice. `sounded`: some of it was already
  // heard, or paid. Without network, or with a bad key, the other voice fails the same.
  static bool try_own(const SpeechAccess& used, const char* reason, bool sounded) {
    return reason && !sounded && !used.own_voice.empty() && used.own_voice != used.voice &&
           (!strcmp(reason, voice_error::kPlan) || !strcmp(reason, voice_error::kBadReply));
  }

  // The owner's voice worked right after this one did not, so it was the voice.
  void refused(const SpeechAccess& used, int64_t now_ms) {
    voice_ = used.voice;
    until_ms_ = now_ms + kRestMs;
  }

  bool resting(const SpeechAccess& access, int64_t now_ms) const {
    return !access.own_voice.empty() && access.voice == voice_ && now_ms < until_ms_;
  }

 private:
  std::string voice_;
  int64_t until_ms_ = 0;
};

}  // namespace buddy
