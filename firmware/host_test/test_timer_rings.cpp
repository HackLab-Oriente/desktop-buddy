// The countdowns on the rim: what is left of each one, in its place and in its colour,
// and room for the clock inside of them.
#include "clock_show.h"
#include "face_font.h"
#include "timer_rings.h"

#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

using namespace buddy;
using namespace buddy::facepaint;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

struct Frame {
  std::unique_ptr<uint16_t[]> px{new uint16_t[W * H]()};
  uint16_t at(int x, int y) const { return from_store(px[y * W + x]); }
  // The pixel at that many hours of a clock, in the middle of a ring.
  uint16_t hour(float h, int ring) const {
    const float r = TimerRings::kOuter - TimerRings::kPitch * ring - 1.5f, a = h * 3.14159265f / 6;
    return at(static_cast<int>(120 + r * sinf(a)), static_cast<int>(120 - r * cosf(a)));
  }
  float reach() const {   // but for the faintest of an edge
    float most = 0;
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++)
        if (at(x, y) > 0x2104) most = fmaxf(most, hypotf(x + 0.5f - 120, y + 0.5f - 120));
    return most;
  }
};

static int light(uint16_t c) { return (c >> 11) + ((c >> 6) & 31) + (c & 31); }

int main() {
  TimerRings rings;
  CHECK(!rings.update({}) && rings.count() == 0);
  {
    Frame f;
    rings.paint(f.px.get());
    CHECK(f.reach() == 0);
  }

  // What is gone is dim, clockwise from the top.
  for (int left = 0; left <= 12; left++) {
    TimerRings one;
    one.update({{1, 1200, static_cast<uint32_t>(left * 100)}});
    Frame f;
    one.paint(f.px.get());
    for (int h = 0; h < 12; h++) CHECK((light(f.hour(h + 0.5f, 0)) > 40) == (h >= 12 - left));
    CHECK(f.hour(6.5f, 1) == 0);
  }

  // Only what can be seen is a change: 1 s of a day is not.
  CHECK(rings.update({{7, 86400, 80000}}));
  CHECK(!rings.update({{7, 86400, 79999}}));
  CHECK(rings.update({{7, 86400, 79000}}));

  // The one that ends first is outside. A colour stays with its timer.
  rings.update({{2, 100, 100}, {7, 86400, 79000}});
  Frame two;
  rings.paint(two.px.get());
  const uint16_t blue = two.hour(11.5f, 1), other = two.hour(11.5f, 0);
  CHECK(blue != other && light(other) > 40);
  rings.update({{2, 100, 50}, {3, 60, 55}, {7, 86400, 78000}, {8, 86400, 86400}, {9, 86400, 86400}});
  CHECK(rings.count() == 3);
  Frame three;
  rings.paint(three.px.get());
  CHECK(three.hour(11.5f, 2) == blue && three.hour(11.5f, 0) == other);
  CHECK(three.hour(11.5f, 1) != blue && three.hour(11.5f, 1) != other);
  CHECK(rings.update({{7, 86400, 78000}}));
  Frame last;
  rings.paint(last.px.get());
  CHECK(last.hour(11.5f, 0) == blue);

  // Nothing out of the frame or of the rim, whatever the numbers say.
  rings.update({{1, 0, 0}, {2, 1, 4000000000u}, {3, 86400, 86400}});
  Frame all;
  std::fill_n(all.px.get(), W * H, 0x1234);
  rings.paint(all.px.get());
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      const float r = hypotf(x + 0.5f - 120, y + 0.5f - 120);
      if (r < 104 || r > 120) CHECK(all.px[y * W + x] == 0x1234);
      else CHECK(all.px[y * W + x] != 0x1234);
    }

  // The clock fits inside: in two lines with one of them, in one line with two or three.
  const char* days[] = {"dom", "lun", "mar", "mié", "jue", "vie", "sáb"};
  const char* months[] = {"ene", "feb", "mar", "abr", "may", "jun", "jul", "ago", "sep", "oct", "nov", "dic"};
  float stacked = 0, line = 0, date2 = 0, date1 = 0, half = 0;
  for (int n = 0; n < 60; n++) {
    const std::string d = {static_cast<char>('0' + n / 10), static_cast<char>('0' + n % 10)};
    Frame a, b;
    if (n < 24) {
      facetext::draw(a.px.get(), facetext::kDigits, d, CX, clock_y::kHour, 0xFFFF);
      for (int m = 0; m < 60; m++) {
        const std::string e = {static_cast<char>('0' + m / 10), static_cast<char>('0' + m % 10)};
        facetext::draw(b.px.get(), facetext::kTime, std::to_string(n) + ":" + e, CX, clock_y::kInsideLine, 0xFFFF);
        facetext::draw(b.px.get(), facetext::kTime, d + ":" + e, CX, clock_y::kInsideLine, 0xFFFF);
      }
    }
    facetext::draw(a.px.get(), facetext::kDigits, d, CX, clock_y::kMinutes, 0xFFFF);
    stacked = fmaxf(stacked, a.reach());
    line = fmaxf(line, b.reach());
  }
  for (const char* day : days)
    for (const char* month : months) {
      const std::string text = std::string(day) + " 28 " + month;
      Frame a, b;
      facetext::draw(a.px.get(), facetext::kSmall, text, CX, clock_y::kStackedDate, 0xFFFF);
      facetext::draw(b.px.get(), facetext::kSmall, text + " a. m.", CX, clock_y::kInsideLineDate, 0xFFFF);
      date2 = fmaxf(date2, a.reach());
      date1 = fmaxf(date1, b.reach());
    }
  Frame h;
  facetext::draw(h.px.get(), facetext::kSmall, "a. m.", 210, clock_y::kHalf, 0xFFFF);
  half = h.reach();
  printf("stacked %.0f %.0f %.0f, line %.0f %.0f\n", stacked, date2, half, line, date1);
  CHECK(stacked < 115 && date2 < 115 && half < 115);
  CHECK(line < 105 && date1 < 105);
  printf("timer rings: ok\n");
}
