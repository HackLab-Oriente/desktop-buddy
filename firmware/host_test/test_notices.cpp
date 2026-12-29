// What stays on the screen until somebody sees it, and what is under it.
#include <cstdio>

#include "notices.h"

static int failed = 0;
#define CHECK(c) do { if (!(c)) { failed++; std::printf("FAIL %d  %s\n", __LINE__, #c); } } while (0)

using buddy::Notice;
using buddy::Notices;

int main() {
  Notice saw;
  {  // a countdown: a minute, which does not run while it is covered
    Notices n;
    CHECK(!n.now(0, false) && !n.touched(5000, &saw));
    n.add({"timer", 60000}, 0);
    CHECK(n.now(59999, true) && n.now(100000, false) && !n.now(119999, false));
  }
  {  // a reminder: as long as it takes
    Notices n;
    n.add({"reminder", 0, 7}, 0);
    CHECK(n.now(0, false) && n.now(INT64_MAX - 1, false) && n.text() == "reminder");
    CHECK(n.touched(INT64_MAX - 1, &saw) && saw.id == 7 && !n.now(INT64_MAX, false));
  }
  {  // one over the other: neither is lost, and each has its own time on the screen
    Notices n;
    n.add({"old", 60000}, 0);
    n.add({"reminder", 0, 1}, 10);
    n.add({"new", 60000}, 20);
    CHECK(n.now(30, false) && n.text() == "new");
    CHECK(n.now(60020, false) && n.text() == "reminder");
    CHECK(n.now(900000, false) && n.touched(900000, &saw) && saw.text == "reminder");
    CHECK(n.now(900001, false) && n.text() == "old" && n.now(959999, false) && !n.now(960001, false));
  }
  {  // a finger that was for something else: behind a sentence or a QR, or just come up
    Notices n;
    n.add({"reminder", 0, 1}, 0);
    n.now(0, true);
    CHECK(!n.touched(5000, &saw));
    n.now(5000, false);
    CHECK(!n.touched(5100, &saw));
    n.add({"another", 0, 2}, 5500);   // they were looking at the first one
    CHECK(n.touched(6000, &saw) && saw.id == 1);
    n.now(6000, false);
    n.now(6900, true);
    CHECK(!n.touched(9000, &saw) && n.now(9000, false));
  }
  {  // a television said "Hey, Buddy", and then somebody did
    Notices n;
    n.add({"reminder", 0, 1}, 0);
    n.now(0, false);
    n.listening(1000);
    n.now(1000, true);
    n.nobody();
    CHECK(!n.talked(&saw) && n.now(5000, false));
    n.listening(6000);
    n.now(6000, true);
    n.add({"while they talk", 0, 2}, 7000);
    CHECK(n.talked(&saw) && saw.id == 1 && !n.talked(&saw));
    CHECK(n.now(8000, false) && n.text() == "while they talk");
    n.listening(8100);   // the microphone opens by itself after an answer
    CHECK(!n.talked(&saw));
  }
  {  // cancelled in the page
    Notices n;
    n.add({"a", 0, 1}, 0);
    n.add({"b", 0, 2}, 0);
    n.now(0, false);
    n.listening(1000);
    n.drop(2);
    CHECK(!n.touched(1000, &saw) && !n.talked(&saw) && n.now(1000, false) && n.text() == "a");
  }
  {  // never more than so many, and the ones that wait for somebody are the last to go
    Notices n;
    n.add({"reminder", 0, 1}, 0);
    for (int i = 0; i < 100; i++) n.add({std::to_string(i), 60000}, 0);
    CHECK(n.now(0, false) && n.text() == "99");
    int64_t t = 0;
    size_t left = 0;
    for (; n.now(t, false); left++, t += 1000) {
      n.now(t + 700, false);
      CHECK(n.touched(t + 700, &saw));
    }
    CHECK(left == Notices::kMax && saw.id == 1);
  }
  std::printf(failed ? "%d FAILED\n" : "notices: all tests passed\n", failed);
  return failed != 0;
}
