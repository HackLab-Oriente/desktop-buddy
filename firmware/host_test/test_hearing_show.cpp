// The eyes and the bars on the clock while the buddy listens: they move with the voice,
// and stay in their place, whatever the microphone says.
#include "clock_show.h"
#include "face_font.h"
#include "hearing_show.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>

using namespace buddy;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); return 1; } } while (0)

int main() {
  // The eyes: as the expression is, then down to wait and up with a voice.
  HearingEyes eyes;
  int open = eyes.step(-65, 40), before = 100;
  CHECK(open < 100 && open > 85);
  for (int i = 0; i < 40; i++, before = open) {
    open = eyes.step(-65, 40);
    CHECK(open <= before);
  }
  CHECK(open == eyes.kWaiting);
  eyes.step(-43, 40);   // from across the room
  CHECK(eyes.step(-43, 40) >= eyes.kWaiting + 14);
  for (float level : {INFINITY, -INFINITY, 0.f, -100.f})
    for (int i = 0; i < 40; i++) {
      open = eyes.step(level, 40);
      CHECK(open >= eyes.kWaiting && open <= 100);
    }
  eyes.rest();
  CHECK(eyes.step(-30, 40) == 100);
  // As fast with an expression that is slow to draw.
  HearingEyes slow;
  eyes.rest();
  for (int i = 0; i < 10; i++) open = eyes.step(-65, 40);
  CHECK(std::abs(slow.step(-65, 400) - open) <= 1);
  CHECK(slow.step(-65, 60000) == eyes.kWaiting);   // a sentence was over it

  HearingBars bars;
  const float dot = bars.half_height(2);
  for (float quiet : {-100.f, -66.f, -60.f, -INFINITY}) {
    bars.step(quiet);
    for (int i = 0; i < 5; i++) CHECK(bars.half_height(i) == dot);
  }
  // From the middle to the sides.
  bars.step(-35);
  CHECK(bars.half_height(2) > 3 * dot && bars.half_height(1) == dot && bars.half_height(0) == dot);
  bars.step(-35);
  CHECK(bars.half_height(1) > 2 * dot && bars.half_height(1) == bars.half_height(3) && bars.half_height(0) == dot);
  bars.step(-35);
  CHECK(bars.half_height(0) > dot && bars.half_height(0) == bars.half_height(4));
  // From across the room it still shows.
  bars.rest();
  bars.step(-43);
  CHECK(bars.half_height(2) > 2 * dot);
  // Down slowly, and all the way.
  const float up = bars.half_height(2);
  bars.step(-70);
  CHECK(bars.half_height(2) < up && bars.half_height(2) > dot);
  for (int i = 0; i < 40; i++) bars.step(-70);
  CHECK(bars.half_height(2) < dot + 0.1f);

  // On a heap frame of the exact size, in both places of the date, and at the edge.
  std::unique_ptr<uint16_t[]> fb(new uint16_t[facepaint::W * facepaint::H]);
  for (float level : {-100.f, 0.f, INFINITY})
    for (int cy : {clock_y::kLineDate, clock_y::kStackedDate, 0, 239}) {
      std::fill_n(fb.get(), facepaint::W * facepaint::H, 0x1234);
      for (int i = 0; i < 3; i++) bars.step(level);
      bars.paint(fb.get(), 120, cy, 0xFFFF);
      bool ink = false;
      for (int y = 0; y < facepaint::H; y++)
        for (int x = 0; x < facepaint::W; x++) {
          const uint16_t px = fb[y * facepaint::W + x];
          const bool in = x >= 120 - bars.kHalfW && x < 120 + bars.kHalfW &&
                          y >= cy - bars.kHalfH && y < cy + bars.kHalfH;
          if (!in) CHECK(px == 0x1234);
          else if (px) {
            ink = true;
            if (cy != 0 && cy != 239)   // under the bezel
              CHECK((x - 120) * (x - 120) + (y - 120) * (y - 120) <= 118 * 118);
          }
        }
      CHECK(ink);
    }
  // They clear their place, so nothing of the time may be in it. Drawn as draw_clock() does.
  for (int minute = 0; minute < 60; minute++) {
    const std::string two = {static_cast<char>('0' + minute / 10), static_cast<char>('0' + minute % 10)};
    for (bool stacked : {true, false}) {
      std::fill_n(fb.get(), facepaint::W * facepaint::H, 0);
      if (stacked) facetext::draw(fb.get(), facetext::kDigits, two, 120, clock_y::kMinutes, 0xFFFF);
      else facetext::draw(fb.get(), facetext::kTime, "12:" + two, 120, clock_y::kLine, 0xFFFF);
      const int cy = stacked ? clock_y::kStackedDate : clock_y::kLineDate;
      for (int y = cy - bars.kHalfH; y < cy + bars.kHalfH; y++)
        for (int x = 120 - bars.kHalfW; x < 120 + bars.kHalfW; x++) CHECK(!fb[y * facepaint::W + x]);
    }
  }
  printf("hearing show: ok\n");
}
