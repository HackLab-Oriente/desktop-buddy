#pragma once
// What the speech providers are sent and what they answer, without the network:
// the part that is tested on the host.

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "voice.h"

namespace buddy {

constexpr int kMicRate = 16000;   // 16-bit mono, what both providers take

constexpr char kBoundary[] = "----buddy-7f3a9c51e2d84b60";

// What goes before and after the samples. The length of the recording is not
// known yet when this is sent: it goes up while the owner is still talking.
struct Upload {
  std::string head, tail;
};
// `language`: without one, a word said softly comes back as nothing, or as a word of
// another language. Two letters, or empty for the provider to guess.
Upload transcript_upload(SpeechProvider provider, const std::string& language);

// The words, without spaces around them. Nothing when it is not a transcript,
// and empty when there were no words in it. The beginning of the answer is
// enough: the text comes before the timing of each word.
std::optional<std::string> read_transcript(const std::string& json);

// Which voice_error an answer that is not the good one means. OpenAI refuses a
// key inside the WebSocket, with no HTTP status: there it is 0.
const char* failure(int status, std::string_view body);

// The body for ElevenLabs.
std::string speech_request(const std::string& text);

// The message for OpenAI, which has no plain request for this any more: a model
// that talks is asked to read the text out loud.
std::string realtime_request(const std::string& text, const std::string& voice);

struct RealtimeEvent {
  enum class Kind { kAudio, kDone, kFailed, kOther } kind;
  std::string_view audio;   // base64, points into the message
};
RealtimeEvent read_realtime_event(std::string_view message);

}  // namespace buddy
