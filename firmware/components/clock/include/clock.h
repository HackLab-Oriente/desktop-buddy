#pragma once
// The time where the owner lives. The board only knows UTC: the zone comes from the
// settings, as a POSIX rule the web page works out (docs/config-api.md).

#include <ctime>
#include <string>

namespace buddy {

// False while the time or the zone is unknown: a wrong hour is worse than none.
// From any task.
bool clock_local(struct tm* out);

struct ClockText {
  std::string time;   // "10:45"
  std::string date;   // "lun 28 dic"
  std::string half;   // "a. m." on a 12-hour clock
  bool stacked = false;   // the hour over the minutes
  int hour = 0, minute = 0, second = 0;   // the hour from 0 to 23, whatever `time` says
  // Only from clock_face():
  int ms = 0;             // of this second
  std::string style;      // clock.style
};
ClockText clock_text(const struct tm& now, bool twelve_hours);

// The same in one line, for a sentence: "8:00", or "mié 30 dic, 8:00" when it is not today.
// In the format that the owner chose.
std::string clock_words(const struct tm& when, bool today);

// What the screen shows. False when it cannot, or when the owner does not want a
// clock at all.
bool clock_face(ClockText* out);

}  // namespace buddy
