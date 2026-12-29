// What stays on the screen until somebody sees it, and what is under it.
#include <cstdio>

#include "notices.h"

static int failed = 0;
#define CHECK(c) do { if (!(c)) { failed++; std::printf("FAIL %d  %s\n", __LINE__, #c); } } while (0)

int main() {
  using buddy::Notices;
  {  // a countdown: a minute, which does not run while it is covered
    Notices n;
    CHECK(!n.now(0, false) && !n.drop());
    n.add("timer", 0, 60000);
    CHECK(n.now(59999, true) && n.now(100000, false) && !n.now(119999, false));
  }
  {  // a reminder: as long as it takes
    Notices n;
    n.add("reminder", 0, 0);
    CHECK(n.now(INT64_MAX, false) && n.text() == "reminder" && n.drop() && !n.now(0, false));
  }
  {  // one over the other: neither is lost, and each has its own time on the screen
    Notices n;
    n.add("old", 0, 60000);
    n.add("reminder", 10, 0);
    n.add("new", 20, 60000);
    CHECK(n.now(30, false) && n.text() == "new");
    CHECK(n.now(60020, false) && n.text() == "reminder");
    CHECK(n.now(900000, false) && n.drop());
    CHECK(n.now(900001, false) && n.text() == "old" && n.now(959999, false) && !n.now(960001, false));
  }
  {  // never more than so many, and the first ones go
    Notices n;
    for (int i = 0; i < 100; i++) n.add(std::to_string(i), 0, 0);
    size_t left = 0;
    CHECK(n.text() == "99");
    while (n.drop()) left++;
    CHECK(left == Notices::kMax);
  }
  std::printf(failed ? "%d FAILED\n" : "notices: all tests passed\n", failed);
  return failed != 0;
}
