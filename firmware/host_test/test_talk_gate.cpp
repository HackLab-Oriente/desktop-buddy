// Who decides that somebody talks, when there is no button. Levels are the loudest
// sample of each 32 ms, in dBFS, as measured on the assembled buddy.
#include <cmath>
#include <cstdio>
#include <vector>

#include "talk_gate.h"

using State = buddy::TalkGate::State;
static int failed = 0;

struct Heard {
  int started = -1, done = -1;   // the piece in which it happened
};

static Heard run(const std::vector<float>& levels) {
  buddy::TalkGate gate;
  Heard out;
  for (size_t i = 0; i < levels.size(); i++) {
    const State s = gate.feed(levels[i]);
    if (s != State::kQuiet && out.started < 0) out.started = static_cast<int>(i);
    if (s == State::kDone && out.done < 0) out.done = static_cast<int>(i);
  }
  return out;
}

static void add(std::vector<float>& to, int pieces, float low, float high) {
  for (int i = 0; i < pieces; i++) to.push_back(i % 3 == 0 ? high : i % 3 == 1 ? (low + high) / 2 : low);
}

static void check(bool ok, const char* what, const Heard& h) {
  if (ok) return;
  failed++;
  std::printf("FAIL %s: started %d, done %d\n", what, h.started, h.done);
}

int main() {
  std::vector<float> v;
  add(v, 187, -70, -60);   // six seconds of room
  Heard h = run(v);
  check(h.started < 0, "a quiet room", h);

  v.assign(187, -INFINITY);   // a microphone that gives zeros
  h = run(v);
  check(h.started < 0 && h.done < 0, "digital silence", h);

  v.clear();
  add(v, 60, -70, -60);
  add(v, 3, -12, -10);
  add(v, 60, -70, -60);
  h = run(v);
  check(h.started < 0, "a clap", h);

  // A sentence, a breath of half a second, the rest, and a second of nothing.
  for (const float voice : {-24.0f, -32.0f, -40.0f}) {
    v.clear();
    add(v, 30, -70, -60);
    add(v, 40, voice - 6, voice);
    add(v, 16, -70, -60);
    add(v, 40, voice - 8, voice - 2);
    add(v, 40, -70, -60);
    h = run(v);
    check(h.started >= 30 && h.started < 38 && h.done > 126 + 28 && h.done < 126 + 34, "a sentence", h);
  }

  v.clear();   // they did not wait for the buddy to be done
  add(v, 40, -32, -24);
  add(v, 40, -70, -60);
  h = run(v);
  check(h.started >= 0 && h.started < 8 && h.done > 40, "from the first moment", h);

  v.clear();   // a cup on the table right after
  add(v, 20, -70, -60);
  add(v, 30, -30, -24);
  add(v, 20, -70, -60);
  add(v, 1, -20, -20);
  add(v, 40, -70, -60);
  h = run(v);
  check(h.done > 0 && h.done < 100, "a knock does not start the silence again", h);

  v.clear();   // steady, and louder than the first floor
  add(v, 187, -44, -40);
  h = run(v);
  check(h.started < 0, "a fan", h);

  v.clear();   // over the fan
  add(v, 60, -50, -46);
  add(v, 40, -28, -22);
  add(v, 40, -50, -46);
  h = run(v);
  check(h.started >= 60 && h.done > 100, "a voice over a fan", h);

  v.clear();   // switched on halfway: a turn that ends by itself, and not at 30 s
  add(v, 30, -70, -60);
  add(v, 900, -32, -30);
  h = run(v);
  std::printf("a machine that starts: from %d to %d\n", h.started, h.done);

  if (failed) return 1;
  std::puts("talk gate: ok");
}
