#pragma once
// The packs in flash, and which one is active: /flash/packs/<id>/.
//
// `zero` travels inside the app and is put back at every boot, so it is never
// written to. The first change an owner makes, to the reflexes or to anything
// here, goes into a copy, and that copy is active from then on.
//
// Never fatal. A missing, unreadable or malformed pack gives way to zero, and
// without that one the built-in tables stay and the buddy boots with a face.
//
// Emits: face.emotion · speech.say, when the web UI tries a sentence
//        face.emotion · pack.changed, when another pack is in use
#include <functional>
#include <string>

#include "moments.h"

namespace buddy {

constexpr char kFactoryPack[] = "zero";
// What the copy is called that the first change to zero makes.
constexpr char kOwnPack[] = "mi-buddy";
constexpr char kOwnPackName[] = "Mi buddy";

// Once, on the main task, with /flash mounted and before face_start().
// `active` is the id saved the last time; `save_active` keeps a new one, and
// says whether it could. `go_back`: that pack had just been chosen and took the
// board down, so the one before it is used instead.
void pack_start(const std::string& active, bool (*save_active)(const std::string& id),
                bool go_back = false);

// The pack that pack_start() went back from, or empty. From any task.
std::string pack_failed();
// It went back, and nobody has chosen a pack since. A reflex may not change it
// then: with two bad packs to ask for, the board would restart for ever.
bool pack_went_back();

// Where the active pack is, with no slash at the end. From any task.
std::string pack_root();
std::string pack_active();

// Who the pack says the buddy is, for the brain. Empty if it does not say.
// From any task.
std::string pack_system_prompt();

// The language it is spoken to in, two letters like "es", or empty if the pack does
// not say. From any task.
std::string pack_language();

// The voice the pack speaks with at each provider ("voice" in pack.json), or empty if
// it does not say: then it is the owner's. It is safe in a URL. From any task.
enum class VoiceOf { kElevenLabs, kOpenAi };
std::string pack_voice(VoiceOf provider);

// The face the pack wants for it, one that exists. From any task.
std::string pack_moment(Moment moment);

// What the firmware has to say in the words of the pack ("phrases" in pack.json), or
// empty if it has none for that: then it says its own, in Spanish.
enum class Phrase { kTimer, kCannot, kTimersFull, kNoClock, kNotNoted, kReminder, kReminderLate, kRemindersFull,
                    kHomeSilent, kHomeKey, kHomePartly, kHomeGuarded, kRestDone, kRestPartly, kRestUndone };
std::string pack_phrase(Phrase phrase);

// Makes the active pack one that can be written to, copying zero if that is the
// one. On the bus task only.
bool pack_make_own();

struct PackChange {
  enum class Status { kSaved, kWrong, kFailed } status;
  const char* field = "";   // what is wrong, only with kWrong
  std::string detail = "";  // the id of the pack, or Berry's words with "pack.reflexes"
};
// One change from the web UI, see pack_edit.h. Saved and in use when it returns:
// the character from the next question, the sentences from the next one said and
// the face and the lights right away. On the bus task only, because that is where
// sentences are said.
PackChange pack_change(const char* body, size_t size);

// Runs the reflexes in `main_script` and, if they load, asks `accept`: they take
// the place of the ones there were only if it says true. `error` stays empty when
// it was `accept` that refused. Kept here because this component knows no Berry.
using ReflexSwap = bool (*)(const std::string& main_script, const std::function<bool()>& accept,
                            std::string* error);
void pack_reflexes(ReflexSwap swap);

// Another pack, all of it at once: face, lights, sentences, character and reflexes.
// If any of it is broken nothing changes. On the bus task only, and never from
// inside a reflex, which would free the VM it is running on.
PackChange pack_use(const std::string& id);

// The body of POST /packs: use, copy, rename or remove one, see pack_edit.h.
PackChange pack_order(const std::string& body);

// A pack that comes from outside, as an image (pack_store.h). It is checked and
// put beside the others, not in use. On the bus task, like all of these.
PackChange pack_install(const char* image, size_t size);
size_t pack_upload_limit();
// The same image of one that is here. Empty if there is no such pack or it is too big.
std::string pack_file(const std::string& id);
// {"active": id, "failed": the one of pack_failed(), "packs": [{"id", "name"}]}
std::string pack_list();

// {"expression", "text"}: that face with that sentence on the screen, and nothing
// saved. With "face" or "lights" it can be one that is not saved, until the buddy
// changes face. Null, or the name of what is wrong. On the bus task only.
const char* pack_try(const std::string& body);

// The longest body of a change that this board has the memory to take.
size_t pack_change_limit();

// A pack as the JSON that GET /pack answers, the active one when `id` is empty.
// Empty if there is no such pack. On the bus task too, so that no change is half
// in it.
std::string pack_export(const std::string& id = "");

// Reads the tables, the character and the sentences of the pack in `root`. Before
// the bus task runs, or on it.
// Returns true if any of them took effect. Here for the host tests: the firmware
// calls pack_start(), which knows what to do when it returns false.
bool pack_read_from(const char* root);

}  // namespace buddy
