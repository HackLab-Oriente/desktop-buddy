// The clock: how it is written, and when it has to say nothing.
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "clock.h"
#include "config.h"

static int failed = 0;
#define CHECK(c) do { if (!(c)) { failed++; std::printf("FAIL %d  %s\n", __LINE__, #c); } } while (0)

static buddy::Config s_config;
buddy::Config buddy::config_get() { return s_config; }

static tm at(int hour, int minute) {
  tm t = {};
  t.tm_hour = hour; t.tm_min = minute; t.tm_wday = 1; t.tm_mday = 28; t.tm_mon = 11;
  return t;
}

int main() {
  using buddy::clock_text;
  CHECK(clock_text(at(10, 45), false).time == "10:45" && clock_text(at(10, 45), false).date == "lun 28 dic");
  CHECK(clock_text(at(0, 5), false).time == "0:05");
  CHECK(clock_text(at(0, 5), true).time == "12:05" && clock_text(at(0, 5), true).half == "a. m.");
  CHECK(clock_text(at(12, 0), true).time == "12:00" && clock_text(at(12, 0), true).half == "p. m.");
  CHECK(clock_text(at(23, 59), true).time == "11:59");
  tm odd;
  memset(&odd, 0xff, sizeof odd);   // what localtime_r leaves when it fails is anything
  clock_text(odd, true);

  buddy::ClockText text;
  tm now;
  s_config.clock_show = "idle";
  CHECK(!buddy::clock_face(&text));   // no zone: a wrong hour is worse than none
  s_config.clock_tz = "<-05>5";
  CHECK(buddy::clock_face(&text) && buddy::clock_local(&now));
  const time_t bogota = time(nullptr) - 5 * 3600;
  tm utc;
  gmtime_r(&bogota, &utc);
  CHECK(now.tm_hour == utc.tm_hour && now.tm_mday == utc.tm_mday);
  s_config.clock_tz = "<+0530>-5:30";   // and it changes while it runs
  const time_t delhi = time(nullptr) + 19800;
  gmtime_r(&delhi, &utc);
  CHECK(buddy::clock_local(&now) && now.tm_hour == utc.tm_hour);
  CHECK(buddy::clock_words(at(8, 0), true) == "8:00" && buddy::clock_words(at(8, 0), false) == "lun 28 dic, 8:00");
  s_config.clock_format = "12";
  CHECK(buddy::clock_words(at(20, 5), true) == "8:05 p. m.");
  s_config.clock_show = "never";
  CHECK(!buddy::clock_face(&text));
  std::printf(failed ? "%d FAILED\n" : "clock: all tests passed\n", failed);
  return failed != 0;
}
