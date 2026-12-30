// When a turn begins and ends after the wake word, and what was said just before.
// Levels are the ones measured on the assembled buddy, in dBFS of the peak of 32 ms.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "include/follow_up.h"
#include "recent.h"
#include "talk_gate.h"

using buddy::TalkGate;
using State = TalkGate::State;

static int failures = 0;

static void check(bool ok, const char* what) {
  if (!ok) { printf("FAIL %s\n", what); failures++; }
}

// Feeds `pieces` of that level. Returns at which one the state came, or -1.
static int until(TalkGate& gate, State state, float level, int pieces) {
  for (int i = 0; i < pieces; i++)
    if (gate.feed(level) == state) return i;
  return -1;
}

static TalkGate in_a_room(float level) {
  TalkGate gate;
  for (int i = 0; i < 300; i++) gate.room(level);
  gate.expect();
  return gate;
}

constexpr int kSecond = 31;

int main() {
  {
    TalkGate gate = in_a_room(-68);
    check(until(gate, State::kTalking, -68, 5 * kSecond) < 0, "nobody talks");
  }
  {
    TalkGate gate = in_a_room(-68);
    check(until(gate, State::kTalking, -26, 6) < 0, "the end of the wake word is not a turn");
    check(until(gate, State::kTalking, -68, 2 * kSecond) < 0, "and leaves nothing behind");
    const int at = until(gate, State::kTalking, -30, kSecond);
    check(at == 3, "a voice, in 128 ms");
    // Words and the gaps between them.
    for (int i = 0; i < 100; i++)
      check(gate.feed(i % 10 < 6 ? -30 : -60) == State::kTalking, "still talking");
    check(until(gate, State::kDone, -66, 2 * kSecond) <= kSecond, "a second of silence ends it");
  }
  {
    TalkGate gate = in_a_room(-68);
    const int at = until(gate, State::kTalking, -30, kSecond);
    check(at >= 0 && at < 28, "in one breath with the wake word: before the sound kept is lost");
  }
  {
    // From across a table, in syllables.
    TalkGate gate = in_a_room(-68);
    int at = -1;
    for (int i = 0; i < 62 && at < 0; i++)
      if (gate.feed(i % 6 < 4 ? -48 : -60) == State::kTalking) at = i;
    check(at >= 0 && at < 28, "a quiet voice");
    for (int i = 0; i < 100; i++) gate.feed(i % 6 < 4 ? -48 : -60);
    check(gate.feed(-48) == State::kTalking, "and it is not cut");
    int silence = 0;
    while (silence < 200 && gate.feed(silence % 7 ? -68 : -45) != State::kDone) silence++;
    check(silence < 3 * kSecond, "somebody types when it is over");
  }
  {
    TalkGate gate = in_a_room(-68);
    until(gate, State::kQuiet, -68, 1);
    for (int i = 0; i < 6; i++) gate.feed(-68);
    for (int i = 0; i < 3; i++) gate.feed(-20);
    check(until(gate, State::kTalking, -68, kSecond) < 0, "a clap is not a voice");
  }
  {
    TalkGate gate = in_a_room(-45);   // a fan
    check(until(gate, State::kTalking, -45, 5 * kSecond) < 0, "a noisy room is not a voice");
    check(until(gate, State::kTalking, -27, kSecond) >= 0, "a voice over it is");
    check(until(gate, State::kDone, -45, 2 * kSecond) >= 0, "and it ends");
  }
  // Music, which on the assembled buddy held a turn until its 15 s limit: loud and
  // quiet all the time, far over its own floor.
  const auto music = [](int i, float loud) { return i % 5 < 3 ? loud - i % 3 : loud - 9; };
  const auto over = [](float a, float b) { return std::max(a, b); };
  const auto with_music = [&](float loud, float word) {
    TalkGate gate;
    for (int i = 0; i < 300; i++) gate.room(music(i, loud));
    for (int i = 0; i < 25; i++) gate.room(over(word - i % 4, music(i, loud)));
    gate.expect();
    return gate;
  };
  for (const float loud : {-57.0f, -50.0f}) {
    TalkGate gate = with_music(loud, -37);
    for (int i = 0; i < 5 * kSecond; i++)
      check(gate.feed(music(i, loud)) == State::kQuiet, "music alone is not a voice");
    int at = -1;
    for (int i = 0; i < kSecond && at < 0; i++)
      if (gate.feed(over(i % 6 < 4 ? -37 : -60, music(i, loud))) == State::kTalking) at = i;
    check(at >= 0 && at < 28, "a voice over music");
    for (int i = 0; i < 4 * kSecond; i++)
      check(gate.feed(over(i % 10 < 6 ? -39 : -60, music(i, loud))) == State::kTalking, "and it is not cut");
    int silence = 0;
    while (silence < 200 && gate.feed(music(silence, loud)) != State::kDone) silence++;
    check(silence < 3 * kSecond / 2, "it ends while the music goes on");

    // The buddy answered, and the music never stopped.
    for (int i = 0; i < 2 * kSecond; i++) gate.room(music(i, loud));
    gate.expect_more();
    for (int i = 0; i < 5 * kSecond; i++)
      check(gate.feed(music(i, loud)) == State::kQuiet, "nor after an answer");
    gate.expect_more();
    check(until(gate, State::kTalking, -38, kSecond) == 3, "the same voice is, from its first word");
  }
  for (const float loud : {-45.0f, -42.0f}) {
    TalkGate gate = with_music(loud, -35);
    for (int i = 0; i < 2 * kSecond; i++) gate.feed(over(i % 10 < 6 ? -35 : -60, music(i, loud)));
    check(gate.feed(-35) == State::kTalking, "music almost as loud as the voice");
    int silence = 0;
    while (silence < 400 && gate.feed(music(silence, loud)) != State::kDone) silence++;
    check(silence < 3 * kSecond, "and it ends");
  }
  {
    TalkGate gate;
    for (int i = 0; i < 300; i++) gate.room(i == 280 ? -12 : i > 270 ? -37 - i % 4 : -68);
    gate.expect();
    check(until(gate, State::kTalking, -37, kSecond) >= 0, "a knock on the table by the wake word");
    gate.pressed();
    for (int i = 0; i < kSecond; i++) gate.held(-10);
    gate.expect_more();
    check(until(gate, State::kTalking, -33, kSecond) >= 0, "a shout into the microphone, and then a voice");
  }
  {
    // As loud as the voice: nothing here can tell them apart, but the voice is heard.
    TalkGate gate = with_music(-38, -37);
    check(until(gate, State::kTalking, -34, kSecond) >= 0, "music as loud as the voice");
  }
  {
    // The turn before was with the button, near the microphone, in a quiet room.
    TalkGate gate;
    for (int i = 0; i < 300; i++) gate.room(-68);
    gate.pressed();
    for (int i = 0; i < 3 * kSecond; i++) gate.held(i % 10 < 6 ? -27 : -60);
    for (int i = 0; i < kSecond; i++) gate.room(-68);
    gate.expect_more();
    check(until(gate, State::kTalking, -50, 5 * kSecond) < 0, "a television, much quieter than the owner");
    gate.expect_more();
    check(until(gate, State::kTalking, -40, kSecond) >= 0, "the owner, who leaned back");
  }
  {
    // A word right after a turn: too little of the room to learn from.
    TalkGate gate = with_music(-50, -37);
    for (int i = 0; i < 20; i++) gate.room(-37);
    gate.expect();
    check(gate.loud() < -45, "a voice is not how loud the room is");
  }
  {
    // The microphone has just opened and somebody is talking already.
    TalkGate gate;
    gate.expect();
    for (int i = 0; i < 40; i++) gate.feed(i % 10 < 6 ? -30 : -60);
    check(gate.feed(-30) == State::kTalking, "without having heard the room");
  }
  {
    // A microphone that gives nothing: log10(0).
    TalkGate gate;
    check(until(gate, State::kTalking, -INFINITY, 100) < 0 && std::isfinite(gate.floor()),
          "no sound at all");
  }

  using buddy::follows_up;
  for (const char* asks : {"¿Y tú?", "¿Y tú? ", "¿Qué?!", "(¿sí?)", "¿Seguro? \xF0\x9F\x98\x8A", "«¿Quién?»"})
    check(follows_up("question", asks, false) && follows_up("always", asks, false) && !follows_up("off", asks, true), asks);
  for (const char* says : {"", "Listo.", "¿Sabes? Yo no.", "¿Té? 3", "¿Té? ñ", "Как дела? Да.", "\xF0\x9F\x98\x8A"})
    check(!follows_up("question", says, false) && follows_up("question", says, true) &&
              follows_up("always", says, false) && !follows_up("off", says, true), says);

  // The last pieces, oldest first.
  constexpr size_t kPiece = 4, kPieces = 3;
  std::vector<int16_t> room(kPiece * kPieces), out(kPiece * kPieces);   // sized for the sanitizer
  buddy::Recent<kPiece, kPieces> last;
  check(last.copy(out.data(), 3) == 0, "nothing kept, and no room given");
  last.use(room.data());
  for (int16_t n = 1; n <= 8; n++) {
    std::fill_n(last.next(), kPiece, n);
    last.keep();
    check(*last.last() == n, "the last one");
    const size_t pieces = std::min<size_t>(n, kPieces);
    check(last.copy(out.data(), 99) == pieces * kPiece, "how many there are");
    for (size_t i = 0; i < pieces * kPiece; i++)
      check(out[i] == n - static_cast<int>(pieces) + 1 + static_cast<int>(i / kPiece), "in order");
  }
  check(last.copy(out.data(), 2) == 2 * kPiece && out[0] == 7 && out[kPiece] == 8, "only two");
  last.clear();
  check(last.copy(out.data(), 3) == 0, "cleared");

  if (failures) return 1;
  printf("talk gate: ok\n");
  return 0;
}
