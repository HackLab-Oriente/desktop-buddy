// What the buddy keeps about its owner. The text comes from a model or from a page, it
// goes back to the API with every question, and it is read from flash at every boot.
#include <cstdio>
#include <string>

#include "note_set.h"

using buddy::Curiosity;
using buddy::NoteResult;
using buddy::NoteSet;

static int failed = 0;
static void check(bool ok, const char* what) {
  if (!ok) { failed++; std::printf("FAIL %s\n", what); }
}

static void adding() {
  NoteSet notes;
  check(notes.add("  Tiene dos hijos.\n") == NoteResult::kSaved && notes.size() == 1 &&
            notes.id(0) == 1 && std::string(notes.text(0)) == "Tiene dos hijos.", "kept, trimmed");
  check(notes.add("Tiene dos hijos.") == NoteResult::kSaved && notes.size() == 1, "not twice");
  const std::string longest(NoteSet::kMaxText, 'a');
  check(notes.add(longest) == NoteResult::kSaved, "the longest one");
  for (const std::string& bad : {std::string(), std::string(" \n\t"), longest + "a",
                                 std::string("uno\n2 dos"), std::string("a\0b", 3),
                                 std::string("\xC3"), std::string("caf\xE9"), std::string("\xED\xA0\x80")})
    check(notes.add(bad) == NoteResult::kBad, "refused");
  check(notes.size() == 2, "and nothing of it stays");
}

static void changing() {
  NoteSet notes;
  notes.add("uno");
  notes.add("dos");
  notes.add("tres");
  check(notes.forget(2) == NoteResult::kSaved && notes.size() == 2 && notes.id(1) == 3, "the one asked for");
  check(notes.forget(2) == NoteResult::kNotFound && notes.forget(0) == NoteResult::kNotFound &&
            notes.forget(UINT32_MAX) == NoteResult::kNotFound, "not one that is not there");
  check(notes.replace(3, "cuatro") == NoteResult::kSaved && notes.id(1) == 3 &&
            std::string(notes.text(1)) == "cuatro", "corrected in place");
  check(notes.replace(9, "x") == NoteResult::kNotFound && notes.replace(3, "") == NoteResult::kBad, "or refused");
  check(notes.replace(3, "cuatro") == NoteResult::kSaved && notes.size() == 2, "the same again");
  check(notes.replace(3, "uno") == NoteResult::kSaved && notes.size() == 1 && notes.id(0) == 1,
        "what another one says already");
  notes.add("cinco");
  check(notes.id(1) == 4, "numbers are not used again");
  notes.clear();
  notes.add("seis");
  check(notes.size() == 1 && notes.id(0) == 5, "nor after deleting them all");
}

static void room() {
  NoteSet notes;
  for (size_t i = 0; i < NoteSet::kMax; i++)
    check(notes.add("nota " + std::to_string(i)) == NoteResult::kSaved, "up to so many");
  check(notes.full() && notes.add("otra") == NoteResult::kFull && notes.size() == NoteSet::kMax, "and no more");
  check(notes.forget(1) == NoteResult::kSaved && notes.add("otra") == NoteResult::kSaved, "until one goes");

  check(notes.replace(2, "corregida") == NoteResult::kSaved, "correcting one needs no room");

  NoteSet big;
  size_t n = 0;
  while (big.add(std::string(NoteSet::kMaxText - 2, 'a') + std::to_string(10 + n)) == NoteResult::kSaved) n++;
  check(n == NoteSet::kMaxBytes / NoteSet::kMaxText && big.bytes() <= NoteSet::kMaxBytes && big.full(), "so many bytes");
  big.forget(1);
  check(!big.full(), "room for a long one");
  big.add("corta");
  while (big.add(std::string(20, 'b') + std::to_string(big.size())) == NoteResult::kSaved) {}
  check(big.replace(2, std::string(NoteSet::kMaxText, 'c')) == NoteResult::kSaved ||
            big.bytes() <= NoteSet::kMaxBytes, "nor past them by correcting");
  check(big.bytes() <= NoteSet::kMaxBytes, "never past them");
}

static void saving() {
  NoteSet notes;
  notes.add("Se llama Ana.");
  notes.add("Tiene dos hijos.");
  notes.add("7 gatos");   // it begins like a number of ours
  notes.forget(3);
  const std::string saved = notes.save();
  check(saved == "3\n1 Se llama Ana.\n2 Tiene dos hijos.\n", "as it is written");
  NoteSet back;
  back.add("old");
  back.load(saved);
  check(back.save() == saved, "and read");
  back.add("7 gatos");
  check(back.id(2) == 4, "the numbers go on after a restart");
  NoteSet again;
  again.load(back.save());
  check(again.size() == 3 && std::string(again.text(2)) == "7 gatos", "a note with a number");

  // Flash that was written by another version, or by nobody.
  for (const std::string& odd : {std::string(), std::string("\n"), std::string("x"), std::string("5"),
                                 std::string(4000, '9'), std::string(4000, '\n'), std::string("1\n\n2\n3 \n x\n"),
                                 std::string("1\n0 cero\n"), std::string("1\n2 \xC3\n"),
                                 "1\n2 " + std::string(NoteSet::kMaxText + 1, 'a')}) {
    NoteSet n;
    n.load(odd);
    check(n.size() == 0 && n.add("a") == NoteResult::kSaved, "nothing to keep");
  }
  NoteSet some;
  some.load("1\n4 uno\n4 otra vez\nbasura\n9 dos");
  check(some.size() == 2 && some.id(0) == 4 && some.id(1) == 9, "what makes sense stays");
  some.add("tres");
  check(some.id(2) == 10, "and the number goes past the highest");
  std::string many = "1\n";
  for (int i = 1; i < 200; i++) many += std::to_string(i) + " " + std::string(100, 'a') + std::to_string(i) + "\n";
  some.load(many);
  check(some.size() <= NoteSet::kMax && some.bytes() <= NoteSet::kMaxBytes, "never more than fits");
}

static void curiosity() {
  NoteSet none, one, enough, many;
  one.add("Se llama Ana.");
  while (enough.bytes() < Curiosity::kEnough) enough.add(std::string(100, 'a') + std::to_string(enough.size()));
  for (size_t i = 0; i < NoteSet::kMax; i++) many.add("nota " + std::to_string(i));
  Curiosity fresh;
  check(fresh.offer(1000, none), "it asks the first time they talk");
  check(fresh.offer(2000, none), "and again if that one failed");
  fresh.answered(3000);
  check(!fresh.offer(4000, none), "but not twice in a row");
  fresh.answered(5000);
  check(!fresh.offer(Curiosity::kEveryMs, one), "an answer without a question does not count");
  check(fresh.offer(3000 + Curiosity::kEveryMs, one), "again after a while");
  Curiosity known;
  check(!known.offer(1000, one), "not at every restart");
  check(known.offer(Curiosity::kEveryMs, one), "after a while");
  check(!known.offer(Curiosity::kEveryMs, enough), "not when it knows enough");
  // 40 short ones: few bytes, and no room for the answer.
  check(!known.offer(Curiosity::kEveryMs, many), "nor with no room for another");
}

int main() {
  adding();
  changing();
  room();
  saving();
  curiosity();
  std::printf(failed ? "%d FAILED\n" : "notes: all tests passed\n", failed);
  return failed != 0;
}
