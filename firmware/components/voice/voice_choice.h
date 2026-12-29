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

  // The provider answered that it will not. Also with 401 and 403: ElevenLabs gives
  // them for a voice that is not in the plan, and they look like a bad key.
  static bool is_refusal(const char* reason) {
    return reason && (!strcmp(reason, voice_error::kPlan) || !strcmp(reason, voice_error::kBadReply) ||
                      !strcmp(reason, voice_error::kAuth));
  }

  // Whether to say it again with the owner's voice. `sounded`: some of it was already heard.
  static bool try_own(const SpeechAccess& used, const char* reason, bool sounded) {
    return is_refusal(reason) && !sounded && has_other(used);
  }

  // The provider would not say it with this voice. `own_worked`: with the owner's it
  // did, so it was the voice. If not, it rests all the same: with both refused, every
  // sentence would cost two requests.
  void refused(const SpeechAccess& used, bool own_worked, int64_t now_ms) {
    used_ = used;
    own_worked_ = own_worked;
    until_ms_ = now_ms + kRestMs;
  }

  // With another key or provider it was never tried.
  bool resting(const SpeechAccess& access, int64_t now_ms) const {
    return now_ms < until_ms_ && has_other(access) && access.voice == used_.voice &&
           access.provider == used_.provider && access.api_key == used_.api_key;
  }

  // The owner's voice is what is heard in its place. For the settings page.
  bool replaced(const SpeechAccess& access, int64_t now_ms) const {
    return own_worked_ && resting(access, now_ms);
  }

 private:
  static bool has_other(const SpeechAccess& access) {
    return !access.own_voice.empty() && access.own_voice != access.voice;
  }

  SpeechAccess used_{};
  bool own_worked_ = false;
  int64_t until_ms_ = 0;
};

}  // namespace buddy
