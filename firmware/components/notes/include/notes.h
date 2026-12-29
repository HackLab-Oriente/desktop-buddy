#pragma once
// What the buddy knows about its owner, for good: a few short sentences, the same
// whichever pack is on.
//
// In NVS and not in /flash: a factory reset erases NVS whole, so a buddy that is given
// away forgets, and writing a new pack image over /flash does not make it forget.
//
// Nothing here goes by the bus, which every pack can hear. They go to Claude with the
// owner's questions only, and to a browser that already gave the PIN or the password.

#include <cstdint>
#include <string>
#include <vector>

namespace buddy {

struct Note {
  uint32_t id;
  std::string text;
};

enum class NoteResult {
  kSaved,      // also when it was there already
  kBad,        // empty, too long, or not plain text
  kFull,
  kNotFound,
  kNotSaved,   // the flash said no, and nothing changed
};

// Reads what was saved. Without PSRAM, or if NVS cannot be read, there are no
// notes and none is ever taken.
void notes_start();

// From any task, all of them.
std::vector<Note> notes_list();
NoteResult notes_add(const std::string& text);
NoteResult notes_replace(uint32_t id, const std::string& text);
NoteResult notes_forget(uint32_t id);
NoteResult notes_clear();

// What Claude has to know: how to take a note, the ones there are, and now and then
// that it is a good moment to ask the owner something. Added at the end of `out`.
void notes_prompt(std::string* out);

// An owner's question got its answer, whatever it did. If notes_prompt() said that it
// was a good moment, the next one is hours away.
void notes_answered();

}  // namespace buddy
