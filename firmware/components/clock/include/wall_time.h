#pragma once
// A moment as the owner's clock says it, with no zone: minutes since 1970 on that
// clock. "At eight" stays at eight when the zone changes, and when the hour does.
// Free of ESP dependencies and of the C library's TZ, for the host tests.

#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <string_view>

namespace buddy {

using WallMinutes = uint32_t;   // enough until the year 10135

namespace wall {

// Of the proleptic Gregorian calendar, from 1970-01-01.
constexpr int64_t days_from_civil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int era = y / 400;   // never before the year 0 here
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
  return int64_t{era} * 146097 + (yoe * 365 + yoe / 4 - yoe / 100 + doy) - 719468;
}

constexpr unsigned days_in(int y, unsigned m) {
  constexpr unsigned kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return m == 2 && y % 4 == 0 && (y % 100 != 0 || y % 400 == 0) ? 29 : kDays[m - 1];
}

}  // namespace wall

inline WallMinutes wall_minutes(const struct tm& t) {
  return static_cast<WallMinutes>(
      wall::days_from_civil(t.tm_year + 1900, static_cast<unsigned>(t.tm_mon + 1),
                            static_cast<unsigned>(t.tm_mday)) * 1440 + t.tm_hour * 60 + t.tm_min);
}

// The fields a clock shows, the day of the week too.
inline struct tm wall_tm(WallMinutes when) {
  const uint32_t days = when / 1440;
  const uint32_t z = days + 719468, era = z / 146097, doe = z % 146097;
  const uint32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  const uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
  struct tm t = {};
  t.tm_min = static_cast<int>(when % 60);
  t.tm_hour = static_cast<int>(when / 60 % 24);
  t.tm_mday = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
  t.tm_mon = static_cast<int>(mp < 10 ? mp + 2 : mp - 10);
  t.tm_year = static_cast<int>(yoe + era * 400 + (mp >= 10)) - 1900;
  t.tm_wday = static_cast<int>((days + 4) % 7);
  return t;
}

constexpr size_t kWallText = 16;   // "2026-12-30 08:00"

inline std::string wall_text(WallMinutes when) {
  const struct tm t = wall_tm(when);
  char out[48];
  snprintf(out, sizeof out, "%04d-%02d-%02d %02d:%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
           t.tm_hour, t.tm_min);
  return out;
}

// Exactly those 16 characters, and a day that exists: "2026-02-30" is not the 2nd of March.
inline bool wall_parse(std::string_view s, WallMinutes* out) {
  constexpr std::string_view kShape = "0000-00-00 00:00";
  if (s.size() != kShape.size()) return false;
  int part[5] = {};
  size_t n = 0;
  for (size_t i = 0; i < s.size(); i++) {
    if (kShape[i] != '0') {
      if (s[i] != kShape[i]) return false;
      n++;
    } else {
      if (s[i] < '0' || s[i] > '9') return false;
      part[n] = part[n] * 10 + (s[i] - '0');
    }
  }
  const auto [year, month, day, hour, minute] = part;
  if (year < 2024 || year > 2099 || month < 1 || month > 12 || day < 1 || hour > 23 || minute > 59 ||
      static_cast<unsigned>(day) > wall::days_in(year, static_cast<unsigned>(month)))
    return false;
  *out = static_cast<WallMinutes>(
      wall::days_from_civil(year, static_cast<unsigned>(month), static_cast<unsigned>(day)) * 1440 +
      hour * 60 + minute);
  return true;
}

}  // namespace buddy
