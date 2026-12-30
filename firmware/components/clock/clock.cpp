#include "clock.h"

#include <cstdio>
#include <cstdlib>
#include <sys/time.h>
#include <mutex>

#include "config.h"

namespace buddy {
namespace {
std::mutex s_mu;
std::string s_zone;   // the one TZ has now

bool local(const std::string& zone, time_t now, struct tm* out) {
  constexpr time_t k2024 = 1704067200;   // before it, SNTP has not answered
  if (zone.empty() || now < k2024) return false;
  std::lock_guard<std::mutex> lock(s_mu);
  if (zone != s_zone) {
    setenv("TZ", zone.c_str(), 1);
    tzset();
    s_zone = zone;
  }
  return localtime_r(&now, out) != nullptr;
}
}  // namespace

// The zone is asked for every time, not on config.changed: a full bus drops events.
bool clock_local(struct tm* out) { return local(config_get().clock_tz, time(nullptr), out); }

ClockText clock_text(const struct tm& now, bool twelve_hours) {
  static const char* kDays[] = {"dom", "lun", "mar", "mié", "jue", "vie", "sáb"};
  static const char* kMonths[] = {"ene", "feb", "mar", "abr", "may", "jun",
                                  "jul", "ago", "sep", "oct", "nov", "dic"};
  const unsigned hour = static_cast<unsigned>(now.tm_hour) % 24;
  const unsigned shown = !twelve_hours ? hour : hour % 12 == 0 ? 12 : hour % 12;
  char time[8], date[32];
  snprintf(time, sizeof time, "%u:%02u", shown, static_cast<unsigned>(now.tm_min) % 60);
  snprintf(date, sizeof date, "%s %u %s", kDays[static_cast<unsigned>(now.tm_wday) % 7],
           static_cast<unsigned>(now.tm_mday) % 32, kMonths[static_cast<unsigned>(now.tm_mon) % 12]);
  ClockText text;
  text.time = time;
  text.date = date;
  text.half = !twelve_hours ? "" : hour < 12 ? "a. m." : "p. m.";
  text.hour = static_cast<int>(hour), text.minute = now.tm_min, text.second = now.tm_sec;
  return text;
}

std::string clock_words(const struct tm& when, bool today) {
  const ClockText text = clock_text(when, config_get().clock_format == "12");
  return (today ? "" : text.date + ", ") + text.time + (text.half.empty() ? "" : " " + text.half);
}

bool clock_face(ClockText* out) {
  const Config config = config_get();
  struct tm now = {};
  struct timeval tv = {};
  gettimeofday(&tv, nullptr);   // the second and its part from the same moment
  if (config.clock_show == "never" || !local(config.clock_tz, tv.tv_sec, &now)) return false;
  *out = clock_text(now, config.clock_format == "12");
  out->stacked = config.clock_style == "stack";
  out->ms = static_cast<int>(tv.tv_usec / 1000);
  out->style = config.clock_style;
  return true;
}

}  // namespace buddy
