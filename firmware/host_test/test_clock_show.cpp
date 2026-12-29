// Host test for when the clock is on the face.
//   c++ -std=c++17 -I../components/expressions test_clock_show.cpp
#include "clock_show.h"

#include <cstdio>

using buddy::ClockShow;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

int main() {
  {
    ClockShow c;
    CHECK(!c.visible());
    c.event("on");
    CHECK(c.visible() && !c.busy(0));
    CHECK(!c.event("On") && !c.event("") && c.visible());
    // Five minutes alone: this turned it into the one that does not come back.
    c.event("idle");
    c.somebody();
    c.thinking(1000);
    CHECK(c.visible() && c.busy(30000));
    c.answered();
    CHECK(c.visible() && !c.busy(1001));
    c.thinking(2000);           // and its answer is lost
    CHECK(c.busy(62000) && !c.busy(72000));
    c.touched();
    CHECK(!c.visible());
  }
  {
    ClockShow c;
    c.event("idle");
    CHECK(c.visible());
    c.somebody();
    CHECK(!c.visible());
    c.event("on");
    c.event("off");
    CHECK(!c.visible());
  }
  {
    ClockShow c;
    c.event("on");
    c.thinking(0);
    c.listening(1000);          // a new turn while the one before is being answered
    c.answered();
    CHECK(c.hearing(20000) && !c.busy(1001));
    c.heard();
    CHECK(!c.hearing(1001) && c.visible());
    c.listening(2000);          // and its end is lost
    CHECK(c.hearing(37000) && !c.hearing(42000));
  }
  printf("clock show: all tests passed\n");
}
