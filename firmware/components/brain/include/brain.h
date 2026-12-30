#pragma once
// The Brain contract, device side.
//
// Consumes: brain.ask   (payload: free text or event description)
//           pack.changed · timer.idle (the conversation starts over,
//                        as with brain_new_talk())
// Emits:    brain.reply (payload: {"emotion": "...", "utterance": "..."})
//           brain.error (payload: one of the reasons below; main.cpp also
//                        sends it for a reply with nothing to express)
//           brain.thinking (a call is in flight) · brain.idle (it ended with no
//                        expression to carry the mood: an error path here, or a
//                        reply with no usable emotion, signalled by main.cpp) --
//                        intent, not a mood name; the pack maps these to moods
//           brain.owner (the owner asked something; what, is not said)
//           brain.reasoned (the model really reasoned; comes with the answer, before
//                        the brain.reply or brain.error of that ask)
//
// Those events are the seam where a hub adapter plugs in later; reflexes never
// know which brain answered. What is Anthropic-specific here is the endpoint,
// three headers, the body shape and the unwrap of its text block — everything
// else is transport. A hub speaks the same events over the same transport.
//
// It remembers the owner's last questions with their answers, and sends them with the
// next one: how many is in brain_talk.h. What a reflex asks goes alone.
//
// The local model is NOT a brain backend. It is the phrase bank's use_model
// (see docs/pack-format.md), it is per-expression, and it needs PSRAM.

#include <cstdint>
#include <string>
#include <vector>

struct cJSON;

namespace buddy {

// Why an ask produced nothing. Payload of brain.error, so a reflex can react
// differently to "no key yet" than to "the wifi is gone".
namespace brain_error {
constexpr char kOffline[] = "offline";     // no network
constexpr char kNoKey[] = "no_key";        // never configured
constexpr char kAuth[] = "auth";           // 401/403
constexpr char kRateLimit[] = "rate_limit";
constexpr char kTimeout[] = "timeout";     // transport failed
constexpr char kBadReply[] = "bad_reply";  // answered, but not our contract
constexpr char kBusy[] = "busy";           // a call is already in flight
}  // namespace brain_error

struct BrainAccess {
  std::string api_key;        // empty: never configured
  std::string model;          // e.g. "claude-haiku-5-5"
};

struct BrainConfig {
  // Asked on every question, so a key saved from the web UI is used on the
  // next one. Called from the bus task and from the brain's own.
  BrainAccess (*access)();
  // Who the buddy is; the pack says. Asked on every question too, because the
  // owner can change it from the web UI. Called from the brain's task.
  std::string (*character)();
  // The emotions a reply may name. Also asked on every question, from the
  // brain's task: the owner can add one.
  std::vector<std::string> (*faces)();
  // Asked on every question, so a network that arrives after boot is a brain
  // that arrives after boot. Null means "assume there is one".
  bool (*online)() = nullptr;
  // For the owner's questions only: the names of the actions Claude may propose, what
  // it has to know to do it, and who does them. `act` returns what to say instead of
  // Claude's words when it could not, and the list is gone after it. All from the
  // brain's task.
  std::vector<std::string> (*action_names)() = nullptr;
  std::string (*action_prompt)() = nullptr;
  std::string (*act)(const cJSON* actions) = nullptr;
  // The owner's question got its answer, with actions or without.
  void (*answered)() = nullptr;
};

// Named for the contract, not the backend — like face_start(), which hides
// two display backends. Returns false when there is no memory for it; it still
// subscribes, so an ask always produces an answer or a brain.error.
bool brain_start(const BrainConfig& cfg);

// A question from the owner in person, the only kind that can make the buddy do
// something. A call and not an event, because any reflex can publish brain.ask, with
// the text of whatever card is on the desk. The answer goes out like any other, and
// brain_owner_answer() has it too, for whoever wants its number in `id`.
//
// Null if it is on its way; or one of brain_error, which is
// also published. From any task.
const char* brain_ask_owner(const std::string& text, uint32_t* id = nullptr);

// The next question starts a new conversation. For when the owner takes back something
// they said, which would still be in this one. From any task.
void brain_new_talk();

struct OwnerAnswer {
  enum class State { kUnknown, kWaiting, kSaid, kFailed } state = State::kUnknown;
  std::string text;   // the words, or one of brain_error
  bool waits = false;   // it expects the owner to go on
};
// Of the last few questions.
OwnerAnswer brain_owner_answer(uint32_t id);
// Whether these are the words that answered it, whole: a long answer is not kept whole.
// `waits` says whether they expect the owner to go on.
bool brain_owner_said(uint32_t id, const std::string& words, bool* waits);

}  // namespace buddy
