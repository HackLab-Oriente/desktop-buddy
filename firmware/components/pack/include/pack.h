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
// Emits: pack.changed (the id), when what the pack says changed after boot
#include <string>

namespace buddy {

constexpr char kFactoryPack[] = "zero";

// Once, on the main task, with /flash mounted and before face_start().
// `active` is the id saved the last time; `save_active` keeps a new one, and
// says whether it could.
void pack_start(const std::string& active, bool (*save_active)(const std::string& id));

// Where the active pack is, with no slash at the end. From any task.
std::string pack_root();
std::string pack_active();

// Who the pack says the buddy is, for the brain. Empty if it does not say.
// From any task.
std::string pack_system_prompt();

// Makes the active pack one that can be written to, copying zero if that is the
// one. On the bus task only.
bool pack_make_own();

struct PackChange {
  enum class Status { kSaved, kWrong, kFailed } status;
  const char* field = "";   // what is wrong, only with kWrong
};
// One change from the web UI, see pack_edit.h. Saved and in use when it returns:
// the character from the next question and the sentences from the next one said.
// On the bus task only, because that is where sentences are said.
PackChange pack_change(const std::string& body);

// The active pack, or the factory one, as the JSON that GET /pack answers; empty
// if it cannot be read. On the bus task too, so that no change is half in it.
std::string pack_export(bool factory);

// Reads the tables, the character and the sentences of the pack in `root`.
// Returns true if any of them took effect. pack_start() calls it.
bool pack_load(const char* root);

}  // namespace buddy
