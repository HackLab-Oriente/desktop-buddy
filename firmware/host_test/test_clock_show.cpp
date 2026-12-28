// Host test for when the clock is on the face.
//   c++ -std=c++17 -I../components/expressions test_clock_show.cpp
#include "clock_show.h"

#include <cstdio>

using buddy::ClockShow;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

int main() {
  {
    ClockShow c;
    CHECK(!c.visible(0));
    c.event("on");
    CHECK(c.visible(0));
    // Five minutes alone: this turned it into the one that does not come back.
    c.event("idle");
    c.somebody(1000);
    c.thinking(1100);
    CHECK(!c.visible(20000));   // a slow answer
    c.answered(20000);
    CHECK(!c.visible(20500) && c.visible(21000));
    c.touched();
    CHECK(!c.visible(99999999));
  }
  {
    ClockShow c;
    c.event("idle");
    CHECK(c.visible(0));
    c.somebody(1000);
    CHECK(!c.visible(99999999));
  }
  {   // a card nobody answers, and an idle that comes in the middle of it
    ClockShow c;
    c.event("on");
    c.somebody(1000);
    c.event("idle");
    CHECK(!c.visible(8999) && c.visible(9000));
    c.event("off");
    CHECK(!c.visible(9000));
  }
  printf("clock show: all tests passed\n");
}
