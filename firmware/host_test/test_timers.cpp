// The countdowns, the idle time and what is said when one ends.
#include <cstdio>

#include "timer_set.h"
#include "timer_text.h"

static int failed = 0;
#define CHECK(c) do { if (!(c)) { failed++; std::printf("FAIL %d  %s\n", __LINE__, #c); } } while (0)

using namespace buddy;

int main() {
  {
    TimerSet set;
    CHECK(set.add(0, 0) == 0 && set.add(0, TimerSet::kMaxSeconds + 1) == 0);
    const uint32_t ten = set.add(1000, 600), one = set.add(1000, 60);
    CHECK(ten && one && ten != one);
    auto list = set.list(1500);
    CHECK(list.size() == 2 && list[0].id == one && list[0].left_s == 60 && list[1].total_s == 600);
    CHECK(set.take_done(60999) == 0);
    CHECK(set.take_done(61000) == 60 && set.take_done(61000) == 0);
    CHECK(set.cancel(ten) && !set.cancel(ten) && !set.cancel(0));
    CHECK(set.take_done(INT64_MAX) == 0 && set.list(0).empty());
  }
  {  // both over in the same tick: neither is lost
    TimerSet set;
    set.add(0, 5);
    set.add(0, 5);
    CHECK(set.take_done(9000) == 5 && set.take_done(9000) == 5 && set.take_done(9000) == 0);
  }
  {  // less than a second apart: the order holds until the end
    TimerSet set;
    set.add(0, 600);
    const uint32_t sooner = set.add(299300, 300);
    for (int64_t now = 299300; now < 599300; now += 250) CHECK(set.list(now)[0].id == sooner);
  }
  {  // full, and free again
    TimerSet set;
    uint32_t last = 0;
    for (size_t i = 0; i < TimerSet::kMax; i++) last = set.add(0, TimerSet::kMaxSeconds);
    CHECK(last && set.add(0, 1) == 0);
    CHECK(set.list(0)[0].left_s == TimerSet::kMaxSeconds);
    CHECK(set.cancel(last) && set.add(0, 1) != 0);
    set.clear();
    CHECK(set.list(0).empty());
  }
  {  // in pairs, never two of the same
    IdleWatch idle(300000);
    CHECK(!idle.touch(0) && !idle.check(299999));
    CHECK(idle.check(300000) && !idle.check(900000));
    CHECK(idle.touch(900001) && !idle.touch(900002));
    CHECK(!idle.check(900003) && idle.check(1200002));
  }
  CHECK(timer_done_text(600) == "¡Tiempo! Pasaron 10 minutos.");
  CHECK(timer_done_text(1) == "¡Tiempo! Pasó 1 segundo.");
  CHECK(timer_done_text(90) == "¡Tiempo! Pasaron 1 minuto y 30 segundos.");
  CHECK(timer_done_text(3600) == "¡Tiempo! Pasó 1 hora.");
  CHECK(timer_done_text(5403) == "¡Tiempo! Pasaron 1 hora y 30 minutos.");
  CHECK(timer_done_text(605, "Time! {time}.") == "Time! 10:05." && timer_done_text(5, "Ya.") == "Ya.");
  CHECK(timer_done_text(86400, "{time}") == "24:00:00" && timer_done_text(5, "{time} {time}") == "0:05 {time}");
  CHECK(timer_done_text(0) == "¡Tiempo!");
  std::printf(failed ? "%d FAILED\n" : "timers: all tests passed\n", failed);
  return failed != 0;
}
