// When a turn begins and ends after the wake word, and what was said just before.
// Levels are the ones measured on the assembled buddy, in dBFS of the peak of 32 ms.

#include <cmath>
#include <cstdio>
#include <vector>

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
