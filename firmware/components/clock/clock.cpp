#include "clock.h"

#include <cstdio>
#include <cstdlib>
#include <mutex>

#include "config.h"

namespace buddy {
namespace {
std::mutex s_mu;
std::string s_zone;   // the one TZ has now
}  // namespace

bool clock_local(struct tm* out) {
  // Asked for every time, not on config.changed: a full bus drops events.
  const std::string zone = config_get().clock_tz;
  const time_t now = time(nullptr);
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
  return {time, date, !twelve_hours ? "" : hour < 12 ? "a. m." : "p. m."};
}

std::string clock_words(const struct tm& when, bool today) {
  const ClockText text = clock_text(when, config_get().clock_format == "12");
  return (today ? "" : text.date + ", ") + text.time + (text.half.empty() ? "" : " " + text.half);
}

bool clock_face(ClockText* out) {
  const Config config = config_get();
  struct tm now = {};
  if (config.clock_show == "never" || !clock_local(&now)) return false;
  *out = clock_text(now, config.clock_format == "12");
  out->stacked = config.clock_style == "stack";
  return true;
}

}  // namespace buddy
