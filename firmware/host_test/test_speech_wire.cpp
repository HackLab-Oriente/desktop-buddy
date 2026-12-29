// What the speech providers are sent and what they answer. The answers come
// from the network, and the audio ends up in the speaker.
#include <cstdio>
#include <cstring>
#include <string>

#include "cJSON.h"
#include "speech_wire.h"
#include "voice_choice.h"

namespace {
using namespace buddy;

int failed = 0;
void check(bool ok, const std::string& what) {
  printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) failed++;
}

bool has(const std::string& text, const std::string& part) { return text.find(part) != text.npos; }

void transcript(const std::string& json, const char* expected) {
  const auto got = read_transcript(json);
  check(expected ? got && *got == expected : !got, "transcript of " + json.substr(0, 50));
}

void event(const std::string& message, RealtimeEvent::Kind kind, const std::string& audio = "") {
  const RealtimeEvent got = read_realtime_event(message);
  check(got.kind == kind && got.audio == audio, "event " + message.substr(0, 60));
}

}  // namespace

int main() {
  const Upload eleven = transcript_upload(SpeechProvider::kElevenLabs, "es");
  check(has(eleven.head, "name=\"model_id\"\r\n\r\nscribe_v3\r\n") &&
            has(eleven.head, "name=\"file_format\"\r\n\r\npcm_s16le_16\r\n") &&
            eleven.head.substr(eleven.head.size() - 4) == "\r\n\r\n",
        "ElevenLabs: the samples start right after a blank line");
  check(eleven.tail == std::string("\r\n--") + kBoundary + "--\r\n", "and the form is closed");

  const Upload openai = transcript_upload(SpeechProvider::kOpenAi, "es");
  const std::string wav = openai.head.substr(openai.head.size() - 44);
  check(has(openai.head, "\r\n\r\ngpt-transcribe\r\n") && wav.substr(0, 4) == "RIFF" &&
            wav.substr(8, 8) == "WAVEfmt " && wav.substr(36, 4) == "data" &&
            wav.substr(24, 4) == std::string("\x80\x3e\0\0", 4),
        "OpenAI: a WAV header of 44 bytes at 16 kHz");
  check(has(eleven.head, "name=\"language_code\"\r\n\r\nes\r\n") &&
            has(openai.head, "name=\"languages[]\"\r\n\r\nes\r\n"),
        "both are told the language");
  for (const auto provider : {SpeechProvider::kElevenLabs, SpeechProvider::kOpenAi})
    check(!has(transcript_upload(provider, "").head, "language"), "and with none, not an empty one");

  transcript(R"({"language_code":"spa","text":" Hola, ¿qué tal? \n","words":[]})", "Hola, ¿qué tal?");
  transcript(R"({"text":""})", "");
  transcript(R"({"text":"  \n "})", "");
  transcript(R"({"text":null})", nullptr);
  transcript(R"({"detail":{"status":"quota_exceeded"}})", nullptr);
  transcript("[1]", nullptr);
  transcript("", nullptr);
  transcript("<html>", nullptr);
  transcript(R"({"text":"cortad)", nullptr);
  transcript(R"({"text":"cortad\)", nullptr);
  // Only the beginning of a long one is kept.
  transcript(R"({"language_code":"spa","text":"Dijo \"hola\" \u00f1","words":[{"text":"Di)", "Dijo \"hola\" ñ");
  transcript(R"({"words":[{"text":"Hola"}],"text":"Hola a todos"})", "Hola a todos");
  transcript(R"({"words":[{"text":"Hola"}]})", nullptr);
  transcript(R"({"text":)", nullptr);
  transcript(R"({"error":{"message":"text"}})", nullptr);

  const std::string quoted = "Dijo \"hola\"\n{\"type\":\"error\"}";
  cJSON* json = cJSON_Parse(speech_request(quoted).c_str());
  check(json && quoted == cJSON_GetObjectItem(json, "text")->valuestring, "what it says, quotes and all");
  cJSON_Delete(json);
  json = cJSON_Parse(realtime_request(quoted, "marin").c_str());
  const cJSON* response = cJSON_GetObjectItem(json, "response");
  const cJSON* content =
      cJSON_GetObjectItem(cJSON_GetArrayItem(cJSON_GetObjectItem(response, "input"), 0), "content");
  check(content && quoted == cJSON_GetObjectItem(cJSON_GetArrayItem(content, 0), "text")->valuestring,
        "and as a realtime message");
  cJSON_Delete(json);

  using Kind = RealtimeEvent::Kind;
  event(R"({"type":"response.output_audio.delta","event_id":"e1","delta":"AAEC"})", Kind::kAudio, "AAEC");
  event("{\n  \"event_id\" : \"e1\",\n  \"type\" : \"response.output_audio.delta\",\n  \"delta\" : \"AAEC==\"\n}",
        Kind::kAudio, "AAEC==");
  event(R"({"type":"response.output_audio.delta","delta":""})", Kind::kAudio);
  event(R"({"type":"response.output_audio.delta"})", Kind::kAudio);
  event(R"({"type":"response.output_audio.delta","delta":"AAEC)", Kind::kAudio);
  event(R"({"type":"response.done","response":{"status":"completed","output":[]}})", Kind::kDone);
  event(R"({"type":"response.done","response":{"status":"failed","output":[]}})", Kind::kFailed);
  event(R"({"type":"error","error":{"type":"invalid_request_error"}})", Kind::kFailed);
  event(R"({"type":"session.created"})", Kind::kOther);
  // The words of the buddy come back in the transcript, whatever they are.
  event(R"({"event_id":"\"type\":\"error\"","type":"response.output_audio_transcript.delta","delta":"\"type\":\"error\""})",
        Kind::kOther);
  event(R"({"name":"type","type":"error"})", Kind::kFailed);
  event(R"({"response":{"type":"error","status":"completed"},"type":"response.done"})", Kind::kDone);
  event(R"({"type":"response.done","response":{"output":[{"status":"completed"}],"status":"incomplete"}})", Kind::kFailed);
  event("", Kind::kOther);
  event("\"type\"", Kind::kOther);
  event("\"type\":", Kind::kOther);
  event("\"type\":\"", Kind::kOther);

  const auto refused = [](int status, const char* body, const char* want) {
    check(!strcmp(failure(status, body), want), std::to_string(status) + " " + body);
  };
  refused(401, "", voice_error::kAuth);
  // What a free ElevenLabs account gets for a voice of the library.
  refused(402, R"({"detail":{"status":"paid_plan_required"}})", voice_error::kPlan);
  refused(401, R"({"detail":{"status":"quota_exceeded"}})", voice_error::kPlan);
  refused(429, R"({"error":{"code":"insufficient_quota"}})", voice_error::kPlan);
  refused(429, "slow down", voice_error::kRateLimit);
  // OpenAI accepts the socket and refuses the key inside it.
  refused(0, R"({"type":"error","error":{"code":"invalid_api_key"}})", voice_error::kAuth);
  refused(0, R"({"type":"error"})", voice_error::kBadReply);
  refused(500, "", voice_error::kBadReply);

  // The voice of a pack that this account cannot use.
  {
    VoiceChoice choice;
    const SpeechAccess packs{SpeechProvider::kElevenLabs, "key", "packs", "es", "own"};
    const SpeechAccess alone{SpeechProvider::kElevenLabs, "key", "own", "es", ""};
    check(choice.pick(packs, 0).voice == "packs", "the pack's voice goes first");
    check(VoiceChoice::try_own(packs, voice_error::kPlan, false), "not in the plan: the owner's");
    check(VoiceChoice::try_own(packs, voice_error::kBadReply, false), "no such voice: the owner's");
    check(!VoiceChoice::try_own(packs, voice_error::kPlan, true), "never twice what was heard");
    // ElevenLabs refuses a professional voice to a free account with a 403, which
    // reads as a bad key. The buddy was mute for as long as that pack was in use.
    check(VoiceChoice::try_own(packs, failure(403, R"({"detail":{"status":"only_for_creator+"}})"), false),
          "not in the plan, said as a 403");
    check(!VoiceChoice::try_own(packs, voice_error::kTimeout, false), "no network for either");
    check(!VoiceChoice::try_own(packs, nullptr, false), "it was said");
    check(!VoiceChoice::try_own(alone, voice_error::kPlan, false), "there is no other voice");
    choice.refused(packs, true, 1000);
    check(choice.replaced(packs, 1001), "and the page says so");
    check(choice.pick(packs, 1001).voice == "own", "then it does not ask again");
    check(choice.pick(packs, 1000 + VoiceChoice::kRestMs).voice == "packs", "until a while later");
    SpeechAccess other = packs;
    other.voice = "another";
    check(choice.pick(other, 1001).voice == "another", "another pack is not to blame");
    other = packs;
    other.api_key = "of a paid account";
    check(choice.pick(other, 1001).voice == "packs", "a new key was never tried");
    other = packs;
    other.provider = SpeechProvider::kOpenAi;
    check(choice.pick(other, 1001).voice == "packs", "nor another provider");
    other = packs;
    other.own_voice = "packs";
    check(!choice.replaced(other, 1001), "the owner chose the same one");
    choice.refused(packs, false, 1000);
    check(choice.pick(packs, 1001).voice == "own", "both refused: one request for each sentence");
    check(!choice.replaced(packs, 1001), "and it is not the voice of the pack");
    check(choice.pick(alone, 1001).voice == "own", "without a voice in the pack");
  }

  printf(failed ? "\n%d failed\n" : "\nall good\n", failed);
  return failed ? 1 : 0;
}
