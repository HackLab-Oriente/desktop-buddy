// The ring around the eyes and the bars on the clock while the buddy listens: they move with the voice,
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
  // The ring: as much with a quiet voice after the wake word as next to the button, at
  // the speed of the words, whatever a frame takes.
  VoiceRing ring;
  for (float voice : {-26.f, -40.f})
    for (int ms : {40, 80}) {
      ring.rest();
      for (int t = 0; t < 2000; t += ms) ring.step(-65, ms);
      CHECK(ring.level() < 0.01f);
      for (int t = 0; t < 480; t += ms) ring.step(voice, ms);
      CHECK(ring.level() > 0.7f);
      for (int t = 0; t < 240; t += ms) ring.step(voice - 18, ms);   // between two words
      CHECK(ring.level() < 0.3f);
      for (int t = 0; t < 1000; t += ms) ring.step(-65, ms);
      CHECK(ring.level() < 0.01f);
    }
  // A knock before or among the words: the reviews found that it stopped the ring for good.
  for (float knock : {-20.f, -5.f, 0.f}) {
    ring.rest();
    ring.step(knock, 40);
    float most = 0;
    for (int t = 0; t < 1000; t += 40) {
      ring.step(-40, 40);
      most = std::max(most, ring.level());
    }
    CHECK(most > 0.6f);
  }
  // Two sentences, each piece of 32 ms, as quiet and as loud as on the board and in a room
  // with noise: it moves with the words, it is not at the top all the time, and the pause
  // is a pause. Daniel saw it full with any voice.
  static constexpr int8_t kSaid[] = {
      -6,-7,-8,-7,-12,-29,-6,-6,-8,-10,-18,-42,-81,-65,-67,-76,-81,-84,-84,-33,-6,-5,-6,-8,-10,-38,-8,-7,-10,-10,-8,-8,-9,-30,-43,-29,
      -5,-6,-9,-9,-9,-8,-8,-9,-22,-8,-8,-9,-9,-9,-9,-7,-8,-21,-32,-49,-45,-10,-8,-9,-10,-7,-6,-7,-9,-16,-42,-36,-19,-10,-8,-6,-6,-7,
      -35,-39,-9,-6,-6,-24,-9,-7,-8,-11,-42,-59,-10,-8,-9,-10,-14,-17,-9,-6,-29,-51,-45,-45,-60,-84,-84,-84,-84,-84,-84,-84,-70,-68,
      -67,-65,-67,-66,-67,-67,-69,-78,-81,-78,-81,-81,-78,-81,-81,-81,-56,-7,-7,-9,-16,-6,-6,-21,-45,-30,-5,-6,-6,-7,-12,-13,-8,-5};
  for (float loud : {-20.f, -29.f, -36.f})
    for (float room : {-62.f, -48.f}) {
      ring.rest();
      int n = 0, top = 0, moves = 0;
      float sum = 0, pause = 0, was = 0;
      for (int8_t db : kSaid) {
        ring.step(std::max(db + loud, room - n * 7 % 9), 32);
        const float now = ring.level();
        if (n >= 105 && n < 125) pause = std::max(pause, now);
        sum += now, top += now > 0.9f, moves += fabsf(now - was) > 0.1f, was = now;
        n++;
      }
      printf("voice at %.0f, room at %.0f: %.2f on average, %d%% at the top, %.2f in the pause, %d%% moving\n", loud - 5, room, sum / n,
             top * 100 / n, pause, moves * 100 / n);
      CHECK(sum / n > 0.2f && sum / n < 0.6f && top * 100 / n < 12 && pause < 0.2f && moves * 100 / n > 15);
    }

  // Frames that are shorter than a piece of sound: the ones without any do not open it to
  // the noise of the room.
  ring.rest();
  for (int i = 0; i < 400; i++) {
    ring.step(i % 4 ? -48.f : -100.f, 25);
    CHECK(i < 200 || ring.level() < 0.02f);
  }
  // A room that is not quiet, with nobody talking.
  ring.rest();
  for (int t = 0; t < 5000; t += 40) ring.step(-59, 40);
  CHECK(ring.level() == 0);
  for (float level : {INFINITY, -INFINITY, 0.f, -100.f}) {
    ring.step(level, 40);
    CHECK(ring.level() >= 0 && ring.level() <= 1);
  }

  // It stays outside of its hole, inside of what is sent, and off the timers.
  for (int timers = 0; timers <= TimerRings::kMax; timers++) {
    ring.make_room(timers);
    CHECK(VoiceRing::kEyes + ring.sway() <= ring.inner());   // the eyes stay whole when they look around
    CHECK(timers > 1 || ring.sway() == VoiceRing::kSway);
    std::unique_ptr<bool[]> sent(new bool[facepaint::W * facepaint::H]());
    int pixels = 0;
    bool inside = true;
    ring.each_box([&](int x, int y, int w, int h) {
      if (w == 0) return;
      pixels += w * h;
      inside = inside && x >= 0 && y >= 0 && w > 0 && x + w <= facepaint::W && y + h <= facepaint::H && x % 2 == 0 && w % 2 == 0;
      if (!inside) return;
      for (int py = y; py < y + h; py++)
        for (int px = x; px < x + w; px++) sent[py * facepaint::W + px] = true;
    });
    CHECK(inside && pixels < facepaint::W * facepaint::H * 0.3f);
    const float outer = 119 - timers * TimerRings::kPitch;
    std::unique_ptr<uint16_t[]> face(new uint16_t[facepaint::W * facepaint::H]);
    for (float level : {-100.f, -10.f}) {
      std::fill_n(face.get(), facepaint::W * facepaint::H, 0x1234);
      ring.rest();
      ring.step(level, 1000);
      ring.paint(face.get(), 0xFFFF);
      for (int y = 0; y < facepaint::H; y++)
        for (int x = 0; x < facepaint::W; x++) {
          const float r = hypotf(x + 0.5f - 120, y + 0.5f - 120);
          const uint16_t px = face[y * facepaint::W + x];
          CHECK((r < ring.inner() || r > outer) == (px == 0x1234));
          CHECK(px == 0x1234 || sent[y * facepaint::W + x]);
        }
      const uint16_t mid = facepaint::from_store(face[(120 - ring.inner() - 4) * facepaint::W + 120]);
      CHECK((mid != 0) == (level > -50));   // thick only with a voice
    }
  }

  HearingBars bars;
  const float dot = bars.half_height(2);
  for (int n = 0; n < 4; n++) {
    bars.step(0);
    for (int i = 0; i < 5; i++) CHECK(bars.half_height(i) == dot);
  }
  // From the middle to the sides.
  bars.step(0.8f);
  CHECK(bars.half_height(2) > 3 * dot && bars.half_height(1) == dot && bars.half_height(0) == dot);
  bars.step(0.8f);
  CHECK(bars.half_height(1) > 2 * dot && bars.half_height(1) == bars.half_height(3) && bars.half_height(0) == dot);
  bars.step(0.8f);
  CHECK(bars.half_height(0) > dot && bars.half_height(0) == bars.half_height(4));
  // From across the room it still shows.
  bars.rest();
  bars.step(0.5f);
  CHECK(bars.half_height(2) > 2 * dot);
  // Down slowly, and all the way.
  const float up = bars.half_height(2);
  bars.step(0);
  CHECK(bars.half_height(2) < up && bars.half_height(2) > dot);
  for (int i = 0; i < 40; i++) bars.step(0);
  CHECK(bars.half_height(2) < dot + 0.1f);

  // On a heap frame of the exact size, in both places of the date, and at the edge.
  std::unique_ptr<uint16_t[]> fb(new uint16_t[facepaint::W * facepaint::H]);
  for (float level : {0.f, 0.5f, 1.f})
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
          const bool rim = cy != 0 && cy != 239 && hypotf(x - 120, y - 120) >= 113;   // for a timer
          if (!in || rim) CHECK(px == 0x1234);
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
