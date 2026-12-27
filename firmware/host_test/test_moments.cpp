// The face while the buddy listens and thinks: every way in and out. The queue of
// the bus is here on purpose, because what goes wrong is the order.
#include "moments.h"

#include <cstdio>
#include <deque>

static int failed = 0;
#define CHECK(c) do { if (!(c)) { failed++; std::printf("FAIL %d  %s\n", __LINE__, #c); } } while (0)

struct Buddy {
  buddy::MomentFace face;
  std::deque<std::string> queue;
  void ask(const std::string& f) { queue.push_back(f); }
  void begin(const std::string& f, buddy::Moment m = buddy::Moment::kThinking) { face.begin(m, f); ask(f); }
  void end() { const std::string f = face.end(); if (!f.empty()) ask(f); }
  std::string settle() {
    for (; !queue.empty(); queue.pop_front()) face.on_face(queue.front());
    return face.now();
  }
};

int main() {
  {  // heard nothing: back to the one before, also after both moments
    Buddy b;
    b.ask("happy"); b.settle();
    b.begin("surprised"); CHECK(b.settle() == "surprised");
    b.end(); CHECK(b.settle() == "happy");
    b.begin("surprised"); b.settle(); b.begin("curious"); CHECK(b.settle() == "curious");
    b.end(); CHECK(b.settle() == "happy");
    b.end(); CHECK(b.queue.empty());   // brain.idle comes for every question
  }
  {  // the reply's face stays, and the next moment goes back to that one
    Buddy b;
    b.begin("curious"); b.settle(); b.ask("sad"); b.settle();
    b.end(); CHECK(b.settle() == "sad");
    b.begin("curious"); b.settle(); b.end(); CHECK(b.settle() == "sad");
  }
  {  // a reflex answers the same event: its face comes after ours
    Buddy b;
    b.begin("curious"); b.ask("angry"); CHECK(b.settle() == "angry");
    b.end(); CHECK(b.settle() == "angry");
  }
  {  // touch.down put one in the queue just before
    Buddy b;
    b.ask("angry"); b.begin("curious"); CHECK(b.settle() == "curious");
    b.end(); CHECK(b.settle() == "angry");
  }
  {  // it ends before its own face went through
    Buddy b;
    b.begin("curious"); b.end(); CHECK(b.settle() == "neutral");
  }
  {  // the same face it had
    Buddy b;
    b.begin("neutral"); b.settle(); b.end(); CHECK(b.settle() == "neutral");
  }
  {  // a short press: both moments before either face went through (left it surprised)
    Buddy b;
    b.ask("happy"); b.settle();
    b.begin("surprised"); b.begin("curious"); CHECK(b.settle() == "curious");
    b.end(); CHECK(b.settle() == "happy");
    b.begin("surprised"); b.begin("curious"); b.end(); CHECK(b.settle() == "happy");
    b.begin("surprised"); b.end(); b.begin("curious"); CHECK(b.settle() == "curious");
    b.end(); CHECK(b.settle() == "happy");
  }
  {  // the bus was full and dropped the first one
    Buddy b;
    b.begin("surprised"); b.queue.clear(); b.begin("curious"); b.settle(); b.ask("sad"); b.settle();
    b.end(); CHECK(b.queue.empty() && b.face.now() == "sad");
  }
  {  // another question ends while it listens
    Buddy b;
    b.begin("surprised", buddy::Moment::kListening); b.settle();
    CHECK(b.face.end(buddy::Moment::kThinking).empty());
    b.begin("curious"); b.settle();
    CHECK(b.face.end(buddy::Moment::kThinking) == "neutral" && b.face.end().empty());
  }
  std::printf(failed ? "%d FAILED\n" : "moments: all tests passed\n", failed);
  return failed != 0;
}
